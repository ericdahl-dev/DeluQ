// The paced null codec's own controls (host_audio_null.cpp, the bench profile), beyond host_audio.h: what the voice
// benchmark (../bench) needs of a sound card that isn't there.
#pragma once
#include <cstdint>

namespace host_audio_null {
/// What the "DMA" takes at a time, in frames: the ALSA codec's period (host_audio_alsa.cpp).
constexpr uint32_t kPeriodFrames = 32;
/// While set, every time the audio engine reads where the DMA is (getTxBufferCurrentPlace(), which routine_() does at
/// the start of each render), AudioEngine::bypassCulling is set: the engine's culling is off for every render, the
/// second render of a routine() call too (routine_() clears it at the end of each). The benchmark's "lifted" limits.
void setBypassCullingOnEveryRender(bool bypass);
/// The host's view of the engine's margin: what it had queued in the ring when the "DMA" took each period.
struct Headroom {
	uint32_t fewestQueued = 0; ///< The fewest frames queued at a period, since resetHeadroom() (0 after an underrun)
	uint64_t nearMisses = 0;   ///< Periods taken with fewer than kPeriodFrames + kNearMissFrames queued, not underruns
};
constexpr uint32_t kNearMissFrames = 16; ///< The engine's own near-miss margin (kRenderNearMissSamples)
Headroom headroom();
void resetHeadroom();
/// Where the engine sees the "DMA" (getTxBufferCurrentPlace()). True (the default): as with ALSA's player in deluq,
/// the period just taken still counts as queued until the next is taken. False: at each period's edge it moves past
/// the period at once, so for nearly the whole period the engine sees up to 32 frames less queued than the Deluge's
/// sample-by-sample DMA would show.
void setAlsaPosition(bool alsa);
/// Pins the pacing thread to one CPU (the voice benchmark keeps it off the firmware thread's). False if it can't.
bool pinPacer(int cpu);
/// By hand (true): the pacing thread stops, and the "DMA" takes a period only when takePeriodByHand() is called, on the
/// firmware's thread. False: the pacing thread again, from now. While the codec plays (host_audio::start()).
void paceByHand(bool byHand);
void takePeriodByHand();
/// Periods the pacing thread woke too late for, and so took at once to catch up (the "DMA" never waits).
uint64_t latePeriods();
} // namespace host_audio_null
