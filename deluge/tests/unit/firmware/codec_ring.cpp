// The Codec ring (codec_ring.h): the SSI's DMA rings, which drivers/ssi/ssi.c gives the firmware. audio_engine.cpp is
// built unchanged and renders into the TX ring ahead of the DMA position, as on the Deluge; here the player's thread
// offers the ring to a card and moves the DMA position on, a period at a time, as the card takes them: at the card's
// clock. The RX ring is silent: no input yet.
#include "codec_ring.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "engine_late.h"
#include "host_realtime.h"
#include "host_time.h"
#include "master_record.h"
#include "definitions.h"
extern "C" {
#include "drivers/ssi/ssi.h" // C, as the firmware includes it
}

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <iterator>
#include <memory>
#include <pthread.h>
#include <sched.h>
#include <thread>

namespace {
constexpr unsigned kOutChannels = NUM_MONO_OUTPUT_CHANNELS; // the ring's: L, R
constexpr unsigned kInChannels = NUM_MONO_INPUT_CHANNELS;   // the RX ring's
constexpr uint32_t kPeriod = host_audio::Period::kFrames;   // what the "DMA" takes at a time
static_assert(host_audio::Period::kChannels == master_record::kCardChannels);
static_assert(host_audio::RingPosition::kRing == SSI_TX_BUFFER_NUM_SAMPLES);

// The TX ring is aligned to its own size. The engine profile (RenderSpike) doesn't run AudioEngine::init(), so the
// engine's ring position stays 0, and the audio routine finds as many samples to render as the ring's address is into
// its own size: none when aligned. At 64 it rendered or not by where the linker put the ring: adding the host time
// module moved it, and an audio routine reached while RenderSpike sets up its instruments rendered and wrote through
// the null position.
constexpr size_t kTxRingBytes = SSI_TX_BUFFER_NUM_SAMPLES * kOutChannels * sizeof(int32_t);
alignas(kTxRingBytes) int32_t txRing[SSI_TX_BUFFER_NUM_SAMPLES * kOutChannels];
alignas(64) int32_t rxRing[SSI_RX_BUFFER_NUM_SAMPLES * kInChannels];
host_audio::RingPosition txPosition; // the DMA's position in the TX ring, as the player moves it and the engine sees it
std::atomic<uint32_t> rxFrame{0};    // and in the RX ring, in frames
std::atomic<uint64_t (*)()> clockSet{nullptr}; // host_audio::setClock()
uint64_t ticksNow() {
	auto* const ticks = clockSet.load(std::memory_order_relaxed);
	return ticks != nullptr ? ticks() : host_time::now();
}

// The engine-late counters' host count (engine_late.h): a period played before the engine rendered all of it. As the
// player copies a sample out of the ring it writes a mark in its place; the engine renders over it before the player
// is back a lap later, unless it is late. A period with a mark still in it is counted late, and each marked sample
// plays what the player played from that place a lap before (lastLap), which is what the ring held there before marks:
// the sound is as it was. Each channel is judged on its own, read once, so a frame the engine is writing as the player
// copies it (a late engine's) never plays a mark. The engine can't render a mark: its output is shifted up 8 bits with
// saturation (AUDIO_OUTPUT_GAIN_DOUBLINGS), so its low byte is 0 but at full scale, and the marks' are 0xB5 and 0xA1.
// Left as it was: a mark written over a sample the late engine has just rendered (the ring's two threads were never
// ordered sample by sample); that sample then plays a lap old, a glitch of the kind it already was.
constexpr int32_t kUnrendered[2] = {INT32_MIN + 0x2B5, INT32_MIN + 0x3A1};
int32_t lastLap[SSI_TX_BUFFER_NUM_SAMPLES * kOutChannels]; // the player's own

std::atomic<bool> silent{false}; // host_audio::silence()
std::atomic<bool> running{false};
std::atomic<bool> cardLost{false}; // the card went away while playing (host_audio::lost())
std::thread player;
host_audio::Card* card = nullptr; // the player's, from startOn() to stop()

/// host_audio::Stats as the player adds to them, once a period, while any thread reads them. Only the player writes, so
/// each step is a relaxed load and store, never a wait.
class Counts {
public:
	void reset() {
		periods_.store(0, std::memory_order_relaxed);
		underruns_.store(0, std::memory_order_relaxed);
		realtime_.store(false, std::memory_order_relaxed);
		peak_.store(0, std::memory_order_relaxed);
	}
	void realtime(bool is) { realtime_.store(is, std::memory_order_relaxed); }
	void period() { periods_.store(periods_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }
	void underran() { underruns_.store(underruns_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }
	void peak(int32_t of) {
		if (of > peak_.load(std::memory_order_relaxed)) {
			peak_.store(of, std::memory_order_relaxed);
		}
	}
	[[nodiscard]] host_audio::Stats read() const {
		return {.periods = periods_.load(std::memory_order_relaxed),
		        .underruns = underruns_.load(std::memory_order_relaxed),
		        .realtime = realtime_.load(std::memory_order_relaxed),
		        .peak = peak_.load(std::memory_order_relaxed)};
	}

private:
	std::atomic<size_t> periods_{0};
	std::atomic<size_t> underruns_{0};
	std::atomic<bool> realtime_{false};
	std::atomic<int32_t> peak_{0};
	static_assert(std::atomic<size_t>::is_always_lock_free);
};
Counts counts;
host_audio::CardClock cardClock; // the player's to write, or startOn()'s and stop()'s while there is none
std::atomic<uint64_t> taken{0};  // host_audio::framesTaken()
host_audio::CardWatch cardWatch;
host_audio::LevelMeter meter; // what another thread may read while playing (takeLevels())

// What each period played is handed to (host_audio::setSink()): the master recorder. sinkBusy, set by the player
// around its use of sink, is how setSink() knows the player is out of the sink it replaced.
std::atomic<master_record::PeriodSink*> sink{nullptr};
std::atomic<bool> sinkBusy{false};
// HOST_AUDIO_TAP: a raw copy of what the card is sent (S32_LE, 4 channels), through a ring to a writer thread of its
// own: made (its ring allocated) before the player first starts, and started and stopped around each playing.
std::unique_ptr<master_record::RawTap> tap;
bool tapping = false;
} // namespace

namespace host_audio {
int32_t const* Period::frames() {
	if (!copied_) {
		// The ring's frames, marked as taken (above): the engine may write them only once txPosition has moved past.
		uint32_t const at = txPosition.taken();
		place_ = at;
		peak_ = 0;
		bool late = false;
		bool const silenced = silent.load(std::memory_order_relaxed);
		constexpr int32_t kFullGain = kFrames;
		for (uint32_t i = 0; i < kFrames; i++) {
			size_t const slot = ((at + i) & (SSI_TX_BUFFER_NUM_SAMPLES - 1)) * kOutChannels;
			gain_ = silenced ? std::max(gain_ - 1, 0) : std::min(gain_ + 1, kFullGain);
			for (size_t c = 0; c < 2; c++) {
				int32_t* const place = &txRing[slot + c];
				int32_t const sample = __atomic_load_n(place, __ATOMIC_RELAXED); // once: the engine may be writing it
				if (sample == kUnrendered[c]) {
					late = true;
				}
				else {
					lastLap[slot + c] = sample;
				}
				__atomic_store_n(place, kUnrendered[c], __ATOMIC_RELAXED);
				int32_t played = lastLap[slot + c];
				if (gain_ != kFullGain) {
					played = (int32_t)((int64_t)played * gain_ / kFullGain);
				}
				if (silenced) {
					lastLap[slot + c] = 0; // not played again once the engine is back but still late
				}
				frames_[i * kChannels + c] = played;
				const int32_t magnitude = played == INT32_MIN ? INT32_MAX : std::abs(played);
				peak_ = std::max(peak_, magnitude);
			}
		}
		if (late && !silenced) {
			engine_late::periodPlayedLate();
		}
		copied_ = true;
	}
	counts.peak(peak_);
	meter.period(peak_);
	return frames_;
}

// A period copied and not played: its marks taken out again, so a player started again later doesn't count it late.
// Only where a mark still is: a late engine may have rendered over some of them since.
void Period::putBack() {
	uint32_t const at = txPosition.taken();
	for (uint32_t i = 0; i < kFrames; i++) {
		size_t const slot = ((at + i) & (SSI_TX_BUFFER_NUM_SAMPLES - 1)) * kOutChannels;
		for (size_t c = 0; c < 2; c++) {
			int32_t expected = kUnrendered[c];
			__atomic_compare_exchange_n(&txRing[slot + c], &expected, lastLap[slot + c], false, __ATOMIC_RELAXED,
			                            __ATOMIC_RELAXED);
		}
	}
}

/// The player's thread.
class Player {
public:
	static void play(Card& card) {
		// The "DMA" outranks the engine, as the codec's DMA does the CPU: it must never miss a period.
		counts.realtime(makeRealtime(host_realtime::kAudioPriority));
		Period period; // the one at txPosition: one the card didn't take is offered again
		constexpr int kClockReadEvery = 4; // periods: asking an ALSA card is a system call or two
		int untilClockRead = kClockReadEvery;
		uint64_t tookAt = 0; // ticksNow() when the card took the last period; 0: none yet
		while (running.load(std::memory_order_relaxed)) {
			long const n = card.take(period);
			if (n == -EPIPE) {
				counts.underran();
				meter.underran();
				cardClock.interrupted();
				continue; // the period is played again: nothing handed on yet
			}
			if (n == -EAGAIN) {
				continue;
			}
			if (n < 0) {
				// Gone (the card unplugged): the player would only spin here, a real-time thread on a card that is gone.
				// The engine's session sees lost() and waits for the card.
				cardLost.store(true, std::memory_order_relaxed);
				break;
			}
			// The frames the card took, to the sinks: into their rings, never waiting (master_record.h).
			sinkBusy.store(true, std::memory_order_seq_cst);
			if (master_record::PeriodSink* const to = sink.load(std::memory_order_seq_cst)) {
				to->period(period.frames_, (size_t)n);
			}
			sinkBusy.store(false, std::memory_order_release);
			if (tapping) {
				tap->period(period.frames_, (size_t)n);
			}
			// The DMA has taken the period: the engine may now render over it.
			period.copied_ = false;
			uint64_t const tick = ticksNow();
			txPosition.moved((txPosition.taken() + kPeriod) & (SSI_TX_BUFFER_NUM_SAMPLES - 1), tick);
			rxFrame.store((rxFrame.load(std::memory_order_relaxed) + kPeriod) & (SSI_RX_BUFFER_NUM_SAMPLES - 1),
			              std::memory_order_release);
			counts.period();
			uint64_t const given = taken.load(std::memory_order_relaxed) + kPeriod;
			taken.store(given, std::memory_order_release);
			auto const waitedUs = tookAt == 0 ? 0u : (uint32_t)((tick - tookAt) * 1'000'000 / DELUGE_CLOCKS_PER);
			tookAt = tick;
			cardWatch.waited(waitedUs);
			bool const readClock = --untilClockRead == 0;
			if (!readClock && waitedUs <= CardWatch::kPeriodUs * 3 / 2) {
				continue;
			}
			long const queued = readClock ? card.queued() : -1;
			int64_t const now = clockNow(); // after the card's answer (card_clock.h)
			// What the card had before this period, by its own clock's pace, not by asking it: in a stall it says nothing new.
			if (CardLine line; cardClock.line(line)) {
				cardWatch.held((int32_t)((int64_t)(given - kPeriod) - line.playedBy(now)));
			}
			if (readClock) {
				untilClockRead = kClockReadEvery;
				if (queued >= 0) {
					cardClock.read(given - (uint64_t)queued, now);
				}
			}
		}
		if (period.copied_) {
			period.putBack();
		}
	}
};

bool makeRealtime(int priority) {
	sched_param param{};
	param.sched_priority = priority;
	return pthread_setschedparam(pthread_self(), SCHED_FIFO, &param) == 0;
}

bool startOn(Card& to) {
	if (running.load() || player.joinable()) {
		return false; // one player: stop() first
	}
	if (char const* tapPath = std::getenv("HOST_AUDIO_TAP"); tapPath != nullptr && tapPath[0] != '\0') {
		if (!tap) {
			tap = std::make_unique<master_record::RawTap>();
		}
		tapping = tap->start(tapPath);
	}
	counts.reset();
	meter.reset();
	cardClock.start();
	cardWatch.take(); // from another card
	taken = txPosition.taken();
	cardLost = false;
	running = true;
	card = &to;
	player = std::thread([] { Player::play(*card); });
	return true;
}

bool playing() {
	return running.load();
}

void stop() {
	if (!running.exchange(false)) {
		return;
	}
	player.join();
	txPosition.settle();
	cardClock.start();
	card->close();
	card = nullptr;
	if (tapping) {
		tap->stop(); // the player has stopped: everything it handed on is written
		tapping = false;
	}
}

bool lost() {
	return cardLost.load(std::memory_order_relaxed);
}

void setSink(master_record::PeriodSink* to) {
	sink.store(to, std::memory_order_seq_cst);
	while (sinkBusy.load(std::memory_order_seq_cst)) {
		std::this_thread::yield(); // a period's copy into a ring
	}
}

void setClock(uint64_t (*ticks)()) {
	clockSet.store(ticks, std::memory_order_relaxed);
	txPosition.settle(); // its times were the other clock's
}

void silence(bool on) {
	silent.store(on, std::memory_order_relaxed);
}

bool cardLine(CardLine& line) {
	return !lost() && cardClock.line(line);
}

CardWatch::Figures takeCardWatch() {
	return cardWatch.take();
}

uint64_t framesTaken() {
	return taken.load(std::memory_order_acquire);
}

int64_t clockNow() {
	if (auto* const ticks = clockSet.load(std::memory_order_relaxed)) {
		uint64_t const now = ticks();
		constexpr uint64_t kSecond = DELUGE_CLOCKS_PER;
		return (int64_t)(now / kSecond * 1'000'000'000 + now % kSecond * 1'000'000'000 / kSecond);
	}
	timespec now{};
	clock_gettime(CLOCK_MONOTONIC_RAW, &now);
	return (int64_t)now.tv_sec * 1'000'000'000 + now.tv_nsec;
}

Stats getStats() {
	return counts.read();
}

Levels takeLevels() {
	return meter.take();
}

uint64_t underruns() {
	return meter.underruns();
}
} // namespace host_audio

// The codec's DMA rings (drivers/ssi/ssi.c), with C linkage as there.
extern "C" {
void* getTxBufferCurrentPlace() {
	return &txRing[txPosition.shown(ticksNow()) * kOutChannels];
}
void* getRxBufferCurrentPlace() {
	return &rxRing[rxFrame.load(std::memory_order_acquire) * kInChannels];
}
int32_t* getTxBufferStart() {
	return txRing;
}
int32_t* getTxBufferEnd() {
	return txRing + std::size(txRing);
}
int32_t* getRxBufferStart() {
	return rxRing;
}
int32_t* getRxBufferEnd() {
	return rxRing + std::size(rxRing);
}
}
