/* SPDX-License-Identifier: GPL-3.0-or-later */
// Renders a 16-step acid line through the 303 voice to a 16-bit stereo WAV: 8 bars at 130 BPM, dry, the cutoff
// and resonance opening over the bars. Also prints the render's cost. Usage: bass303_render out.wav
#include "bass303_hosted.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

using hosted::Bass303;

namespace {
struct Step {
	int note;    // 0 is a rest
	bool accent; // velocity 127 against 80
	bool slide;  // held into the next step
};
// A minor, the root on A2 (110 Hz): low enough for a bass line, high enough for a phone's speaker.
constexpr Step kLine[16] = {
    {45, true, false},  {45, false, false}, {57, false, true},  {45, false, false},
    {0, false, false},  {48, true, false},  {45, false, true},  {52, false, false},
    {45, true, false},  {57, false, false}, {45, false, false}, {55, true, true},
    {57, false, false}, {45, false, false}, {43, true, true},   {45, false, false},
};
constexpr int kRate = 44100;
constexpr int kBars = 8;
constexpr double kStepFrames = kRate * 60.0 / 130.0 / 4.0;

void put(std::FILE* f, uint32_t v, int bytes) {
	for (int i = 0; i < bytes; i++) {
		std::fputc(static_cast<int>((v >> (8 * i)) & 0xFF), f);
	}
}
} // namespace

int main(int argc, char** argv) {
	if (argc == 2 && std::string_view(argv[1]) == "--bench") {
		// The worst case: one note held, so nothing is skipped as silence. 20 s, in the Deluge's 128-frame blocks.
		Bass303 b;
		b.setParam(Bass303::kResonance, 127);
		b.setParam(Bass303::kDecay, 127);
		std::vector<int32_t> block(256);
		b.noteOn(33, 127);
		const int blocks = 20 * kRate / 128;
		const auto t0 = std::chrono::steady_clock::now();
		for (int i = 0; i < blocks; i++) {
			b.renderAdd(block.data(), 128);
		}
		const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		std::printf("held note: %.1f ns a frame, %.3f%% of one core at 44100 Hz (sounding: %d)\n",
		            1e9 * s / (blocks * 128), 100.0 * s / 20.0, b.sounding() ? 1 : 0);
		return 0;
	}
	if (argc < 2) {
		std::fprintf(stderr, "usage: %s out.wav\n", argv[0]);
		return 2;
	}
	const int steps = kBars * 16;
	const int total = static_cast<int>(steps * kStepFrames) + kRate; // a second of tail
	std::vector<int32_t> mix(static_cast<size_t>(total) * 2, 0);
	Bass303 e;
	e.setParam(Bass303::kEnvMod, 90);
	e.setParam(Bass303::kDecay, 30);
	e.setParam(Bass303::kAccent, 110);

	// Events land on block edges, as the Deluge gives them: at most 128 frames a block.
	int at = 0;
	int held = 0;
	bool heldSlides = false;
	const auto began = std::chrono::steady_clock::now();
	auto renderTo = [&](int to) {
		while (at < to) {
			const int n = to - at < 128 ? to - at : 128;
			e.renderAdd(mix.data() + 2 * at, static_cast<size_t>(n));
			at += n;
		}
	};
	for (int s = 0; s < steps; s++) {
		const int start = static_cast<int>(s * kStepFrames);
		renderTo(start);
		const double along = static_cast<double>(s) / (steps - 1);
		e.setParam(Bass303::kCutoff, 36 + static_cast<int>(60 * along));
		e.setParam(Bass303::kResonance, 50 + static_cast<int>(70 * along));
		const Step& step = kLine[s % 16];
		const int before = held;
		if (step.note != 0) {
			e.noteOn(step.note, step.accent ? 127 : 80);
		}
		if (before != 0 && heldSlides) {
			e.noteOff(before); // the note that slid into this one
		}
		held = step.note;
		heldSlides = step.slide;
		if (held != 0 && !step.slide) {
			renderTo(start + static_cast<int>(kStepFrames * 0.55));
			e.noteOff(held);
			held = 0;
		}
	}
	renderTo(static_cast<int>(steps * kStepFrames));
	e.allNotesOff();
	renderTo(total);
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
	std::printf("rendered %d frames in %.4f s: %.1f ns a frame, %.0f times real time\n", total, seconds,
	            1e9 * seconds / total, total / (seconds * kRate));

	std::FILE* f = std::fopen(argv[1], "wb");
	if (f == nullptr) {
		return 1;
	}
	const uint32_t bytes = static_cast<uint32_t>(total) * 4;
	std::fputs("RIFF", f);
	put(f, 36 + bytes, 4);
	std::fputs("WAVEfmt ", f);
	put(f, 16, 4);
	put(f, 1, 2);
	put(f, 2, 2);
	put(f, kRate, 4);
	put(f, kRate * 4, 4);
	put(f, 4, 2);
	put(f, 16, 2);
	std::fputs("data", f);
	put(f, bytes, 4);
	// Q31 at the Sound's level to 16 bits, with 22 dB of gain so the clip peaks a few dB under full scale.
	for (int32_t v : mix) {
		int32_t s16 = v / 2600;
		s16 = s16 > 32767 ? 32767 : (s16 < -32768 ? -32768 : s16);
		put(f, static_cast<uint32_t>(s16) & 0xFFFF, 2);
	}
	std::fclose(f);
	return 0;
}
