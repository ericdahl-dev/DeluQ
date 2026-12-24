// The card's song rendered offline, the same to the bit every time: the engine's own steps of an audio routine (the
// song's ticks, the note-ons they held back, the render) one 128-sample window after another, with no sound card and no
// clock, the random numbers seeded as at start-up, and every cluster the render asked for read before the next window.
// That last is a test mode: on the hardware, in real time, a cluster that's late is late. scripts/song-render-check.sh
// renders it twice and checks it against a golden hash (scripts/song-render.sha256). Runs only when HEADLESS_RENDER_WAV
// names the WAV to write (16-bit stereo, 44.1 kHz) and HEADLESS_CARD the card; HEADLESS_RENDER_SECONDS is how long
// (default 30), HEADLESS_RENDER_WINDOW the most frames a window has (default 128; 32 is the sound card's period, which the
// engine mostly renders at a time in real time). It prints what the renders took.
// HEADLESS_RENDER_PACED=1 starts each window when the sound card would want it, so the threads sleep in between as they do
// live: for timing.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_env.h"
#include "headless_song.h"
#include "offline_render.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#ifdef DELUQ_LANES
#include "voice_lanes.h"
#include "voice_lanes_check.h"
#endif
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <thread>
#include <vector>

// The firmware's random numbers' state (jcong), which a song seeds from a running timer (seedRandom()).
#include "util/waves.h"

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

/// The multi-core study's trace, if it is linked in (../firmware/render_trace.cpp).
extern "C" [[gnu::weak]] void renderTraceWindow(int frames, long ns);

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
	std::vector<float> loads; // each window's render over its own length
	frames.reserve(total * 2);
	auto const most = static_cast<size_t>(std::clamp(envSeconds("HEADLESS_RENDER_WINDOW", 128), 4., 128.));
	std::chrono::nanoseconds spent{0};
	bool const paced = std::getenv("HEADLESS_RENDER_PACED") != nullptr;
	auto const began = std::chrono::steady_clock::now();
	while (frames.size() < total * 2) {
		// As the firmware's offline stem export does (audio_engine.cpp, routine()): every cluster asked for read before the
		// next window renders.
		CHECK(offline_render::readWhatWasAskedFor());
		if (paced) {
			std::this_thread::sleep_until(began + std::chrono::nanoseconds(static_cast<int64_t>(frames.size() / 2) * 1'000'000'000 / 44100));
		}
		auto const start = std::chrono::steady_clock::now();
		std::span<StereoSample const> const window = offline_render::window(most);
		std::chrono::nanoseconds const took = std::chrono::steady_clock::now() - start;
		spent += took;
		loads.push_back(static_cast<float>(static_cast<double>(took.count()) * 44.1e-6 / static_cast<double>(window.size())));
		if (renderTraceWindow != nullptr) {
			renderTraceWindow(static_cast<int>(window.size()), static_cast<long>(took.count()));
		}
		for (StereoSample const& sample : window) {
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
	printf("\nrendered %.1f s of the card's song to %s in %.3f s (%.2f %% of real time)\n", seconds, path,
	       static_cast<double>(spent.count()) * 1e-9, static_cast<double>(spent.count()) * 1e-7 / seconds);
	std::ranges::sort(loads);
	auto const at = [&](double share) { return 100 * loads[std::min(loads.size() - 1, static_cast<size_t>(share * static_cast<double>(loads.size())))]; };
	printf("each window's render, %% of its length: median %.1f, 99 %% %.1f, 99.9 %% %.1f, worst %.1f\n", at(.5), at(.99), at(.999),
	       at(1));
#ifdef DELUQ_LANES
	printf("%s\n", voice_lanes::describe().c_str());
	CHECK_EQUAL(0, voice_lanes::stats().misfits);
#ifdef DELUQ_LANES_CHECK
	printf("overlap check: %llu accesses looked at, %llu overlaps\n", (unsigned long long)voice_lanes::check::accesses(),
	       (unsigned long long)voice_lanes::check::overlaps());
	CHECK_EQUAL(0, voice_lanes::check::overlaps());
#endif
#endif
}
