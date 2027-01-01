// The offline codec and the OS timer on its clock (host_audio_offline.h), for the bounce profile. In place of
// host_audio_alsa.cpp (the SSI's rings, played by ALSA) and host_clock.cpp (the OS timer on the real host clock).
#include "host_audio_offline.h"
#include "codec_ring.h"
#include "host_time.h"
#include "ring_memory.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "definitions.h"
#include "definitions_cxx.hpp"
#include "processing/engines/audio_engine.h"
extern "C" {
#include "RZA1/ostm/ostm.h"
#include "drivers/ssi/ssi.h" // C, as the firmware includes it
}
#include <cstdint>
#include <algorithm>
#include <ctime>
#include <iterator>

namespace {
constexpr uint32_t kOutChannels = NUM_MONO_OUTPUT_CHANNELS; // L, R
constexpr uint32_t kInChannels = NUM_MONO_INPUT_CHANNELS;
constexpr uint32_t kRing = SSI_TX_BUFFER_NUM_SAMPLES; // frames

// The rings' memory (ring_memory.h), the Codec ring's too: the TX ring aligned to its own size, since the engine finds
// its room from the ring's addresses, and the RX ring silent (no input). Only the memory and its layout are shared: the
// DMA's place in it is this codec's own, moved as the engine asks and never by a player.
static_assert(host_audio::ring_memory::kOutChannels == kOutChannels && host_audio::ring_memory::kInChannels == kInChannels);
static_assert(host_audio::ring_memory::kTxFrames == kRing);
constexpr auto& txRing = host_audio::ring_memory::tx;
constexpr auto& rxRing = host_audio::ring_memory::rx;
uint32_t rxFrame = 0;

uint32_t takenTo = 0;   // the ring frame up to which the engine's frames are taken; the DMA is kRoom on, or holds here
uint32_t dmaFrame = 0;  // where the DMA is
uint64_t remaining = 0; // frames still to take before the DMA holds
uint64_t takenTotal = 0;
host_audio_offline::Sink sink;

// The OS timer's clock (host_audio_offline.h): on the frames taken while taking, else real time from where it was.
bool onFrames = false;
uint64_t framesBase = 0;  // takenTotal when the clock went onto the frames
uint64_t ticksBase = 0;   // the clock then
int64_t realOffset = 0;   // the clock minus the real host clock, while on real time

uint64_t clockNow() {
	if (onFrames) {
		return ticksBase + (takenTotal - framesBase) * DELUGE_CLOCKS_PER / kSampleRate;
	}
	return (uint64_t)((int64_t)host_time::now() + realOffset);
}

// The clock follows the frames exactly while there are frames to take; it carries on from where it was either way.
void clockFollows() {
	bool const wanted = remaining > 0;
	if (wanted == onFrames) {
		return;
	}
	uint64_t const now = clockNow();
	onFrames = wanted;
	if (onFrames) {
		ticksBase = now;
		framesBase = takenTotal;
	}
	else {
		realOffset = (int64_t)now - (int64_t)host_time::now();
	}
}

uint32_t engineWriteFrame() {
	return ((AudioEngine::i2sTXBufferPos - (uint32_t)(uintptr_t)txRing) / (kOutChannels * sizeof(int32_t))) & (kRing - 1);
}

// Takes what the engine has written since the last time, then puts the DMA kRoom frames on (or fewer, or none, if
// that's all there is left to take).
void moveOn() {
	if (remaining == 0) {
		return;
	}
	uint32_t const write = engineWriteFrame();
	uint32_t n = (write - takenTo) & (kRing - 1);
	// The engine never writes past the DMA, so never more than the room it was given.
	if (n > remaining) {
		n = (uint32_t)remaining;
	}
	while (n > 0) {
		uint32_t const run = std::min(n, kRing - takenTo);
		if (sink) {
			sink(&txRing[takenTo * kOutChannels], run);
		}
		takenTo = (takenTo + run) & (kRing - 1);
		rxFrame = (rxFrame + run) & (SSI_RX_BUFFER_NUM_SAMPLES - 1);
		takenTotal += run;
		remaining -= run;
		n -= run;
	}
	uint32_t const room = remaining < host_audio_offline::kRoom ? (uint32_t)remaining : host_audio_offline::kRoom;
	dmaFrame = (takenTo + room) & (kRing - 1);
	clockFollows();
}
} // namespace

namespace host_audio_offline {
void take(uint64_t frames, Sink newSink) {
	sink = std::move(newSink);
	takenTo = engineWriteFrame(); // the DMA held here: the engine has written nothing since
	remaining = frames;
	uint32_t const room = remaining < kRoom ? (uint32_t)remaining : kRoom;
	dmaFrame = (takenTo + room) & (kRing - 1);
	clockFollows();
}
void idle(double secondsUntilDue) {
	if (onFrames) {
		ticksBase += (uint64_t)(std::max(secondsUntilDue, 0.000010) * DELUGE_CLOCKS_PER);
		return;
	}
	if (secondsUntilDue <= 0) {
		return;
	}
	timespec const sleep{.tv_sec = 0, .tv_nsec = (long)(std::min(secondsUntilDue, 0.000180) * 1e9)};
	clock_nanosleep(CLOCK_MONOTONIC, 0, &sleep, nullptr);
}
uint64_t taken() {
	return takenTotal;
}
bool holding() {
	return remaining == 0;
}
} // namespace host_audio_offline

// The codec's DMA rings (drivers/ssi/ssi.c), with C linkage as there.
extern "C" {
void* getTxBufferCurrentPlace() {
	moveOn();
	return &txRing[dmaFrame * kOutChannels];
}
void* getRxBufferCurrentPlace() {
	return &rxRing[rxFrame * kInChannels];
}
// Where the rings begin and end: ring_memory.cpp.
}

// The OS timers (RZA1/ostm), as host_clock.cpp has them, on the clock above: timer 0 free-runs at the Deluge's
// 33.33 MHz (DELUGE_CLOCKS_PER), wrapping at 32 bits. The scheduler reads it through getTimerValue().
namespace {
constexpr int kTimers = 2;
uint32_t setTo[kTimers] = {};
uint64_t setAt[kTimers] = {};
bool enabled[kTimers] = {};
} // namespace

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void enableTimer(int timerNo) {
	if (!enabled[timerNo]) {
		setAt[timerNo] = clockNow();
		enabled[timerNo] = true;
	}
}
void disableTimer(int timerNo) {
	setTo[timerNo] = getTimerValue(timerNo);
	enabled[timerNo] = false;
}
bool isTimerEnabled(int timerNo) {
	return enabled[timerNo];
}
void setOperatingMode(int /*timerNo*/, enum OSTimerOperatingMode /*mode*/, bool /*enable_interrupt*/) {
}
void setTimerValue(int timerNo, uint32_t timerValue) {
	setTo[timerNo] = timerValue;
	setAt[timerNo] = clockNow();
}
uint32_t getTimerValue(int timerNo) {
	if (!enabled[timerNo]) {
		return setTo[timerNo];
	}
	return setTo[timerNo] + (uint32_t)(clockNow() - setAt[timerNo]);
}
}
// NOLINTEND(readability-identifier-naming)

// The sound card's count (codec_ring.h), which the audio routine's watch for a late period asks for (late_moment.h): here
// the frames taken by the bounce, on the engine's own thread.
uint64_t host_audio::framesTaken() {
	return takenTotal;
}
