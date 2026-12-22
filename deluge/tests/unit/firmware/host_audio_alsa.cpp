// The codec's side of the audio engine on a Linux host (the engine and headless profiles): the SSI's DMA rings, which
// drivers/ssi/ssi.c gives the firmware. audio_engine.cpp is built unchanged and renders into the TX ring ahead of the
// DMA position, as on the Deluge; here an ALSA thread plays the ring and moves the DMA position on, a period at a time,
// at the sound card's clock. The RX ring is silent: no input yet.
#include "engine_late.h"
#include "host_audio.h"
#include "host_realtime.h"
#include "master_record.h"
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
constexpr snd_pcm_uframes_t kPeriod = 32;                                  // what the "DMA" takes at a time

// The TX ring is aligned to its own size. The engine profile (RenderSpike) doesn't run AudioEngine::init(), so the
// engine's ring position stays 0, and the audio routine finds as many samples to render as the ring's address is into
// its own size: none when aligned. At 64 it rendered or not by where the linker put the ring: adding the host time
// module moved it, and an audio routine reached while RenderSpike sets up its instruments rendered and wrote through
// the null position.
constexpr size_t kTxRingBytes = SSI_TX_BUFFER_NUM_SAMPLES * kOutChannels * sizeof(int32_t);
alignas(kTxRingBytes) int32_t txRing[SSI_TX_BUFFER_NUM_SAMPLES * kOutChannels];
alignas(64) int32_t rxRing[SSI_RX_BUFFER_NUM_SAMPLES * kInChannels];
std::atomic<uint32_t> txFrame{0}; // the DMA's position in each ring, in frames
std::atomic<uint32_t> rxFrame{0};

// The engine-late counters' host count (engine_late.h): a period played before the engine rendered all of it. As the
// player copies a frame out of the ring it writes this mark in its place; the engine renders over it before the
// player is back a lap later, unless it is late. A period with a mark still in it is counted late, and the marked frame
// plays what the player played from that slot a lap before (lastLap), which is what the ring held there before marks:
// the sound is as it was. The mark is a pair the engine would have to render on both channels at once, one step above
// full scale negative on each: it isn't silence, a clipped sample (exactly full scale) or a ramp.
constexpr int32_t kUnrenderedLeft = INT32_MIN + 0x2B5;
constexpr int32_t kUnrenderedRight = INT32_MIN + 0x3A1;
int32_t lastLap[SSI_TX_BUFFER_NUM_SAMPLES * kOutChannels]; // the player's own

std::atomic<bool> running{false};
std::atomic<bool> cardLost{false}; // the card went away while playing (host_audio::lost())
std::thread player;
snd_pcm_t* pcm = nullptr;
host_audio::Stats stats;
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

long writePeriod(int32_t const* frames) {
	if (output != nullptr) {
		return output->write(frames, kPeriod);
	}
	return snd_pcm_writei(pcm, frames, kPeriod);
}

void play() {
	// The "DMA" outranks the engine, as the codec's DMA does the CPU: it must never miss a period.
	stats.realtime = host_audio::makeRealtime(host_realtime::kAudioPriority);
	int32_t out[kPeriod * kCardChannels] = {};
	bool copied = false; // out holds the period at txFrame: a write that didn't take it is tried again with the same
	int32_t periodPeak = 0;
	while (running.load(std::memory_order_relaxed)) {
		uint32_t at = txFrame.load(std::memory_order_acquire);
		if (!copied) {
			// The ring's frames, marked as taken (above): the engine may write them only once txFrame has moved past.
			periodPeak = 0;
			bool late = false;
			for (snd_pcm_uframes_t i = 0; i < kPeriod; i++) {
				size_t const slot = ((at + i) & (SSI_TX_BUFFER_NUM_SAMPLES - 1)) * kOutChannels;
				int32_t* const frame = &txRing[slot];
				if (frame[0] == kUnrenderedLeft && frame[1] == kUnrenderedRight) {
					late = true;
				}
				else {
					lastLap[slot] = frame[0];
					lastLap[slot + 1] = frame[1];
				}
				frame[0] = kUnrenderedLeft;
				frame[1] = kUnrenderedRight;
				out[i * kCardChannels + 0] = lastLap[slot];
				out[i * kCardChannels + 1] = lastLap[slot + 1];
				for (int c = 0; c < 2; c++) {
					const int32_t sample = lastLap[slot + c];
					const int32_t magnitude = sample == INT32_MIN ? INT32_MAX : std::abs(sample);
					periodPeak = std::max(periodPeak, magnitude);
				}
			}
			if (late) {
				engine_late::periodPlayedLate();
			}
			copied = true;
		}
		stats.peak = std::max(stats.peak, periodPeak);
		meter.period(periodPeak);
		long const n = writePeriod(out);
		if (n == -EPIPE) {
			stats.underruns++;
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
		txFrame.store((at + kPeriod) & (SSI_TX_BUFFER_NUM_SAMPLES - 1), std::memory_order_release);
		rxFrame.store((rxFrame.load(std::memory_order_relaxed) + kPeriod) & (SSI_RX_BUFFER_NUM_SAMPLES - 1),
		              std::memory_order_release);
		stats.periods++;
	}
	if (copied) {
		// A period copied and not played: its frames put back as they were, unmarked, so a player started again later
		// doesn't count it late. The engine hasn't written them: txFrame never moved past them.
		uint32_t const at = txFrame.load(std::memory_order_relaxed);
		for (snd_pcm_uframes_t i = 0; i < kPeriod; i++) {
			size_t const slot = ((at + i) & (SSI_TX_BUFFER_NUM_SAMPLES - 1)) * kOutChannels;
			txRing[slot] = lastLap[slot];
			txRing[slot + 1] = lastLap[slot + 1];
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
	stats = {};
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

Stats const& getStats() {
	return stats;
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
	return &txRing[txFrame.load(std::memory_order_acquire) * kOutChannels];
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
