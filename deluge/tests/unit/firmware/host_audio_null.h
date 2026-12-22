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
/// Periods the pacing thread woke too late for, and so took at once to catch up (the "DMA" never waits).
uint64_t latePeriods();
} // namespace host_audio_null
