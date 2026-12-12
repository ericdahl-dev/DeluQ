// The codec's side of the audio engine on a Linux host (DELUGE_HOST_AUDIO_ENGINE): the SSI's DMA rings, which
// drivers/ssi/ssi.c gives the firmware, and the free-running system timer. audio_engine.cpp is built unchanged and
// renders into the TX ring ahead of the DMA position, as on the Deluge; here an ALSA thread plays the ring and moves
// the DMA position on, a period at a time, at the sound card's clock. The RX ring is silent: no input yet.
#include "host_audio.h"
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
#include <thread>

namespace host_audio {
bool makeRealtime(int priority);
}

namespace {
constexpr unsigned kOutChannels = NUM_MONO_OUTPUT_CHANNELS;               // the ring's: L, R
constexpr unsigned kInChannels = NUM_MONO_INPUT_CHANNELS;                  // the RX ring's
constexpr unsigned kCardChannels = 4;                                      // the EVO 4's: outputs 1-2, loopback 3-4
constexpr snd_pcm_uframes_t kPeriod = 32;                                  // what the "DMA" takes at a time

alignas(64) int32_t txRing[SSI_TX_BUFFER_NUM_SAMPLES * kOutChannels];
alignas(64) int32_t rxRing[SSI_RX_BUFFER_NUM_SAMPLES * kInChannels];
std::atomic<uint32_t> txFrame{0}; // the DMA's position in each ring, in frames
std::atomic<uint32_t> rxFrame{0};

std::atomic<bool> running{false};
std::thread player;
snd_pcm_t* pcm = nullptr;
host_audio::Stats stats;

timespec startTime{};
std::FILE* tap = nullptr; // HOST_AUDIO_TAP: a raw copy of what the card is sent (S32_LE, 4 channels)

void play() {
	// The "DMA" outranks the engine, as the codec's DMA does the CPU: it must never miss a period.
	stats.realtime = host_audio::makeRealtime(80);
	int32_t out[kPeriod * kCardChannels] = {};
	while (running.load(std::memory_order_relaxed)) {
		uint32_t at = txFrame.load(std::memory_order_acquire);
		for (snd_pcm_uframes_t i = 0; i < kPeriod; i++) {
			const int32_t* frame = &txRing[((at + i) & (SSI_TX_BUFFER_NUM_SAMPLES - 1)) * kOutChannels];
			out[i * kCardChannels + 0] = frame[0];
			out[i * kCardChannels + 1] = frame[1];
			for (int c = 0; c < 2; c++) {
				const int32_t magnitude = frame[c] == INT32_MIN ? INT32_MAX : std::abs(frame[c]);
				stats.peak = std::max(stats.peak, magnitude);
			}
		}
		snd_pcm_sframes_t n = snd_pcm_writei(pcm, out, kPeriod);
		if (n == -EPIPE) {
			stats.underruns++;
			snd_pcm_prepare(pcm);
			continue;
		}
		if (n < 0) {
			snd_pcm_recover(pcm, (int)n, 1);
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

bool start(char const* device) {
	int err = snd_pcm_open(&pcm, device, SND_PCM_STREAM_PLAYBACK, 0);
	if (err < 0) {
		std::fprintf(stderr, "host_audio: open %s: %s\n", device, snd_strerror(err));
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
		std::fprintf(stderr, "host_audio: %s won't take %d Hz in %lu-frame periods (%s)\n", device, kSampleRate,
		             (unsigned long)kPeriod, err < 0 ? snd_strerror(err) : "got other values");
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
	running = true;
	player = std::thread(play);
	return true;
}

void stop() {
	if (!running.exchange(false)) {
		return;
	}
	player.join();
	snd_pcm_drain(pcm);
	snd_pcm_close(pcm);
	pcm = nullptr;
	if (tap != nullptr) {
		std::fclose(tap);
		tap = nullptr;
	}
}

Stats const& getStats() {
	return stats;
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

#if !defined(DELUGE_HOST_MAIN_LOOP) // else the firmware's scheduler keeps the clock, on host_clock.cpp's timer
// The free-running system timer (DELUGE_CLOCKS_PER ticks a second, wrapping), from the host's monotonic clock.
extern "C" {
uint32_t getSystemTicks() {
	timespec now{};
	clock_gettime(CLOCK_MONOTONIC, &now);
	double seconds = (double)(now.tv_sec - startTime.tv_sec) + 1e-9 * (double)(now.tv_nsec - startTime.tv_nsec);
	return (uint32_t)(uint64_t)(seconds * DELUGE_CLOCKS_PER);
}
double getSystemTime() {
	timespec now{};
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)(now.tv_sec - startTime.tv_sec) + 1e-9 * (double)(now.tv_nsec - startTime.tv_nsec);
}
// The scheduler's statistics, which it keeps of the tasks it runs: none run here.
void ignoreForStats() {
}
}

// Started with the program, so the timer counts from (about) zero as the Deluge's does from boot.
[[gnu::constructor]] static void startClock() {
	clock_gettime(CLOCK_MONOTONIC, &startTime);
}
#endif
