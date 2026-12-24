/* SPDX-License-Identifier: GPL-3.0-or-later */
// Renders a 16-step acid line through the 303 voice to a 16-bit stereo WAV: 8 bars at 130 BPM, dry, the cutoff
// and resonance opening over the bars. Also prints the render's cost. Usage: bass303_render out.wav [own|open303 [slides]|patterns|events <file> <frames>], --bench, or
// --hash [folder]
#include "bass303_hosted.h"
#include "open303_hosted.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

using hosted::Bass303;
using hosted::Open303;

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
// Long slides and an accent run: three- and four-step slides, then five accents in a row.
constexpr Step kSlideLine[16] = {
    {45, false, true},  {57, false, true},  {52, false, true},  {45, false, false},
    {45, true, false},  {45, true, false},  {48, true, false},  {45, true, false},
    {52, true, false},  {40, false, true},  {52, false, true},  {64, false, true},
    {57, false, false}, {0, false, false},  {43, true, true},   {45, false, false},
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

// The worst case: one note held, so nothing is skipped as silence. 20 s, in the Deluge's 128-frame blocks.
template <class E> void bench(const char* name) {
	E b;
	b.setParam(E::kResonance, 127);
	b.setParam(E::kDecay, 127);
	std::vector<int32_t> block(256);
	b.noteOn(33, 127);
	const int blocks = 20 * kRate / 128;
	const auto t0 = std::chrono::steady_clock::now();
	for (int i = 0; i < blocks; i++) {
		b.renderAdd(block.data(), 128);
	}
	const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	std::printf("%s, held note: %.1f ns a frame, %.3f%% of one core at 44100 Hz (sounding: %d)\n", name,
	            1e9 * s / (blocks * 128), 100.0 * s / 20.0, b.sounding() ? 1 : 0);
}

template <class E> std::vector<int32_t> play(const Step* line, int bars, bool slides) {
	const int steps = bars * 16;
	const int total = static_cast<int>(steps * kStepFrames) + kRate; // a second of tail
	std::vector<int32_t> mix(static_cast<size_t>(total) * 2, 0);
	E e;
	if (slides) {
		e.setParam(Open303::kSlideTime, 60); // long slides, for the line that shows them
	}
	e.setParam(E::kEnvMod, 90);
	e.setParam(E::kDecay, 30);
	e.setParam(E::kAccent, 110);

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
		e.setParam(E::kCutoff, 36 + static_cast<int>(60 * along));
		e.setParam(E::kResonance, 50 + static_cast<int>(70 * along));
		const Step& step = line[s % 16];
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

	return mix;
}

// Four patterns in a row for a listener, Open303 only: a rolling acid line, a slow squelch, a square-wave bass with
// accents, and high resonance with drive. Three bars each at 130 BPM, half a second between.
struct Pattern {
	const Step* line;
	int stepsPerNote; // 16ths a step of the line lasts
	int pots[Open303::kParamCount];
};
constexpr Step kSquelch[16] = { // long notes, so the envelope's whole sweep is heard
    {33, false, false}, {33, true, false},  {36, false, true},  {33, false, false},
    {40, true, false},  {33, false, true},  {31, false, false}, {33, true, false},
    {33, false, false}, {45, true, true},   {33, false, false}, {36, false, false},
    {33, true, false},  {31, false, true},  {33, false, false}, {40, true, false},
};
constexpr Step kSquareBass[16] = {
    {33, true, false},  {0, false, false},  {33, false, false}, {33, true, false},
    {0, false, false},  {33, false, false}, {45, true, false},  {33, false, false},
    {36, true, false},  {0, false, false},  {36, false, false}, {36, true, false},
    {0, false, false},  {31, false, true},  {33, true, false},  {45, false, false},
};
constexpr Step kScream[16] = {
    {45, true, false},  {57, false, true},  {45, false, false}, {48, true, true},
    {60, false, false}, {45, false, false}, {57, true, false},  {45, false, true},
    {52, false, false}, {45, true, false},  {64, true, true},   {57, false, false},
    {45, false, false}, {55, true, true},   {57, false, false}, {45, true, false},
};
//                    cutoff reso env decay accent wave tune vol drive type slide accdec
constexpr Pattern kPatterns[4] = {
    {kLine, 1,        {50, 90, 85, 40, 100, 0, 64, 96, 0, 1, 21, 7}},
    {kSquelch, 4,     {25, 105, 115, 110, 90, 0, 64, 96, 0, 1, 40, 40}},
    {kSquareBass, 1,  {45, 60, 70, 30, 110, 1, 64, 96, 0, 1, 21, 7}},
    {kScream, 1,      {70, 122, 100, 60, 120, 0, 64, 106, 80, 2, 30, 20}},
};

std::vector<int32_t> playPatterns() {
	const int bars = 3;
	const int section = static_cast<int>(bars * 16 * kStepFrames);
	const int gap = kRate / 2;
	const int total = 4 * (section + gap) + kRate; // the last tail in full
	std::vector<int32_t> mix(static_cast<size_t>(total) * 2, 0);
	Open303 e;
	int at = 0;
	auto renderTo = [&](int to) {
		while (at < to) {
			const int n = to - at < 128 ? to - at : 128;
			e.renderAdd(mix.data() + 2 * at, static_cast<size_t>(n));
			at += n;
		}
	};
	for (int p = 0; p < 4; p++) {
		const Pattern& pattern = kPatterns[p];
		const int base = p * (section + gap);
		renderTo(base);
		for (int id = 0; id < Open303::kParamCount; id++) {
			e.setParam(id, pattern.pots[id]);
		}
		const int steps = bars * 16 / pattern.stepsPerNote;
		const double stepFrames = kStepFrames * pattern.stepsPerNote;
		int held = 0;
		bool heldSlides = false;
		for (int s = 0; s < steps; s++) {
			const int start = base + static_cast<int>(s * stepFrames);
			renderTo(start);
			if (p == 0) { // the rolling line opens up as it goes
				e.setParam(Open303::kCutoff, 50 + 60 * s / (steps - 1));
			}
			const Step& step = pattern.line[s % 16];
			const int before = held;
			if (step.note != 0) {
				e.noteOn(step.note, step.accent ? 127 : 80);
			}
			if (before != 0 && heldSlides) {
				e.noteOff(before);
			}
			held = step.note;
			heldSlides = step.slide && step.note != 0;
			if (held != 0 && !heldSlides) {
				renderTo(start + static_cast<int>(stepFrames * (pattern.stepsPerNote > 1 ? 0.85 : 0.55)));
				e.noteOff(held);
				held = 0;
			}
		}
		renderTo(base + section);
		e.allNotesOff();
	}
	renderTo(total);
	return mix;
}

// A list of events through Open303, for a line written elsewhere (a song's 303 before the engine hosts it): each
// line is "<frame> on <note> <velocity>", "<frame> off <note> 0" or "<frame> p <param> <value>", in order of frame.
std::vector<int32_t> playEvents(const char* path, int total) {
	std::vector<int32_t> mix(static_cast<size_t>(total) * 2, 0);
	std::FILE* f = std::fopen(path, "r");
	if (f == nullptr) {
		std::fprintf(stderr, "no event file at %s\n", path);
		return mix;
	}
	Open303 e;
	int at = 0;
	long frame;
	char kind[8];
	int a, b;
	auto renderTo = [&](int to) {
		to = to > total ? total : to;
		while (at < to) {
			const int n = to - at < 128 ? to - at : 128;
			e.renderAdd(mix.data() + 2 * at, static_cast<size_t>(n));
			at += n;
		}
	};
	while (std::fscanf(f, "%ld %7s %d %d", &frame, kind, &a, &b) == 4) {
		renderTo(static_cast<int>(frame));
		if (kind[0] == 'p') {
			e.setParam(a, b);
		}
		else if (kind[1] == 'n') {
			e.noteOn(a, b);
		}
		else {
			e.noteOff(a);
		}
	}
	std::fclose(f);
	e.allNotesOff();
	renderTo(total);
	return mix;
}

// The samples as one number, and as a file of raw int32 if a folder is given: to compare one build with another.
template <class E> void hash(const char* name, const char* folder) {
	const std::vector<int32_t> mix = play<E>(kLine, kBars, false);
	uint64_t h = 1469598103934665603ULL;
	int64_t top = 0;
	for (int32_t v : mix) {
		h = (h ^ static_cast<uint32_t>(v)) * 1099511628211ULL;
		top = (v < 0 ? -static_cast<int64_t>(v) : v) > top ? (v < 0 ? -static_cast<int64_t>(v) : v) : top;
	}
	std::printf("HASH %s %016llx frames %zu peak %lld\n", name, static_cast<unsigned long long>(h), mix.size() / 2,
	            static_cast<long long>(top));
	if (folder != nullptr) {
		const std::string path = std::string(folder) + "/" + name + ".raw";
		if (std::FILE* f = std::fopen(path.c_str(), "wb")) {
			std::fwrite(mix.data(), sizeof(int32_t), mix.size(), f);
			std::fclose(f);
		}
	}
}

int main(int argc, char** argv) {
	if (argc == 2 && std::string_view(argv[1]) == "--bench") {
		bench<Bass303>("own");
		bench<Open303>("open303");
		return 0;
	}
	if (argc >= 2 && std::string_view(argv[1]) == "--hash") {
		hash<Bass303>("own", argc > 2 ? argv[2] : nullptr);
		hash<Open303>("open303", argc > 2 ? argv[2] : nullptr);
		return 0;
	}
	if (argc < 2) {
		std::fprintf(stderr, "usage: %s out.wav [own|open303 [slides]|patterns|events <file> <frames>] | --bench | --hash [folder]\n", argv[0]);
		return 2;
	}
	const bool open303 = argc > 2 && std::string_view(argv[2]) == "open303";
	const bool slides = argc > 3 && std::string_view(argv[3]) == "slides";
	const bool patterns = argc > 2 && std::string_view(argv[2]) == "patterns";
	const bool events = argc > 4 && std::string_view(argv[2]) == "events";
	const std::vector<int32_t> mix = events ? playEvents(argv[3], std::atoi(argv[4])) : patterns ? playPatterns() : open303 ? play<Open303>(slides ? kSlideLine : kLine, slides ? 6 : kBars, slides)
	                                         : play<Bass303>(kLine, kBars, false);
	const int total = static_cast<int>(mix.size() / 2);
	std::FILE* f = std::fopen(argv[1], "wb");
	if (f == nullptr) {
		return 1;
	}
	// Q31 to 16 bits with the gain that puts this render's peak at -3 dBFS (the level in a mix is the engine's
	// business, kOutputScale; a clip is for listening).
	int32_t top = 1;
	for (int32_t v : mix) {
		top = (v < 0 ? -v : v) > top ? (v < 0 ? -v : v) : top;
	}
	const int32_t wavDivide = top / 23197 + 1;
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
	for (int32_t v : mix) {
		int32_t s16 = v / wavDivide;
		s16 = s16 > 32767 ? 32767 : (s16 < -32768 ? -32768 : s16);
		put(f, static_cast<uint32_t>(s16) & 0xFFFF, 2);
	}
	std::fclose(f);
	return 0;
}
