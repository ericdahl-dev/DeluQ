// The codec's side of the audio engine on a Linux host (the engine and headless profiles): the SSI's DMA rings, which
// drivers/ssi/ssi.c gives the firmware. audio_engine.cpp is built unchanged and renders into the TX ring ahead of the
// DMA position, as on the Deluge; here an ALSA thread plays the ring and moves the DMA position on, a period at a time,
// at the sound card's clock. The RX ring is silent: no input yet.
#include "engine_late.h"
#include "host_audio.h"
#include "host_realtime.h"
#include "host_time.h"
#include "master_record.h"
#include "ring_position.h"
#include "OSLikeStuff/scheduler_api.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "definitions.h"
#include "definitions_cxx.hpp"
extern "C" {
#include "drivers/ssi/ssi.h" // C, as the firmware includes it
}

#include <alsa/asoundlib.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <thread>

namespace host_audio {
bool makeRealtime(int priority);
}

namespace {
constexpr unsigned kOutChannels = NUM_MONO_OUTPUT_CHANNELS;               // the ring's: L, R
constexpr unsigned kInChannels = NUM_MONO_INPUT_CHANNELS;                  // the RX ring's
constexpr unsigned kCardChannels = 4;                                      // the EVO 4's: outputs 1-2, loopback 3-4
static_assert(kCardChannels == master_record::kCardChannels);
constexpr snd_pcm_uframes_t kPeriod = host_audio::RingPosition::kPeriod;   // what the "DMA" takes at a time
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
snd_pcm_t* pcm = nullptr;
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
host_audio::LevelMeter meter; // what another thread may read while playing (takeLevels())

host_audio::Output* output = nullptr; // in place of pcm: a test's card, or the null card

/// "null": no card, at a card's pace. The player sleeps until each period's time, counted from the first, as a card's
/// clock would hold it.
class NullOutput : public host_audio::Output {
public:
	void reset() { frames_ = 0; }
	long write(int32_t const* /*frames*/, unsigned long count) override {
		if (frames_ == 0) {
			clock_gettime(CLOCK_MONOTONIC, &start_);
		}
		frames_ += count;
		// Whole seconds, then the rest in nanoseconds: no product that overflows, however long it plays.
		uint64_t const ns = (uint64_t)start_.tv_nsec + frames_ % kSampleRate * 1000000000ull / kSampleRate;
		timespec due{.tv_sec = start_.tv_sec + (time_t)(frames_ / kSampleRate) + (time_t)(ns / 1000000000ull),
		             .tv_nsec = (long)(ns % 1000000000ull)};
		while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &due, nullptr) == EINTR) {
		}
		return (long)count;
	}

private:
	timespec start_{};
	uint64_t frames_ = 0; ///< Since reset()
};
NullOutput nullOutput;

// What each period played is handed to (host_audio::setSink()): the master recorder. sinkBusy, set by the player
// around its use of sink, is how setSink() knows the player is out of the sink it replaced.
std::atomic<master_record::PeriodSink*> sink{nullptr};
std::atomic<bool> sinkBusy{false};
// HOST_AUDIO_TAP: a raw copy of what the card is sent (S32_LE, 4 channels), through a ring to a writer thread of its
// own: made (its ring allocated) before the player first starts, and started and stopped around each playing.
std::unique_ptr<master_record::RawTap> tap;
bool tapping = false;

constexpr int32_t kFullGain = kPeriod; // the fade into and out of silence(), in frames

// Waits until the card has room for a period, so that the player takes it from the ring only then. A write that waited
// for the room would have copied the period a period's time (0.73 ms) before the card needed it, and an engine that
// rendered it in that time was late (docs/audits/hardware-timing.md, risk 6). What ends the wait early (the card ran
// dry, or is gone) the write that follows meets too, and handles; so with a card that says nothing for this long.
constexpr int kLongestWaitMs = 100;
void waitForRoom() {
	if (output != nullptr) {
		output->waitForRoom();
	}
	else {
		snd_pcm_wait(pcm, kLongestWaitMs);
	}
}

long writePeriod(int32_t const* frames) {
	if (output != nullptr) {
		return output->write(frames, kPeriod);
	}
	return snd_pcm_writei(pcm, frames, kPeriod);
}

void play() {
	// The "DMA" outranks the engine, as the codec's DMA does the CPU: it must never miss a period.
	counts.realtime(host_audio::makeRealtime(host_realtime::kAudioPriority));
	int32_t out[kPeriod * kCardChannels] = {};
	bool copied = false; // out holds the period at txPosition: a write that didn't take it is tried again with the same
	int32_t periodPeak = 0;
	int32_t gain = kFullGain; // silence()'s fade: a step a frame
	while (running.load(std::memory_order_relaxed)) {
		uint32_t const at = txPosition.taken();
		if (!copied) {
			waitForRoom();
			// The ring's frames, marked as taken (above): the engine may write them only once txPosition has moved past.
			periodPeak = 0;
			bool late = false;
			bool const silenced = silent.load(std::memory_order_relaxed);
			for (snd_pcm_uframes_t i = 0; i < kPeriod; i++) {
				size_t const slot = ((at + i) & (SSI_TX_BUFFER_NUM_SAMPLES - 1)) * kOutChannels;
				gain = silenced ? std::max(gain - 1, 0) : std::min(gain + 1, kFullGain);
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
					if (gain != kFullGain) {
						played = (int32_t)((int64_t)played * gain / kFullGain);
					}
					if (silenced) {
						lastLap[slot + c] = 0; // not played again once the engine is back but still late
					}
					out[i * kCardChannels + c] = played;
					const int32_t magnitude = played == INT32_MIN ? INT32_MAX : std::abs(played);
					periodPeak = std::max(periodPeak, magnitude);
				}
			}
			if (late && !silenced) {
				engine_late::periodPlayedLate();
			}
			copied = true;
		}
		counts.peak(periodPeak);
		meter.period(periodPeak);
		long const n = writePeriod(out);
		if (n == -EPIPE) {
			counts.underran();
			meter.underran();
			if (pcm != nullptr) {
				snd_pcm_prepare(pcm);
			}
			continue; // the period is played again: nothing handed on yet
		}
		if (n < 0 && pcm == nullptr) {
			cardLost.store(true, std::memory_order_relaxed);
			break;
		}
		if (n < 0) {
			// What ALSA can't recover from (the card unplugged: -ENODEV) ends the player: it would only spin here, a
			// real-time thread on a card that is gone. The engine's session sees lost() and waits for the card.
			if (snd_pcm_recover(pcm, (int)n, 1) < 0) {
				cardLost.store(true, std::memory_order_relaxed);
				break;
			}
			continue;
		}
		// The frames the card took, to the sinks: into their rings, never waiting (master_record.h).
		sinkBusy.store(true, std::memory_order_seq_cst);
		if (master_record::PeriodSink* const to = sink.load(std::memory_order_seq_cst)) {
			to->period(out, (size_t)n);
		}
		sinkBusy.store(false, std::memory_order_release);
		if (tapping) {
			tap->period(out, (size_t)n);
		}
		// The DMA has taken the period: the engine may now render over it.
		copied = false;
		txPosition.moved((at + kPeriod) & (SSI_TX_BUFFER_NUM_SAMPLES - 1), ticksNow());
		rxFrame.store((rxFrame.load(std::memory_order_relaxed) + kPeriod) & (SSI_RX_BUFFER_NUM_SAMPLES - 1),
		              std::memory_order_release);
		counts.period();
	}
	if (copied) {
		// A period copied and not played: its marks taken out again, so a player started again later doesn't count it
		// late. Only where a mark still is: a late engine may have rendered over some of them since.
		uint32_t const at = txPosition.taken();
		for (snd_pcm_uframes_t i = 0; i < kPeriod; i++) {
			size_t const slot = ((at + i) & (SSI_TX_BUFFER_NUM_SAMPLES - 1)) * kOutChannels;
			for (size_t c = 0; c < 2; c++) {
				int32_t expected = kUnrendered[c];
				__atomic_compare_exchange_n(&txRing[slot + c], &expected, lastLap[slot + c], false, __ATOMIC_RELAXED,
				                            __ATOMIC_RELAXED);
			}
		}
	}
}
} // namespace

namespace host_audio {
bool makeRealtime(int priority) {
	sched_param param{};
	param.sched_priority = priority;
	return pthread_setschedparam(pthread_self(), SCHED_FIFO, &param) == 0;
}

namespace {
// ALSA's own line on stderr for an error ("ALSA lib ... Cannot get card index for EVO4"), dropped: a caller that tries
// again every few seconds (whyNot given) says it itself, once.
void noAlsaLine(char const* /*file*/, int /*line*/, char const* /*function*/, int /*err*/, char const* /*format*/, ...) {
}
} // namespace

namespace {
// Starts the player on whichever card is open (pcm, or output).
bool startPlayer() {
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
	cardLost = false;
	running = true;
	player = std::thread(play);
	return true;
}
} // namespace

bool startOn(Output& to) {
	if (running.load()) {
		return false; // playing already: stop() first
	}
	output = &to;
	return startPlayer();
}

void setClock(uint64_t (*ticks)()) {
	clockSet.store(ticks, std::memory_order_relaxed);
	txPosition.settle(); // its times were the other clock's
}

void silence(bool on) {
	silent.store(on, std::memory_order_relaxed);
}

void setSink(master_record::PeriodSink* to) {
	sink.store(to, std::memory_order_seq_cst);
	while (sinkBusy.load(std::memory_order_seq_cst)) {
		std::this_thread::yield(); // a period's copy into a ring
	}
}

bool start(char const* device, std::string* whyNot) {
	if (running.load()) {
		if (whyNot != nullptr) {
			*whyNot = "playing already";
		}
		return false; // the card open stays as it is: stop() first
	}
	if (std::string(device) == "null") {
		std::printf("host_audio: no sound card (null), played at %d Hz in %lu-frame periods\n", kSampleRate,
		            (unsigned long)kPeriod);
		nullOutput.reset();
		return startOn(nullOutput);
	}
	output = nullptr;
	if (whyNot != nullptr) {
		snd_lib_error_set_handler(&noAlsaLine);
	}
	int err = snd_pcm_open(&pcm, device, SND_PCM_STREAM_PLAYBACK, 0);
	if (whyNot != nullptr) {
		snd_lib_error_set_handler(nullptr); // ALSA's own again
	}
	if (err < 0) {
		if (whyNot != nullptr) {
			*whyNot = snd_strerror(err);
		}
		else {
			std::fprintf(stderr, "host_audio: open %s: %s\n", device, snd_strerror(err));
		}
		pcm = nullptr;
		return false;
	}
	snd_pcm_hw_params_t* hw;
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_hw_params_any(pcm, hw);
	snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
	snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S32_LE);
	snd_pcm_hw_params_set_channels(pcm, hw, kCardChannels);
	unsigned rate = kSampleRate;
	snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, nullptr);
	snd_pcm_uframes_t period = kPeriod;
	snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr);
	snd_pcm_uframes_t buffer = kPeriod * 4;
	snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer);
	err = snd_pcm_hw_params(pcm, hw);
	if (err < 0 || rate != (unsigned)kSampleRate || period != kPeriod) {
		char const* const why = err < 0 ? snd_strerror(err) : "got other values";
		if (whyNot != nullptr) {
			*whyNot = std::string("won't take ") + std::to_string(kSampleRate) + " Hz in " + std::to_string(kPeriod)
			          + "-frame periods: " + why;
		}
		else {
			std::fprintf(stderr, "host_audio: %s won't take %d Hz in %lu-frame periods (%s)\n", device, kSampleRate,
			             (unsigned long)kPeriod, why);
		}
		snd_pcm_close(pcm);
		pcm = nullptr;
		return false;
	}
	std::printf("host_audio: %s at %u Hz, DMA period %lu frames, card buffer %lu frames, TX ring %d frames\n", device,
	            rate, (unsigned long)period, (unsigned long)buffer, SSI_TX_BUFFER_NUM_SAMPLES);
	return startPlayer();
}

void stop() {
	if (!running.exchange(false)) {
		return;
	}
	player.join();
	txPosition.settle();
	if (pcm != nullptr) {
		if (!cardLost.load(std::memory_order_relaxed)) {
			snd_pcm_drain(pcm); // not on a card that is gone: there is nothing to wait for
		}
		snd_pcm_close(pcm);
		pcm = nullptr;
	}
	output = nullptr;
	if (tapping) {
		tap->stop(); // the player has stopped: everything it handed on is written
		tapping = false;
	}
}

bool lost() {
	return cardLost.load(std::memory_order_relaxed);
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
