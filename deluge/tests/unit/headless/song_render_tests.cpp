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
#include "offline_render.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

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
int16_t toCodec16(int32_t rendered, int32_t volume) {
	return static_cast<int16_t>(offline_render::toCodec(rendered, volume) >> 16);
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
		// As the firmware's offline stem export does (audio_engine.cpp, routine()): every cluster asked for read before the
		// next window renders.
		CHECK(offline_render::readWhatWasAskedFor());
		for (StereoSample const& sample : offline_render::window()) {
			frames.push_back(toCodec16(sample.l, AudioEngine::masterVolumeAdjustmentL));
			frames.push_back(toCodec16(sample.r, AudioEngine::masterVolumeAdjustmentR));
		}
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
