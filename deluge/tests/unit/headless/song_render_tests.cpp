// The card's song rendered offline, the same to the bit every time: the engine's own steps of an audio routine (the
// song's ticks, the note-ons they held back, the render) one 128-sample window after another, with no sound card and no
// clock, the random numbers seeded as at start-up, and every cluster the render asked for read before the next window.
// That last is a test mode: on the hardware, in real time, a cluster that's late is late. scripts/song-render-check.sh
// renders it twice and checks it against a golden hash (scripts/song-render.sha256). Runs only when HEADLESS_RENDER_WAV
// names the WAV to write (16-bit stereo, 44.1 kHz) and HEADLESS_CARD the card; HEADLESS_RENDER_SECONDS is how long
// (default 30).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_env.h"
#include "headless_song.h"
#include "model/clip/deferred_note_ons.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "storage/audio/audio_file_manager.h"
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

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

// The firmware's random numbers' state (util/waves.cpp), which a song seeds from a running timer (seedRandom()).
extern uint32_t jcong;

namespace {
void put16(std::FILE* file, uint32_t value) {
	std::fputc(static_cast<int>(value & 0xFF), file);
	std::fputc(static_cast<int>((value >> 8) & 0xFF), file);
}
void put32(std::FILE* file, uint32_t value) {
	put16(file, value & 0xFFFF);
	put16(file, value >> 16);
}
/// What the codec is given of a rendered sample, as doSomeOutputting() makes it but without its dither (random), in
/// 16 bits: the master volume applied, the output gain (8 doublings) with saturation, the top half kept.
int16_t toCodec16(int32_t rendered, int32_t volume) {
	int64_t const adjusted = (static_cast<int64_t>(rendered) * volume) >> 32;
	int64_t const gained = std::clamp<int64_t>(adjusted * 256, INT32_MIN, INT32_MAX);
	return static_cast<int16_t>(gained >> 16);
}
} // namespace

TEST_GROUP(SongRender){};

TEST(SongRender, TheCardsSongRendersOfflineToAWav) {
	char const* path = std::getenv("HEADLESS_RENDER_WAV");
	if (path == nullptr || std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	double const seconds = envSeconds("HEADLESS_RENDER_SECONDS", 30);
	AudioEngine::audioRoutineLocked = true; // Nothing else renders meanwhile
	playbackHandler.setupPlaybackUsingInternalClock();
	jcong = 380116160; // Its value at start-up, not the timer's: every render's random numbers the same
	auto const total = static_cast<size_t>(seconds * 44100);
	std::vector<int16_t> frames;
	frames.reserve(total * 2);
	while (frames.size() < total * 2) {
		// As the firmware's offline stem export does (audio_engine.cpp, routine()): every cluster asked for read
		// before the next window renders (loadAnyEnqueuedClusters() finishes them only while the audio routine isn't
		// locked), and the per-render voice-start limit reset, which routine_() otherwise does.
		AudioEngine::audioRoutineLocked = false;
		while (audioFileManager.hasClusterLoadsPending() && audioFileManager.canLoadClusters()) {
			audioFileManager.loadAnyEnqueuedClusters();
		}
		AudioEngine::audioRoutineLocked = true;
		AudioEngine::voices_started_this_render = 0;
		AudioEngine::voiceStartTimeThisRender = 0;
		size_t window = 128;
		AudioEngine::tickSongFinalizeWindows(window);
		DeferredNoteOns::sendWhatCanStart();
		AudioEngine::renderAudio(window);
		AudioEngine::sideChainHitPending = 0;
		for (size_t i = 0; i < window; i++) {
			StereoSample const& sample = AudioEngine::renderingMemory[i];
			frames.push_back(toCodec16(sample.l, AudioEngine::masterVolumeAdjustmentL));
			frames.push_back(toCodec16(sample.r, AudioEngine::masterVolumeAdjustmentR));
		}
		AudioEngine::audioSampleTimer += window;
	}
	frames.resize(total * 2);
	playbackHandler.endPlayback();
	AudioEngine::audioRoutineLocked = false;

	std::FILE* file = std::fopen(path, "wb");
	CHECK(file != nullptr);
	auto const bytes = static_cast<uint32_t>(frames.size() * 2);
	std::fputs("RIFF", file);
	put32(file, 36 + bytes);
	std::fputs("WAVEfmt ", file);
	put32(file, 16);
	put16(file, 1);
	put16(file, 2);
	put32(file, 44100);
	put32(file, 44100 * 4);
	put16(file, 4);
	put16(file, 16);
	std::fputs("data", file);
	put32(file, bytes);
	for (int16_t const value : frames) {
		put16(file, static_cast<uint16_t>(value));
	}
	CHECK_EQUAL(0, std::fclose(file));
	printf("\nrendered %.1f s of the card's song to %s\n", seconds, path);
}
