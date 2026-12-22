// The codec's side of the audio engine on a Linux host (the engine and headless profiles): the SSI's DMA rings, which
// drivers/ssi/ssi.c gives the firmware. audio_engine.cpp is built unchanged and renders into the TX ring ahead of the
// DMA position, as on the Deluge; here an ALSA thread plays the ring and moves the DMA position on, a period at a time,
// at the sound card's clock. The RX ring is silent: no input yet.
#include "host_audio.h"
#include "host_realtime.h"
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

std::atomic<bool> running{false};
std::atomic<bool> cardLost{false}; // the card went away while playing (host_audio::lost())
std::thread player;
snd_pcm_t* pcm = nullptr;
host_audio::Stats stats;
host_audio::LevelMeter meter; // what another thread may read while playing (takeLevels())

std::FILE* tap = nullptr; // HOST_AUDIO_TAP: a raw copy of what the card is sent (S32_LE, 4 channels)

void play() {
	// The "DMA" outranks the engine, as the codec's DMA does the CPU: it must never miss a period.
	stats.realtime = host_audio::makeRealtime(host_realtime::kAudioPriority);
	int32_t out[kPeriod * kCardChannels] = {};
	while (running.load(std::memory_order_relaxed)) {
		uint32_t at = txFrame.load(std::memory_order_acquire);
		int32_t periodPeak = 0;
		for (snd_pcm_uframes_t i = 0; i < kPeriod; i++) {
			const int32_t* frame = &txRing[((at + i) & (SSI_TX_BUFFER_NUM_SAMPLES - 1)) * kOutChannels];
			out[i * kCardChannels + 0] = frame[0];
			out[i * kCardChannels + 1] = frame[1];
			for (int c = 0; c < 2; c++) {
				const int32_t magnitude = frame[c] == INT32_MIN ? INT32_MAX : std::abs(frame[c]);
				periodPeak = std::max(periodPeak, magnitude);
			}
		}
		stats.peak = std::max(stats.peak, periodPeak);
		meter.period(periodPeak);
		snd_pcm_sframes_t n = snd_pcm_writei(pcm, out, kPeriod);
		if (n == -EPIPE) {
			stats.underruns++;
			meter.underran();
			snd_pcm_prepare(pcm);
			continue;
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
		if (tap != nullptr) {
			std::fwrite(out, sizeof(int32_t) * kCardChannels, (size_t)n, tap);
		}
		// The DMA has taken the period: the engine may now render over it.
		txFrame.store((at + kPeriod) & (SSI_TX_BUFFER_NUM_SAMPLES - 1), std::memory_order_release);
		rxFrame.store((rxFrame.load(std::memory_order_relaxed) + kPeriod) & (SSI_RX_BUFFER_NUM_SAMPLES - 1),
		              std::memory_order_release);
		stats.periods++;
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

bool start(char const* device, std::string* whyNot) {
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
	if (char const* tapPath = std::getenv("HOST_AUDIO_TAP")) {
		tap = std::fopen(tapPath, "wb");
	}
	stats = {};
	meter.reset();
	cardLost = false;
	running = true;
	player = std::thread(play);
	return true;
}

void stop() {
	if (!running.exchange(false)) {
		return;
	}
	player.join();
	if (!cardLost.load(std::memory_order_relaxed)) {
		snd_pcm_drain(pcm); // not on a card that is gone: there is nothing to wait for
	}
	snd_pcm_close(pcm);
	pcm = nullptr;
	if (tap != nullptr) {
		std::fclose(tap);
		tap = nullptr;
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
