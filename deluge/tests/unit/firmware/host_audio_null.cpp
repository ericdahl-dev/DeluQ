// The codec's side of the audio engine with no sound card (the bench profile): the paced null codec. As
// host_audio_alsa.cpp, the SSI's DMA rings, which the firmware's audio_engine.cpp renders into ahead of the DMA
// position; here a thread stands for the codec and its DMA, and plays nothing. It moves the DMA position on one period
// (kPeriodFrames, the ALSA codec's) at a time on the host's monotonic clock, at absolute times (clock_nanosleep), so
// the engine has exactly real time to render in, with no sound card, no ALSA and no other process's audio in the
// way: the voice benchmark runs in a container with no audio device, and on the board without opening the EVO 4.
//
// An underrun: when the "DMA" takes a period, part of it the engine hasn't rendered. The engine renders up to the DMA
// position and never past it (doSomeOutputting()), moving its write position, AudioEngine::i2sTXBufferPos, on as it
// does; what it has rendered and the DMA hasn't taken is counted from those moves (takePeriod()). If that's less than
// a period, the period goes out with stale samples, as the Deluge's DMA would play them: one underrun. A stalled
// engine underruns every period.
// A stand-in per profile is a file (../firmware/README.md): this is the bench profile's codec; host_audio.h is its
// interface, as host_audio_alsa.cpp's.
#include "host_audio.h"
#include "host_audio_null.h"
#include "engine_late.h"
#include "definitions.h"
#include "definitions_cxx.hpp"
#include "processing/engines/audio_engine.h"
#include "processing/engines/voice_culling.h"
extern "C" {
#include "drivers/ssi/ssi.h" // C, as the firmware includes it
}

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iterator>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <thread>

namespace {
constexpr unsigned kOutChannels = NUM_MONO_OUTPUT_CHANNELS;
constexpr unsigned kInChannels = NUM_MONO_INPUT_CHANNELS;
constexpr uint32_t kPeriod = host_audio_null::kPeriodFrames;
constexpr uint32_t kRing = SSI_TX_BUFFER_NUM_SAMPLES;

// Aligned to its own size, as host_audio_alsa.cpp's (see there).
constexpr size_t kTxRingBytes = kRing * kOutChannels * sizeof(int32_t);
alignas(kTxRingBytes) int32_t txRing[kRing * kOutChannels];
alignas(64) int32_t rxRing[SSI_RX_BUFFER_NUM_SAMPLES * kInChannels];
std::atomic<uint32_t> txFrame{0}; // where the engine sees the DMA (getTxBufferCurrentPlace())
uint32_t taken = 0;                // the next frame the "DMA" takes
std::atomic<bool> alsaPosition{true};
std::atomic<uint32_t> rxFrame{0};

std::atomic<bool> running{false};
std::atomic<bool> byHand{false}; // paceByHand()'s: the pacing thread stops
std::atomic<bool> bypassCulling{false};
std::atomic<uint64_t> late{0};
std::thread pacer;
host_audio::Stats stats;
host_audio::LevelMeter meter;

// The engine's write position in the TX ring, in frames.
uint32_t engineWriteFrame() {
	uint32_t const pos = __atomic_load_n(&AudioEngine::i2sTXBufferPos, __ATOMIC_ACQUIRE);
	return ((pos - (uint32_t)(uintptr_t)txRing) / (kOutChannels * sizeof(int32_t))) & (kRing - 1);
}

// What the engine has rendered that the "DMA" hasn't taken yet, in frames: what it wrote since the last period, less
// what each period takes. Counted from its write position's moves, not read off where it is: a ring it has filled
// right up to the DMA position looks the same as an empty one.
uint32_t queued = 0;
uint32_t lastWrite = 0;
uint32_t lastTimer = 0;
std::atomic<uint32_t> fewestQueued{kRing};
std::atomic<uint64_t> nearMisses{0};

void takePeriod() {
	uint32_t const at = taken;
	uint32_t const write = engineWriteFrame();
	uint32_t const timer = __atomic_load_n(&AudioEngine::audioSampleTimer, __ATOMIC_ACQUIRE);
	uint32_t written = (write - lastWrite) & (kRing - 1);
	// A whole ring written since the last period moves the write position all the way round, which reads as nothing
	// written: the engine's sample count tells the two apart.
	if (written == 0 && timer - lastTimer >= kRing) {
		written = kRing;
	}
	queued = std::min(kRing, queued + written);
	lastWrite = write;
	lastTimer = timer;
	if (queued < fewestQueued.load(std::memory_order_relaxed)) {
		fewestQueued.store(queued, std::memory_order_relaxed);
	}
	if (queued >= kPeriod && queued < kPeriod + host_audio_null::kNearMissFrames) {
		nearMisses.fetch_add(1, std::memory_order_relaxed);
	}
	if (queued < kPeriod) {
		stats.underruns++;
		meter.underran();
		engine_late::periodPlayedLate(); // as ALSA's player counts one in deluq (engine_late.h)
		queued = 0; // the period goes out stale; what the engine writes next counts from here
	}
	else {
		queued -= kPeriod;
	}
	int32_t periodPeak = 0;
	for (uint32_t i = 0; i < kPeriod; i++) {
		int32_t const* frame = &txRing[((at + i) & (kRing - 1)) * kOutChannels];
		for (unsigned c = 0; c < 2; c++) {
			int32_t const magnitude = frame[c] == INT32_MIN ? INT32_MAX : std::abs(frame[c]);
			periodPeak = std::max(periodPeak, magnitude);
		}
	}
	stats.peak = std::max(stats.peak, periodPeak);
	meter.period(periodPeak);
	taken = (at + kPeriod) & (kRing - 1);
	// Where the engine sees the DMA: as ALSA's player shows it (host_audio_alsa.cpp), the period just taken stays in
	// front of the engine until the next is taken (it is being played), so the engine counts it as queued; or, at the
	// period's edge, past it at once.
	txFrame.store(alsaPosition.load(std::memory_order_relaxed) ? at : taken, std::memory_order_release);
	rxFrame.store((rxFrame.load(std::memory_order_relaxed) + kPeriod) & (SSI_RX_BUFFER_NUM_SAMPLES - 1),
	              std::memory_order_release);
	stats.periods++;
}

void addNanoseconds(timespec& t, long ns) {
	t.tv_nsec += ns;
	while (t.tv_nsec >= 1'000'000'000) {
		t.tv_nsec -= 1'000'000'000;
		t.tv_sec++;
	}
}
bool before(timespec const& a, timespec const& b) {
	return a.tv_sec < b.tv_sec || (a.tv_sec == b.tv_sec && a.tv_nsec < b.tv_nsec);
}

void pace() {
	// The "DMA" outranks the engine, as the ALSA codec's player does (ADR 0009's order).
	stats.realtime = host_audio::makeRealtime(80);
	timespec next{};
	clock_gettime(CLOCK_MONOTONIC, &next);
	// Period k is due at start + (k + 1) periods, from one start time, so the pace doesn't drift with rounding.
	timespec const start = next;
	uint64_t k = 0;
	while (running.load(std::memory_order_relaxed) && !byHand.load(std::memory_order_relaxed)) {
		k++;
		next = start;
		uint64_t const ns = k * kPeriod * 1'000'000'000ULL / (uint64_t)kSampleRate;
		next.tv_sec += (time_t)(ns / 1'000'000'000);
		addNanoseconds(next, (long)(ns % 1'000'000'000));
		timespec now{};
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (before(now, next)) {
			while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr) == EINTR) {}
		}
		else {
			late.fetch_add(1, std::memory_order_relaxed); // a DMA doesn't wait: this period goes now
		}
		takePeriod();
	}
}
} // namespace

namespace host_audio {
bool makeRealtime(int priority) {
	sched_param param{};
	param.sched_priority = priority;
	return pthread_setschedparam(pthread_self(), SCHED_FIFO, &param) == 0;
}

// Only "null": the bench profile has no sound card to open.
bool start(char const* device, std::string* whyNot) {
	if (device == nullptr || std::strcmp(device, "null") != 0) {
		std::string const why = std::string("the paced null codec plays only \"null\", not ") + (device ? device : "");
		if (whyNot != nullptr) {
			*whyNot = why;
		}
		else {
			std::fprintf(stderr, "host_audio: %s\n", why.c_str());
		}
		return false;
	}
	if (running.load()) {
		return true;
	}
	stats = {};
	meter.reset();
	late = 0;
	queued = 0;
	taken = txFrame.load();
	lastWrite = engineWriteFrame();
	lastTimer = AudioEngine::audioSampleTimer;
	running = true;
	pacer = std::thread(pace);
	return true;
}
bool lost() {
	return false;
}
void stop() {
	if (!running.exchange(false)) {
		return;
	}
	if (pacer.joinable()) { // not while it is paced by hand
		pacer.join();
	}
	byHand = false;
}
void setClock(uint64_t (* /*ticks*/)()) {
	// This codec shows the engine its place as it is, by no clock.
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

namespace host_audio_null {
void setBypassCullingOnEveryRender(bool bypass) {
	bypassCulling.store(bypass, std::memory_order_relaxed);
}
Headroom headroom() {
	return {.fewestQueued = fewestQueued.load(std::memory_order_relaxed),
	        .nearMisses = nearMisses.load(std::memory_order_relaxed)};
}
void resetHeadroom() {
	fewestQueued.store(kRing, std::memory_order_relaxed);
	nearMisses.store(0, std::memory_order_relaxed);
}
void setAlsaPosition(bool alsa) {
	alsaPosition.store(alsa, std::memory_order_relaxed);
}
bool pinPacer(int cpu) {
	if (!running.load() || cpu < 0 || cpu >= CPU_SETSIZE) {
		return false;
	}
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	return pthread_setaffinity_np(pacer.native_handle(), sizeof set, &set) == 0;
}
void paceByHand(bool on) {
	if (!running.load() || byHand.exchange(on) == on) {
		return;
	}
	if (on) {
		pacer.join();
	}
	else {
		pacer = std::thread(pace);
	}
}
void takePeriodByHand() {
	takePeriod();
}
uint64_t latePeriods() {
	return late.load(std::memory_order_relaxed);
}
} // namespace host_audio_null

// The codec's DMA rings (drivers/ssi/ssi.c), with C linkage as there.
extern "C" {
void* getTxBufferCurrentPlace() {
	if (bypassCulling.load(std::memory_order_relaxed)) {
		AudioEngine::bypassCulling = true;
	}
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
