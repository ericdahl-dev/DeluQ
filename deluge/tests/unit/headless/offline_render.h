// The engine rendered offline, a window at a time: an audio routine's own steps (the song's ticks, the note-ons they
// held back, the render) with no sound card and no clock, every cluster the render asked for read before the next
// window. That last is a test mode: on the hardware, in real time, a cluster that's late is late. So what a song
// renders is the same however fast the machine is.
#pragma once
#include "definitions_cxx.hpp"
#include "dsp/stereo_sample.h"
#include "model/clip/deferred_note_ons.h"
#include "processing/engines/audio_engine.h"
#include "storage/audio/audio_file_manager.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdint>
#include <span>

extern "C" {
#include "drivers/ssi/ssi.h"
}

// audio_engine.cpp's own, which its header doesn't declare.
namespace AudioEngine {
void renderAudio(size_t numSamples);
void tickSongFinalizeWindows(size_t& numSamples);
extern std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> renderingMemory;
extern int32_t masterVolumeAdjustmentL;
extern int32_t masterVolumeAdjustmentR;
extern int32_t sideChainHitPending;
extern volatile int voices_started_this_render;
extern float voiceStartTimeThisRender;
} // namespace AudioEngine

namespace offline_render {
/// What the codec is given of a rendered sample, as doSomeOutputting() makes it but without its dither (random): the
/// master volume applied, then the output gain (8 doublings) with saturation.
inline int32_t toCodec(int32_t rendered, int32_t volume) {
	int64_t const adjusted = (static_cast<int64_t>(rendered) * volume) >> 32;
	return static_cast<int32_t>(std::clamp<int64_t>(adjusted * 256, INT32_MIN, INT32_MAX));
}

/// Reads every cluster asked for, as the scheduler's cluster loading task does (it finishes them only while the audio
/// routine isn't locked). False if the reads were still not done after 10 s: they never will be.
inline bool readWhatWasAskedFor() {
	bool const locked = AudioEngine::audioRoutineLocked;
	AudioEngine::audioRoutineLocked = false;
	auto const start = std::chrono::steady_clock::now();
	bool done = true;
	while (audioFileManager.hasClusterLoadsPending() && audioFileManager.canLoadClusters()) {
		audioFileManager.loadAnyEnqueuedClusters();
		if (std::chrono::steady_clock::now() - start > std::chrono::seconds(10)) {
			done = false;
			break;
		}
	}
	AudioEngine::audioRoutineLocked = locked;
	return done;
}

/// Renders the next window, of at most 128 frames (the song's ticks end one early), and says what was rendered, before
/// the master volume. The audio routine must be locked (AudioEngine::audioRoutineLocked), so nothing else renders.
inline std::span<StereoSample const> window(size_t limit = 128) {
	// The per-render voice-start limit, which routine_() resets.
	AudioEngine::voices_started_this_render = 0;
	AudioEngine::voiceStartTimeThisRender = 0;
	size_t frames = std::min<size_t>(128, limit);
	AudioEngine::tickSongFinalizeWindows(frames);
	DeferredNoteOns::sendWhatCanStart();
	AudioEngine::renderAudio(frames);
	AudioEngine::sideChainHitPending = 0;
	AudioEngine::audioSampleTimer += frames;
	// The input moves on with the output, as doSomeOutputting() moves it.
	AudioEngine::i2sRXBufferPos += frames * NUM_MONO_INPUT_CHANNELS * sizeof(int32_t);
	if (AudioEngine::i2sRXBufferPos >= reinterpret_cast<uintptr_t>(getRxBufferEnd())) {
		AudioEngine::i2sRXBufferPos -= SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS * sizeof(int32_t);
	}
	return {AudioEngine::renderingMemory.data(), frames};
}
} // namespace offline_render
