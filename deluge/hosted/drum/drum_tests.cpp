/* SPDX-License-Identifier: GPL-3.0-or-later */
// The DRUM voice through hosted::Engine only. No firmware and no test framework: run.sh builds it with g++.
#include "drum_hosted.h"
#include "drum_reference.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

using hosted::Drum;

// Every allocation of the program is counted, so a test can say that a stretch of calls made none.
static long allocations = 0;
void* operator new(std::size_t size) {
	allocations++;
	void* p = std::malloc(size);
	if (p == nullptr) {
		std::abort();
	}
	return p;
}
void operator delete(void* p) noexcept {
	std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
	std::free(p);
}

static int failures = 0;
#define CHECK(what)                                                                                                    \
	do {                                                                                                               \
		if (!(what)) {                                                                                                 \
			std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #what);                                                 \
			failures++;                                                                                                \
		}                                                                                                              \
	} while (0)

static constexpr int kRate = 44100;
static constexpr double kScale = 33554432.0; // the engine's 1.0 (2^25 of the Q31)
static constexpr double kPi = 3.14159265358979323846;

// Left channel in the voice's own units (1.0 is a plain full hit's limit).
static std::vector<double> render(hosted::Engine& e, int frames, int block = 64) {
	std::vector<int32_t> buf(static_cast<size_t>(frames) * 2, 0);
	for (int at = 0; at < frames; at += block) {
		e.renderAdd(buf.data() + 2 * at, static_cast<size_t>(frames - at < block ? frames - at : block));
	}
	std::vector<double> out(static_cast<size_t>(frames));
	for (int i = 0; i < frames; i++) {
		out[static_cast<size_t>(i)] = buf[static_cast<size_t>(2 * i)] / kScale;
	}
	return out;
}
static double rms(const std::vector<double>& x, int from, int to) {
	double sum = 0;
	for (int i = from; i < to; i++) {
		sum += x[static_cast<size_t>(i)] * x[static_cast<size_t>(i)];
	}
	return std::sqrt(sum / (to - from));
}
static double peak(const std::vector<double>& x, int from = 0, int to = -1) {
	double p = 0;
	for (int i = from; i < (to < 0 ? static_cast<int>(x.size()) : to); i++) {
		p = std::max(p, std::fabs(x[static_cast<size_t>(i)]));
	}
	return p;
}
// The last frame over 1 % of the peak, in frames: how long the sound is.
static int length(const std::vector<double>& x) {
	const double floor = 0.01 * peak(x);
	for (int i = static_cast<int>(x.size()) - 1; i >= 0; i--) {
		if (std::fabs(x[static_cast<size_t>(i)]) > floor) {
			return i;
		}
	}
	return 0;
}
// Pitch over a stretch, from upward zero crossings.
static double pitchHz(const std::vector<double>& x, int from, int to) {
	double first = -1, last = -1;
	int count = 0;
	for (int i = from + 1; i < to; i++) {
		const double a = x[static_cast<size_t>(i - 1)], b = x[static_cast<size_t>(i)];
		if (a < 0 && b >= 0) {
			const double at = i - 1 + a / (a - b);
			if (first < 0) {
				first = at;
			}
			last = at;
			count++;
		}
	}
	return count > 1 ? (count - 1) * kRate / (last - first) : 0;
}
// The power at each frequency of `n` frames from `from` (a power of two; Hann window; bin k is k * 44100 / n Hz).
static std::vector<double> spectrum(const std::vector<double>& x, int from, int n) {
	std::vector<double> re(static_cast<size_t>(n)), im(static_cast<size_t>(n), 0.0);
	for (int i = 0; i < n; i++) {
		re[static_cast<size_t>(i)] = x[static_cast<size_t>(from + i)] * (0.5 - 0.5 * std::cos(2 * kPi * i / n));
	}
	for (int i = 1, j = 0; i < n; i++) { // bit reversal
		int bit = n >> 1;
		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			std::swap(re[static_cast<size_t>(i)], re[static_cast<size_t>(j)]);
		}
	}
	for (int len = 2; len <= n; len <<= 1) {
		const double angle = -2 * kPi / len;
		for (int start = 0; start < n; start += len) {
			for (int k = 0; k < len / 2; k++) {
				const double c = std::cos(angle * k), sn = std::sin(angle * k);
				const size_t u = static_cast<size_t>(start + k), v = static_cast<size_t>(start + k + len / 2);
				const double tr = re[v] * c - im[v] * sn, ti = re[v] * sn + im[v] * c;
				re[v] = re[u] - tr;
				im[v] = im[u] - ti;
				re[u] += tr;
				im[u] += ti;
			}
		}
	}
	std::vector<double> power(static_cast<size_t>(n / 2));
	for (int bin = 0; bin < n / 2; bin++) {
		power[static_cast<size_t>(bin)] = re[static_cast<size_t>(bin)] * re[static_cast<size_t>(bin)]
		                                  + im[static_cast<size_t>(bin)] * im[static_cast<size_t>(bin)];
	}
	return power;
}
static double band(const std::vector<double>& power, int n, double lo, double hi) {
	double sum = 0;
	for (int bin = 1; bin < n / 2; bin++) {
		const double hz = static_cast<double>(bin) * kRate / n;
		if (hz >= lo && hz < hi) {
			sum += power[static_cast<size_t>(bin)];
		}
	}
	return sum;
}
static double db(double ratio) {
	return 10 * std::log10(ratio + 1e-30);
}

// A plain tone: one wave, no drop, no noise, no drive to speak of.
static void plain(Drum& e, int wave, int note = 69) {
	const int pots[Drum::kParamCount] = {note, 0, 40, 100, 80, 40, 0, 0, wave, 64, 0, 64, 20, 0, 0, 0, 0, 96, 0, 0, 64, 64, 0};
	for (int id = 0; id < Drum::kParamCount; id++) {
		e.setParam(id, pots[id]);
	}
}

static void restTests() {
	Drum e;
	CHECK(!e.sounding()); // nothing before a hit, and nothing added
	CHECK(peak(render(e, 4096)) == 0.0);
	e.noteOn(60, 127);
	CHECK(e.sounding());
	const auto x = render(e, 2 * kRate);
	CHECK(peak(x) > 0.5);
	CHECK(!e.sounding()); // the hit rang out by itself
	CHECK(peak(render(e, 4096)) == 0.0);
	e.noteOn(60, 127);
	e.noteOff(60); // a drum rings out
	CHECK(e.sounding() && peak(render(e, 2000)) > 0.5);
	e.allSoundOff();
	CHECK(!e.sounding() && peak(render(e, 2000)) == 0.0);
	e.noteOn(60, 0); // not a note
	e.noteOn(128, 100);
	CHECK(!e.sounding());
	{ // a choke: gone in 30 ms, with no step in it
		Drum hat;
		hat.loadPreset(3); // OPEN HAT
		hat.noteOn(60, 127);
		const auto open = render(hat, 2000);
		hat.allNotesOff(); // a stop: a drum rings out
		CHECK(peak(render(hat, 500)) > 0.3 * peak(open));
		hat.choke();
		const auto after = render(hat, kRate);
		CHECK(peak(after, 1323) < 0.002 * peak(open));
		CHECK(!hat.sounding());
		CHECK(std::fabs(after[0]) < 1.5 * peak(open));
	}
}

static void toneTests() {
	for (int wave = 0; wave <= 3; wave++) { // A4 is 440 Hz with every wave, and a key is a semitone
		Drum e;
		plain(e, wave);
		e.noteOn(60, 127);
		const auto x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 4000, 30000) - 440.0) < 0.5);
		e.noteOn(72, 127);
		CHECK(std::fabs(pitchHz(render(e, kRate), 4000, 30000) - 880.0) < 1.0);
		e.noteOn(48, 127);
		CHECK(std::fabs(pitchHz(render(e, kRate), 4000, 30000) - 220.0) < 0.3);
	}
	{ // the fine tuning: 50 cents each way
		Drum e;
		plain(e, 0);
		e.setParam(Drum::kFine, 127);
		e.noteOn(60, 127);
		CHECK(std::fabs(pitchHz(render(e, kRate), 4000, 30000) - 440.0 * std::pow(2.0, 63.0 / 64 * 0.5 / 12)) < 0.5);
	}
	{ // every hit starts the wave anew: two hits are the same samples, whenever the second comes
		Drum e;
		plain(e, 2);
		e.noteOn(60, 127);
		const auto first = render(e, 3000);
		render(e, 1234);
		e.noteOn(60, 127);
		CHECK(render(e, 3000) == first);
		CHECK(std::fabs(first[0]) < 0.02); // a saw starts at its middle, not with a step
	}
	{ // the drop: the hit starts DROP semitones up and falls to the pitch with DROP TIME's time constant
		Drum e;
		plain(e, 0, 45); // 110 Hz
		e.setParam(Drum::kDrop, 48);     // 24 semitones
		e.setParam(Drum::kDropTime, 72); // 51 ms
		e.setParam(Drum::kToneDecay, 127);
		e.noteOn(60, 127);
		const auto x = render(e, kRate);
		const double start = pitchHz(x, 0, 300);
		std::printf("drop of 24 semitones onto 110 Hz: %.0f Hz over the first 7 ms, %.1f Hz after 0.7 s\n", start,
		            pitchHz(x, 30000, 44000));
		CHECK(start > 330.0 && start < 440.0); // 440 at the hit, 404 Hz by 3 ms
		CHECK(std::fabs(pitchHz(x, 30000, 44000) - 110.0) < 0.3);
		const double mid = pitchHz(x, 2000, 2500); // at 51 ms: 24 / e semitones left
		CHECK(std::fabs(12 * std::log2(mid / 110.0) - 24 / std::exp(1.0)) < 1.0);
		e.setParam(Drum::kDropTime, 30); // 5 ms: there much sooner
		e.noteOn(60, 127);
		CHECK(std::fabs(pitchHz(render(e, kRate), 2000, 4000) - 110.0) < 1.0);
	}
	{ // the decay: a time constant, so 8.7 dB down after one of them
		Drum e;
		plain(e, 0);
		e.setParam(Drum::kToneDecay, 73); // 2 ms * 2^(73 * 10.5 / 127): 131 ms
		e.noteOn(60, 127);
		const auto x = render(e, kRate);
		const double tau = 0.002 * std::pow(2.0, 73 * 10.5 / 127) * kRate;
		// from two to three of them: by then the level is under where the soft limit bends it
		const int two = static_cast<int>(2 * tau), three = static_cast<int>(3 * tau);
		const double fall = 20 * std::log10(rms(x, three, three + 441) / rms(x, two, two + 441));
		CHECK(std::fabs(fall + 8.69) < 0.3);
		e.setParam(Drum::kToneAttack, 100); // an attack: quiet at the hit, full by 39 ms
		e.noteOn(60, 127);
		const auto y = render(e, kRate);
		CHECK(peak(y, 0, 100) < 0.1 * peak(y));
	}
	{ // a pure sine: once the hit has fallen under where the limit bends it (26 dB down, two seconds in), the
	  // wave's own harmonics are 80 dB under it. At the hit the limit adds a third harmonic, as it did in the clip.
		Drum e;
		plain(e, 0, 57); // 220 Hz
		e.setParam(Drum::kToneDecay, 100); // 0.62 s
		e.noteOn(60, 127);
		const auto x = render(e, 3 * kRate);
		const auto p = spectrum(x, 2 * kRate, 8192);
		double worst = 0;
		for (int h = 2; h <= 9; h++) {
			worst = std::max(worst, band(p, 8192, 220.0 * h - 12, 220.0 * h + 12));
		}
		std::printf("sine at 220 Hz, 26 dB down: its strongest harmonic %.1f dB under it\n",
		            -db(worst / band(p, 8192, 208, 232)));
		CHECK(db(worst / band(p, 8192, 208, 232)) < -55.0);
	}
}

// How far under the fundamental the strongest partial lies that is no harmonic of `f0`: what folded back. The
// decay (`tau` frames) is undone first, or each harmonic's skirt would be taken for a stray partial.
static double strayDb(const std::vector<double>& x, int from, double f0, double tau, double top = 22050) {
	const int n = 8192; // 5.4 Hz a bin
	std::vector<double> flat(static_cast<size_t>(n));
	for (int i = 0; i < n; i++) {
		flat[static_cast<size_t>(i)] = x[static_cast<size_t>(from + i)] * std::exp(i / tau);
	}
	const auto p = spectrum(flat, 0, n);
	double fundamental = 0, stray = 0;
	for (int bin = 8; bin < n / 2; bin++) {
		const double hz = bin * static_cast<double>(kRate) / n;
		const double harmonic = std::floor(hz / f0 + 0.5) * f0;
		if (std::fabs(hz - f0) < 12) {
			fundamental = std::max(fundamental, p[static_cast<size_t>(bin)]);
		}
		if (std::fabs(hz - harmonic) >= 65 && hz < top) { // clear of the window's own skirt around a harmonic
			stray = std::max(stray, p[static_cast<size_t>(bin)]);
		}
	}
	return db(fundamental / stray);
}

static void aliasTests() {
	const char* names[4] = {"sine", "triangle", "saw", "square"};
	const double tau = 0.002 * std::pow(2.0, 100 * 10.5 / 127) * kRate; // T DECAY 100: 0.62 s
	for (int wave = 1; wave <= 3; wave++) { // at C6 and C7
		double all[2], heard[2], hit[2];
		for (int k = 0; k < 2; k++) {
			Drum e;
			plain(e, wave, 84 + 12 * k);
			e.setParam(Drum::kToneDecay, 100);
			e.noteOn(60, 127);
			const auto x = render(e, 3 * kRate);
			const double f0 = 1046.5 * (k + 1);
			all[k] = strayDb(x, 2 * kRate, f0, tau);          // 28 dB down: the oscillator's edges alone
			heard[k] = strayDb(x, 2 * kRate, f0, tau, 12000); // of that, what lies under 12 kHz
			hit[k] = strayDb(x, 0, f0, tau, 12000);           // and at the hit, into the soft limit
		}
		std::printf("%s, what folds back, in dB under the fundamental at C6 and C7: %.1f and %.1f; under 12 kHz %.1f "
		            "and %.1f, and at the hit, where the limit bends it, %.1f and %.1f\n",
		            names[wave], all[0], all[1], heard[0], heard[1], hit[0], hit[1]);
		CHECK(all[0] > (wave == 1 ? 45.0 : 33.0) && all[1] > (wave == 1 ? 45.0 : 27.0));
		CHECK(heard[0] > (wave == 1 ? 60.0 : 45.0) && heard[1] > (wave == 1 ? 55.0 : 38.0));
		CHECK(hit[0] > 35.0 && hit[1] > 30.0);
	}
}

static void noiseTests() {
	{ // noise alone has no pitch, and the filter's three ends put it where they say
		double share[3][3];
		for (int type = 0; type < 3; type++) {
			Drum e;
			plain(e, 0);
			e.setParam(Drum::kMix, 127);
			e.setParam(Drum::kNoiseDecay, 127);
			e.setParam(Drum::kNoiseFilter, 78); // 1.6 kHz
			e.setParam(Drum::kFilterType, type == 0 ? 0 : (type == 1 ? 64 : 127));
			e.setParam(Drum::kFilterQ, 30);
			e.noteOn(60, 127);
			const auto x = render(e, kRate);
			const auto p = spectrum(x, 1000, 8192);
			const double all = band(p, 8192, 20, 22050);
			share[type][0] = db(band(p, 8192, 20, 500) / all);
			share[type][1] = db(band(p, 8192, 800, 3200) / all);
			share[type][2] = db(band(p, 8192, 6000, 22050) / all);
			double top = 0;
			for (double v : p) {
				top = std::max(top, v);
			}
			CHECK(top / all < 0.02); // no one partial holds much of it
		}
		std::printf("noise at 1.6 kHz, share under 500 Hz / 0.8-3.2 kHz / over 6 kHz: low %.0f %.0f %.0f dB, band %.0f "
		            "%.0f %.0f dB, high %.0f %.0f %.0f dB\n",
		            share[0][0], share[0][1], share[0][2], share[1][0], share[1][1], share[1][2], share[2][0],
		            share[2][1], share[2][2]);
		CHECK(share[0][0] > share[1][0] + 6 && share[0][2] < -20); // lowpass: the bottom, hardly any top
		CHECK(share[1][1] > -2 && share[1][0] < -8 && share[1][2] < -8);
		CHECK(share[2][2] > share[1][2] + 6 && share[2][0] < -20);
	}
	{ // a clap: the bursts 11 ms apart, each falling before the next, then the tail
		Drum e;
		e.loadPreset(4);
		e.noteOn(60, 127);
		const auto x = render(e, kRate);
		int bursts = 0;
		for (int b = 0; b < 4; b++) {
			const double head = rms(x, b * 485, b * 485 + 120), foot = rms(x, b * 485 + 340, b * 485 + 480);
			bursts += (b == 3 || head > 2.0 * foot) ? 1 : 0;
			if (b > 0) {
				CHECK(rms(x, b * 485, b * 485 + 120) > 1.8 * rms(x, b * 485 - 140, b * 485 - 5));
			}
		}
		CHECK(bursts == 4);
		CHECK(rms(x, 4 * 485, 4 * 485 + 2000) > 0.1 * rms(x, 0, 120)); // the tail goes on
	}
	{ // an attack on the noise: a shaker swells
		Drum e;
		e.loadPreset(13);
		e.noteOn(60, 127);
		const auto x = render(e, kRate);
		CHECK(rms(x, 0, 60) < 0.4 * rms(x, 400, 600));
	}
}

static void mixAndDriveTests() {
	{ // velocity: the level by v^1.5
		Drum e;
		plain(e, 0);
		e.noteOn(60, 127);
		const double loud = peak(render(e, 4000));
		e.noteOn(60, 64);
		const double soft = peak(render(e, 4000));
		CHECK(std::fabs(20 * std::log10(soft / loud) - 30 * std::log10(64.0 / 127)) < 0.3);
	}
	{ // drive: the level is made up, the wave is squarer (crest down), and nothing passes the limit
		Drum e;
		plain(e, 0, 45);
		e.setParam(Drum::kToneDecay, 127);
		e.noteOn(60, 127);
		const auto clean = render(e, 8000);
		e.setParam(Drum::kDrive, 127);
		e.noteOn(60, 127);
		const auto driven = render(e, 8000);
		CHECK(peak(driven) < 1.001 && peak(driven) > 0.9);
		CHECK(peak(driven) / rms(driven, 0, 8000) < 0.8 * peak(clean) / rms(clean, 0, 8000));
	}
	{ // every preset, every key and both ends of every live control: finite, within the volume's top, and it ends
		double worst = 0;
		for (int preset = 0; preset < Drum::kPresets; preset++) {
			for (int note : {0, 36, 60, 96, 127}) {
				for (int corner = 0; corner < 3; corner++) {
					Drum e;
					e.loadPreset(preset);
					for (int control = 0; control < 8 && corner > 0; control++) {
						e.setControl(control, corner == 1 ? -2147483647 - 1 : 2147483647);
					}
					e.noteOn(note, 127);
					const auto x = render(e, (corner == 2 ? 30 : 4) * kRate, 4096); // the longest decay is 27 s to 80 dB
					worst = std::max(worst, peak(x));
					CHECK(!e.sounding());
				}
			}
		}
		std::printf("every preset, key and corner: peak %.2f (the volume's top is 1.32, times 1.29 with no drive)\n", worst);
		CHECK(worst < 1.32 * 1.2858);
	}
}

// The listening clip Eric approved (2026-12-25) came from drum_reference.h's plain voice. The first eight presets
// are its eight drums, set by pots: each must be that sound, within what the pots' steps cost.
static void referenceTests() {
	using drum::Patch;
	Patch ref[8];
	// kick, snare, closed hat, open hat, clap, tom, zap, metal: drum_beat.cpp's kit
	ref[0].wave = 0; ref[0].pitchHz = 49; ref[0].dropSemis = 30; ref[0].dropTime = 0.032f; ref[0].toneDecay = 0.115f; ref[0].filterMorph = 1.6f; ref[0].filterHz = 2600; ref[0].filterQ = 0.7f; ref[0].noiseDecay = 0.006f; ref[0].mix = 0.34f; ref[0].drive = 0.16f; ref[0].level = 1.0f;
	ref[1].wave = 1; ref[1].pitchHz = 185; ref[1].dropSemis = 9; ref[1].dropTime = 0.012f; ref[1].toneDecay = 0.07f; ref[1].filterMorph = 1.45f; ref[1].filterHz = 3800; ref[1].filterQ = 0.7f; ref[1].noiseDecay = 0.085f; ref[1].mix = 0.6f; ref[1].drive = 0.3f; ref[1].level = 0.72f;
	ref[2].wave = 3; ref[2].pitchHz = 6000; ref[2].dropSemis = 0; ref[2].toneDecay = 0.01f; ref[2].filterMorph = 2.0f; ref[2].filterHz = 8200; ref[2].filterQ = 1.1f; ref[2].noiseDecay = 0.022f; ref[2].mix = 1.0f; ref[2].drive = 0.1f; ref[2].level = 0.36f;
	ref[3].wave = 3; ref[3].pitchHz = 6000; ref[3].dropSemis = 0; ref[3].toneDecay = 0.01f; ref[3].filterMorph = 2.0f; ref[3].filterHz = 7600; ref[3].filterQ = 1.3f; ref[3].noiseAttack = 0.002f; ref[3].noiseDecay = 0.13f; ref[3].mix = 1.0f; ref[3].drive = 0.1f; ref[3].level = 0.34f;
	ref[4].wave = 0; ref[4].pitchHz = 200; ref[4].toneDecay = 0.01f; ref[4].filterMorph = 1.0f; ref[4].filterHz = 1250; ref[4].filterQ = 1.6f; ref[4].noiseDecay = 0.11f; ref[4].clap = 3; ref[4].mix = 1.0f; ref[4].drive = 0.35f; ref[4].level = 0.5f;
	ref[5].wave = 0; ref[5].pitchHz = 98; ref[5].dropSemis = 9; ref[5].dropTime = 0.05f; ref[5].toneDecay = 0.10f; ref[5].filterMorph = 0.6f; ref[5].filterHz = 900; ref[5].filterQ = 0.9f; ref[5].noiseDecay = 0.012f; ref[5].mix = 0.22f; ref[5].drive = 0.2f; ref[5].level = 0.7f;
	ref[6].wave = 2; ref[6].pitchHz = 110; ref[6].dropSemis = 52; ref[6].dropTime = 0.035f; ref[6].toneDecay = 0.09f; ref[6].filterMorph = 2.0f; ref[6].filterHz = 5000; ref[6].noiseDecay = 0.01f; ref[6].mix = 0.06f; ref[6].drive = 0.4f; ref[6].level = 0.42f;
	ref[7].wave = 3; ref[7].pitchHz = 587; ref[7].dropSemis = 0; ref[7].toneDecay = 0.11f; ref[7].vibratoHz = 823; ref[7].vibratoSemis = 9.5f; ref[7].filterMorph = 1.0f; ref[7].filterHz = 6500; ref[7].filterQ = 4.0f; ref[7].noiseDecay = 0.05f; ref[7].mix = 0.22f; ref[7].drive = 0.2f; ref[7].level = 0.34f;
	static const double edges[9] = {20, 60, 120, 400, 1000, 2500, 6000, 12000, 22050};
	for (int i = 0; i < 8; i++) {
		for (int velocity : {127, 99}) { // the clip's loud hit and its medium one
			drum::Voice voice;
			voice.p = ref[i];
			voice.hit(velocity / 127.0f);
			std::vector<double> want(kRate);
			for (auto& v : want) {
				v = voice.next();
			}
			Drum e;
			e.loadPreset(i);
			e.noteOn(60, velocity);
			const auto got = render(e, kRate);
			const double level = 20 * std::log10(peak(got) / peak(want));
			const double loudness = 20 * std::log10(rms(got, 0, 4410) / rms(want, 0, 4410));
			const double longer = 100.0 * (length(got) - length(want)) / length(want);
			const auto a = spectrum(want, 0, 16384), b = spectrum(got, 0, 16384);
			const double all = band(a, 16384, 20, 22050);
			double worst = 0;
			for (int k = 0; k < 8; k++) {
				const double wa = band(a, 16384, edges[k], edges[k + 1]), wb = band(b, 16384, edges[k], edges[k + 1]);
				if (wa > 0.003 * all) { // a band that holds more than -25 dB of the sound
					worst = std::max(worst, std::fabs(db(wb / wa)));
				}
			}
			if (velocity == 127) {
				std::printf("%-10s against the clip's: peak %+.2f dB, first 100 ms %+.2f dB, length %+.1f %%, bands "
				            "within %.2f dB\n",
				            Drum::kPreset[i].name, level, loudness, longer, worst);
			}
			CHECK(std::fabs(level) < 0.5);
			CHECK(std::fabs(loudness) < 0.5);
			CHECK(std::fabs(longer) < 6.0); // a decay pot's step is 5.9 %
			CHECK(worst < 1.0);
		}
	}
}

// CLICK: a short burst at the hit, beside the noise part and whatever the mix. Off, there is nothing of it.
static void clickTests() {
	const auto hit = [](Drum& e, int velocity = 127) {
		e.noteOn(60, velocity);
		return render(e, kRate);
	};
	for (int preset : {0, 8, 9}) { // the kicks
		Drum e;
		e.loadPreset(preset);
		CHECK(e.param(Drum::kClick) == 0);
		const auto without = hit(e);
		for (int pot : {32, 80, 127}) {
			Drum c; // of its own: the noise goes on from hit to hit
			c.loadPreset(preset);
			c.setParam(Drum::kClick, pot);
			const auto with = hit(c);
			std::vector<double> added(with.size());
			for (size_t i = 0; i < added.size(); i++) {
				added[i] = with[i] - without[i];
			}
			const int last = [&] {
				int i = static_cast<int>(added.size()) - 1;
				while (i > 0 && added[static_cast<size_t>(i)] == 0.0) {
					i--;
				}
				return i;
			}();
			const auto fresh = [&] { // the burst alone: a sound with nothing else in it
				Drum bare;
				plain(bare, 0);
				bare.setParam(Drum::kToneDecay, 0);
				bare.setParam(Drum::kPitch, 0);
				bare.setParam(Drum::kToneAttack, 127); // still down when the click is over
				bare.setParam(Drum::kClick, pot);
				return hit(bare);
			}();
			std::vector<double> centered(1024, 0.0);
			std::copy(fresh.begin(), fresh.begin() + 220, centered.begin() + 402);
			const auto p = spectrum(centered, 0, 1024);
			const double inside = band(p, 1024, 1000, 6000) / band(p, 1024, 20, 22050);
			double sum = 0, half = 0;
			for (int i = 0; i < 230; i++) {
				sum += fresh[static_cast<size_t>(i)] * fresh[static_cast<size_t>(i)];
			}
			int most = 0; // where 90 % of its energy is past
			while (half < 0.9 * sum) {
				half += fresh[static_cast<size_t>(most)] * fresh[static_cast<size_t>(most)];
				most++;
			}
			const auto early = [](const std::vector<double>& x) { // the first 5 ms, in the middle of the window
				std::vector<double> padded(1024, 0.0);
				std::copy(x.begin(), x.begin() + 220, padded.begin() + 402);
				return band(spectrum(padded, 0, 1024), 1024, 1000, 6000);
			};
			const double more = db(early(with) / early(without));
			std::printf("%s, CLICK %d: over after %.1f ms, 90 %% of it by %.1f ms, %.0f %% of it at 1 to 6 kHz; there %+.1f dB "
			            "in the hit's first 5 ms, the peak %+.2f dB\n",
			            Drum::kPreset[preset].name, pot, last / 44.1, most / 44.1, 100 * inside, more,
			            20 * std::log10(peak(with) / peak(without)));
			CHECK(last >= 44 && last <= 221);
			CHECK(most >= 44 && most <= 221);
			CHECK(inside > 0.85);
			// HARD KICK is loud there by itself
			CHECK(more > (preset == 9 ? 0.3 : 1.8) * (pot == 127 ? 5.0 : (pot == 80 ? 4.0 : 1.0)));
			CHECK(peak(with) < 2 * peak(without));
			CHECK(std::fabs(added[0]) < 0.05); // no step
		}
	}
	{ // more of the pot is more of the click, and the same at every mix: not through the noise part, never idle
		double before = 0;
		for (int pot = 0; pot <= 127; pot += 16) {
			Drum e;
			plain(e, 0);
			e.setParam(Drum::kPitch, 0);
			e.setParam(Drum::kToneDecay, 0);
			e.setParam(Drum::kClick, pot);
			const double now = rms(hit(e), 0, 220);
			CHECK(pot == 0 || now > before);
			before = now;
		}
		for (int mix : {0, 64, 127}) {
			Drum e;
			e.setParam(Drum::kMix, mix);
			CHECK(e.settingIdle(1, 1) == nullptr);
		}
	}
	{ // it is over when the voice is shorter than it, and however time is cut the samples are the same
		std::vector<std::vector<double>> runs;
		for (int block : {1, 7, 64, 1000}) {
			Drum e;
			e.loadPreset(2);
			e.setParam(Drum::kNoiseDecay, 0);
			e.setParam(Drum::kClick, 100);
			e.noteOn(60, 110);
			auto x = render(e, 60, block);
			e.noteOn(64, 90);
			const auto y = render(e, 20000, block);
			CHECK(!e.sounding());
			x.insert(x.end(), y.begin(), y.end());
			runs.push_back(x);
		}
		for (size_t i = 1; i < runs.size(); i++) {
			CHECK(runs[i] == runs[0]);
		}
	}
}

// A sound without CLICK is saved as it was before there was one, so an older build reads it; one with it says version 2.
static void recordTests() {
	Drum e;
	uint8_t record[Drum::kRecordBytes];
	constexpr size_t kFirst = 5 + Drum::kClick, kSecond = kFirst + 1; // what versions 1 and 2 are long
	CHECK(e.save(record) == kFirst);
	CHECK(record[4] == 1);
	e.setParam(Drum::kClick, 77);
	CHECK(e.save(record) == kSecond);
	CHECK(std::memcmp(record, "DRUM\x02", 5) == 0);
	Drum other;
	CHECK(other.load(std::span<const uint8_t>(record, kSecond)));
	CHECK(other.param(Drum::kClick) == 77);
	CHECK(other.save(std::span<uint8_t>(record, kSecond - 1)) == 0); // no room
	CHECK(!other.load(std::span<const uint8_t>(record, kSecond - 1))); // version 2, cut short
	Drum plainKick;
	const size_t old = plainKick.save(record);
	uint8_t plainKickRecord[Drum::kRecordBytes];
	CHECK(plainKick.save(plainKickRecord) == old);
	CHECK(other.load(std::span<const uint8_t>(record, old)));
	CHECK(other.param(Drum::kClick) == 0); // an old record has none
	record[4] = 3;
	CHECK(!other.load(std::span<const uint8_t>(record, old)));
	// (EQ FREQ too, though it isn't heard without a gain: what was set comes back)
	for (int id : {Drum::kNoiseSlope, Drum::kEqFreq, Drum::kEqGain, Drum::kNoiseWidth}) { // any of these makes version 3
		Drum shaped;
		CHECK(shaped.param(id) == Drum::plainValue(id));
		shaped.setParam(id, 99);
		CHECK(shaped.save(std::span<uint8_t>(record, Drum::kRecordBytes - 1)) == 0);
		CHECK(shaped.save(record) == Drum::kRecordBytes);
		CHECK(std::memcmp(record, "DRUM\x03", 5) == 0);
		CHECK(other.load(record));
		for (int all = 0; all < Drum::kParamCount; all++) {
			CHECK(other.param(all) == shaped.param(all));
		}
		CHECK(other.load(std::span<const uint8_t>(plainKickRecord, old))); // and an older record puts it back to plain
		CHECK(other.param(id) == Drum::plainValue(id));
		record[4] = 4;
		CHECK(!other.load(record)); // a version from later on
	}
}

static uint64_t hashOf(const std::vector<double>& x);

// Left and right of a hit
struct Sides {
	std::vector<double> left, right;
};
static Sides sides(Drum& e, int frames, int block = 64) {
	std::vector<int32_t> buf(static_cast<size_t>(frames) * 2, 0);
	for (int at = 0; at < frames; at += block) {
		e.renderAdd(buf.data() + 2 * at, static_cast<size_t>(std::min(frames - at, block)));
	}
	Sides out;
	for (int i = 0; i < frames; i++) {
		out.left.push_back(buf[static_cast<size_t>(2 * i)] / kScale);
		out.right.push_back(buf[static_cast<size_t>(2 * i + 1)] / kScale);
	}
	return out;
}
// Noise alone, bright, with its decay and one more param
static void hiss(Drum& e, int decay) {
	plain(e, 0);
	e.setParam(Drum::kMix, 127);
	e.setParam(Drum::kFilterType, 127);
	e.setParam(Drum::kNoiseFilter, 40);
	e.setParam(Drum::kNoiseDecay, decay);
}
static int framesOf(Drum& e, int most) {
	std::vector<int32_t> buf(2 * 64);
	int frames = 0;
	while (e.sounding() && frames < most) {
		e.renderAdd(buf.data(), 64);
		frames += 64;
	}
	return frames;
}

// N SLOPE: the noise's decay from the exponential to a straight line that is at nothing after twice N DECAY's time
static void slopeTests() {
	const double tau = 0.002 * std::pow(2.0, 90 * 10.5 / 127) * kRate; // N DECAY 90
	const auto hit = [](int decay, int slope) {
		Drum e;
		hiss(e, decay);
		e.setParam(Drum::kNoiseSlope, slope);
		e.noteOn(60, 127);
		return render(e, 3 * kRate);
	};
	{ // straight: the level falls by the same amount in the same time, and is gone at the end
		Drum e;
		hiss(e, 90);
		e.setParam(Drum::kNoiseFilter, 127); // the very top alone: too quiet for the soft limit to bend it
		e.setParam(Drum::kNoiseSlope, 127);
		e.noteOn(60, 127);
		const auto x = render(e, 3 * kRate);
		const double start = rms(x, 0, 2000) / (1 - 1000 / (2 * tau));
		for (double part : {0.25, 0.5, 0.75}) {
			const int at = static_cast<int>(part * 2 * tau);
			const double level = rms(x, at - 1000, at + 1000) / start;
			std::printf("a straight decay, %.0f %% of the way: at %.2f of its start\n", 100 * part, level);
			CHECK(std::fabs(level - (1 - part)) < 0.06);
		}
		CHECK(peak(x, static_cast<int>(2 * tau * 0.98), static_cast<int>(2 * tau)) < 0.05 * peak(x));
		CHECK(peak(x, static_cast<int>(2 * tau * 1.005)) == 0.0);
	}
	{ // in between it bends from one to the other: over sooner, as much sound in all, never a jump from step to step
		const double all = rms(hit(60, 0), 0, 3 * kRate); // and the loudness hardly moves
		int before = 1 << 30;
		for (int slope = 0; slope <= 127; slope++) {
			Drum e;
			hiss(e, 60);
			e.setParam(Drum::kNoiseSlope, slope);
			e.noteOn(60, 127);
			const int frames = framesOf(e, 60 * kRate);
			CHECK(!e.sounding());
			CHECK(frames <= before + 64 && (slope == 0 || frames > 0.8 * before));
			before = frames;
			CHECK(std::fabs(20 * std::log10(rms(hit(60, slope), 0, 3 * kRate) / all)) < 1.5);
		}
	}
	for (int decay : {0, 1, 64, 126, 127}) { // it ends, whatever the time, with a clap and an attack too
		for (int slope : {1, 2, 60, 125, 126, 127}) {
			for (int kind = 0; kind < 3; kind++) {
				Drum e;
				hiss(e, decay);
				e.setParam(Drum::kNoiseSlope, slope);
				e.setParam(kind == 1 ? Drum::kClap : Drum::kNoiseAttack, kind == 0 ? 0 : 4);
				e.noteOn(60, 127);
				const double longest = 0.002 * std::pow(2.0, decay * 10.5 / 127) * kRate * 9.3 + 4 * 485 + 400;
				CHECK(framesOf(e, 60 * kRate) < longest + 64);
				CHECK(!e.sounding());
			}
		}
	}
	{ // a tone that outlives the noise goes on as if the noise were not there: its envelope stays at nothing
		Drum both, alone;
		for (Drum* e : {&both, &alone}) {
			plain(*e, 0);
			e->setParam(Drum::kMix, 64);
			e->setParam(Drum::kNoiseDecay, 30);
			e->setParam(Drum::kNoiseSlope, e == &both ? 127 : 0);
			e->noteOn(60, 127);
		}
		const auto x = render(both, kRate), y = render(alone, kRate);
		double most = 0;
		for (size_t i = 11025; i < x.size(); i++) {
			most = std::max(most, std::fabs(x[i] - y[i]));
		}
		CHECK(most < 1e-6 && peak(x, 11025) > 0.05);
	}
}

// EQ FREQ and EQ GAIN: a peak or a dip after the drive, over the whole sound
static void eqTests() {
	const auto hit = [](int freq, int gain, int drive = 90) {
		Drum e;
		hiss(e, 127);
		e.setParam(Drum::kNoiseFilter, 0);
		e.setParam(Drum::kDrive, drive);
		e.setParam(Drum::kEqFreq, freq);
		e.setParam(Drum::kEqGain, gain);
		e.noteOn(60, 127);
		return render(e, kRate);
	};
	const auto flat = hit(64, 64);
	CHECK(hit(0, 64) == flat && hit(127, 64) == flat); // no gain: the same samples wherever it stands
	const auto before = spectrum(flat, 4000, 16384);
	for (int freq : {30, 64, 100}) {
		const double hz = 440 * std::pow(2.0, (28 + freq * 104.0 / 127 - 69) / 12);
		for (int gain : {1, 32, 96, 127}) {
			const double want = (gain - 64) * 15.0 / 63;
			const auto after = spectrum(hit(freq, gain), 4000, 16384);
			const auto change = [&](double from, double to) {
				return db(band(after, 16384, from, to) / band(before, 16384, from, to));
			};
			const double middle = change(hz / 1.04, hz * 1.04), below = change(hz / 32, hz / 16);
			std::printf("EQ at %.0f Hz by %+.1f dB: %+.1f dB there, %+.1f dB four to five octaves under it\n", hz, want, middle, below);
			CHECK(std::fabs(middle - want) < 0.5);
			CHECK(hz / 32 < 20 || std::fabs(below) < 0.5);
			CHECK(std::fabs(change(hz / 1.6, hz / 1.4)) < std::fabs(want)); // less beside it
			CHECK(change(hz / 1.6, hz / 1.4) * want > 0);
		}
	}
	CHECK(hit(64, 0) == hit(64, 1)); // the two lowest are one step
	{ // a low peak that still rings when the drum is over: no step at the end, and it ends
		Drum e;
		hiss(e, 10);
		e.setParam(Drum::kNoiseSlope, 127);
		e.setParam(Drum::kEqFreq, 0);
		e.setParam(Drum::kEqGain, 127);
		e.setParam(Drum::kNoiseFilter, 0);
		e.setParam(Drum::kFilterType, 0);
		e.noteOn(60, 127);
		const auto x = render(e, kRate);
		CHECK(!e.sounding());
		int last = kRate - 1;
		while (last > 0 && x[static_cast<size_t>(last)] == 0.0) {
			last--;
		}
		CHECK(std::fabs(x[static_cast<size_t>(last)]) < 0.0005); // 66 dB under a full hit
	}
	{ // nor does it keep a long, driven tone alive: the voice ends when the tone is over, but for the peak's own ring
		int frames[2];
		for (int k = 0; k < 2; k++) {
			Drum e;
			plain(e, 0, 33);
			e.setParam(Drum::kDrive, 127);
			e.setParam(Drum::kEqFreq, 0);
			e.setParam(Drum::kEqGain, k == 0 ? 64 : 127);
			e.noteOn(60, 127);
			frames[k] = framesOf(e, 60 * kRate);
		}
		std::printf("a driven tone is over after %.2f s, with a peak %.2f s\n", frames[0] / 44100.0, frames[1] / 44100.0);
		CHECK(frames[1] < frames[0] + kRate / 4);
	}
	{ // over the click too
		Drum with, without;
		for (Drum* e : {&with, &without}) {
			plain(*e, 0, 0);
			e->setParam(Drum::kToneDecay, 0);
			e->setParam(Drum::kToneAttack, 127);
			e->setParam(Drum::kClick, 100);
			e->setParam(Drum::kEqFreq, 80); // 1.8 kHz
			e->setParam(Drum::kEqGain, e == &with ? 110 : 64);
			e->noteOn(60, 127);
		}
		CHECK(rms(render(with, 400), 0, 400) > 1.5 * rms(render(without, 400), 0, 400));
	}
}

// N WIDTH: left and right, each as loud as the mono noise, less and less alike
static void widthTests() {
	double alike = 1.01;
	Drum mono;
	hiss(mono, 127);
	mono.noteOn(60, 127);
	const auto one = sides(mono, 2 * kRate);
	CHECK(one.left == one.right);
	const double level = rms(one.left, 0, kRate);
	for (int width : {1, 32, 64, 96, 127}) {
		Drum e;
		hiss(e, 127);
		e.setParam(Drum::kNoiseWidth, width);
		e.noteOn(60, 127);
		const auto x = sides(e, 2 * kRate);
		double sum = 0;
		for (int i = 0; i < kRate; i++) {
			sum += x.left[static_cast<size_t>(i)] * x.right[static_cast<size_t>(i)];
		}
		const double l = rms(x.left, 0, kRate), r = rms(x.right, 0, kRate), now = sum / kRate / (l * r);
		std::printf("N WIDTH %d: left and right alike by %.3f, %+.2f and %+.2f dB against mono\n", width, now,
		            20 * std::log10(l / level), 20 * std::log10(r / level));
		CHECK(std::fabs(20 * std::log10(l / level)) < 0.3 && std::fabs(20 * std::log10(r / level)) < 0.3);
		CHECK(now < alike);
		alike = now;
	}
	CHECK(std::fabs(alike) < 0.03); // all the way: nothing in common
	{ // the tone stays in the middle: with no noise in the mix there is no width
		Drum e;
		plain(e, 0);
		e.setParam(Drum::kNoiseWidth, 127);
		e.noteOn(60, 127);
		const auto x = sides(e, 8000);
		CHECK(x.left == x.right && peak(x.left) > 0.5);
		e.setParam(Drum::kMix, 50);
		e.noteOn(60, 127);
		const auto y = sides(e, 8000);
		CHECK(y.left != y.right);
	}
}

// All of them at once: however time is cut, no allocation, a choke, and no trace in the next plain hit
static void shapedTests() {
	const auto shape = [](Drum& e, int preset) {
		e.loadPreset(preset);
		e.setParam(Drum::kNoiseSlope, 100);
		e.setParam(Drum::kEqFreq, 90);
		e.setParam(Drum::kEqGain, 100);
		e.setParam(Drum::kNoiseWidth, 80);
	};
	for (int preset : {1, 4, 7, 16}) {
		std::vector<std::vector<double>> runs;
		for (int block : {1, 7, 64, 1000}) {
			Drum e;
			shape(e, preset);
			e.noteOn(60, 110);
			auto x = sides(e, 3000, block);
			e.noteOn(64, 90);
			const auto y = sides(e, 20000, block);
			x.left.insert(x.left.end(), x.right.begin(), x.right.end());
			x.left.insert(x.left.end(), y.left.begin(), y.left.end());
			x.left.insert(x.left.end(), y.right.begin(), y.right.end());
			runs.push_back(x.left);
		}
		for (size_t i = 1; i < runs.size(); i++) {
			CHECK(runs[i] == runs[0]);
		}
	}
	{
		Drum e;
		shape(e, 3);
		e.setParam(Drum::kNoiseDecay, 110);
		static int32_t buf[2 * 4096];
		const long before = allocations;
		e.noteOn(60, 127);
		e.renderAdd(buf, 4096);
		e.choke();
		CHECK(e.sounding());
		e.renderAdd(buf, 4096);
		CHECK(!e.sounding());
		CHECK(allocations == before);
	}
	{ // a plain sound after a shaped one is what it is on a voice that never had one
		Drum a, b;
		shape(a, 1);
		b.loadPreset(1);
		a.noteOn(60, 127);
		b.noteOn(60, 127);
		sides(a, 500);
		sides(b, 500);
		a.loadPreset(1);
		a.noteOn(60, 127);
		b.noteOn(60, 127);
		CHECK(render(a, 20000) == render(b, 20000));
	}
	uint64_t all = 1469598103934665603ULL; // pinned as the presets are, both sides
	for (int preset = 0; preset < Drum::kPresets; preset++) {
		Drum e;
		shape(e, preset);
		e.noteOn(60, 127);
		const auto x = sides(e, kRate);
		all = (all ^ hashOf(x.left)) * 1099511628211ULL;
		all = (all ^ hashOf(x.right)) * 1099511628211ULL;
	}
	std::printf("hash of the presets' hits with slope, peak and width: 0x%016llxULL\n", static_cast<unsigned long long>(all));
	CHECK(all == 0x432446d1b8e9786fULL);
}

static uint64_t hashOf(const std::vector<double>& x) {
	uint64_t h = 1469598103934665603ULL;
	for (double v : x) {
		const auto sample = static_cast<int32_t>(v * kScale);
		uint32_t bits;
		std::memcpy(&bits, &sample, 4);
		h = (h ^ bits) * 1099511628211ULL;
	}
	return h;
}

static void seamTests() {
	{ // the samples do not depend on how the caller cuts time
		for (int preset : {0, 1, 4, 6, 7}) {
			std::vector<std::vector<double>> runs;
			for (int block : {1, 7, 64, 128, 1000}) {
				Drum e;
				e.loadPreset(preset);
				e.noteOn(60, 110);
				auto x = render(e, 5000, block);
				e.noteOn(64, 90); // a hit over the last one's tail
				const auto y = render(e, 20000, block);
				x.insert(x.end(), y.begin(), y.end());
				runs.push_back(x);
			}
			for (size_t i = 1; i < runs.size(); i++) {
				CHECK(runs[i] == runs[0]);
			}
		}
	}
	{ // no call the audio routine makes allocates
		Drum e;
		std::vector<int32_t> buf(2 * 4096, 0);
		const long before = allocations;
		e.noteOn(60, 100);
		e.renderAdd(buf.data(), 4096);
		e.setControl(0, 0x7FFFFFFF);
		e.setParam(Drum::kMix, 100);
		e.noteOn(57, 100);
		e.renderAdd(buf.data(), 4096);
		e.choke();
		e.renderAdd(buf.data(), 4096);
		e.allSoundOff();
		CHECK(allocations == before);
	}
	{ // the record: every preset saves and loads back the same sound; what is not a record changes nothing
		for (int preset = 0; preset < Drum::kPresets; preset++) {
			Drum e;
			CHECK(e.loadPreset(preset));
			uint8_t record[Drum::kRecordBytes];
			const size_t bytes = e.save(record);
			CHECK(bytes > 0);
			CHECK(std::memcmp(record, preset < Drum::kKitPresets ? "DRUM\x01" : "DRUM\x02", 5) == 0);
			Drum other;
			CHECK(other.load(std::span<const uint8_t>(record, bytes)));
			for (int id = 0; id < Drum::kParamCount; id++) {
				CHECK(other.param(id) == Drum::kPreset[preset].pots[id]);
				CHECK(Drum::kPreset[preset].pots[id] <= Drum::paramMax(id));
			}
			e.noteOn(60, 100);
			other.noteOn(60, 100);
			CHECK(render(e, 8000) == render(other, 8000));
			CHECK(std::strlen(Drum::kPreset[preset].name) > 0 && std::strlen(Drum::kPreset[preset].name) <= 12);
			CHECK(peak(render(e, 100)) >= 0.0);
		}
		Drum e;
		uint8_t record[Drum::kRecordBytes];
		const size_t bytes = e.save(record);
		const std::span<const uint8_t> saved(record, bytes);
		record[0] = 'X';
		CHECK(!e.load(saved));
		record[0] = 'D';
		record[5 + Drum::kWave] = 9;
		CHECK(!e.load(saved));
		CHECK(!e.load(std::span<const uint8_t>(record, 5)));
		CHECK(e.param(Drum::kWave) == Drum::kPreset[0].pots[Drum::kWave]);
		CHECK(e.save(std::span<uint8_t>(record, 4)) == 0);
		CHECK(!e.loadPreset(-1) && !e.loadPreset(Drum::kPresets));
	}
	{ // the live controls: names that fit, texts that fit, a control on top of the record, idle ones said
		Drum e;
		char text[16];
		for (int control = 0; control < 8; control++) {
			const auto info = e.controlInfo(control);
			CHECK(std::strlen(info.name) > 0 && std::strlen(info.name) <= 8);
			for (int32_t position : {-2147483647 - 1, -1000000000, 0, 1000000000, 2147483647}) {
				e.controlText(control, position, text);
				CHECK(std::strlen(text) > 0 && std::strlen(text) < 12);
			}
			e.setControl(control, e.patchPosition(control)); // plays exactly the record
			CHECK(e.playing(Drum::kLiveControls[control]) == e.param(Drum::kLiveControls[control]));
		}
		CHECK(std::strcmp(e.controlInfo(8).name, "") == 0);
		e.controlText(0, e.patchPosition(0), text);
		CHECK(std::strcmp(text, "49 Hz") == 0);
		e.controlText(1, e.patchPosition(1), text);
		CHECK(std::strcmp(text, "30.0 st") == 0);
		e.controlText(6, 2147483647, text);
		CHECK(std::strcmp(text, "NOISE") == 0);
		e.setControl(3, 2147483647); // T DECAY all the way up: the next hit is longer, the record is as it was
		CHECK(e.playing(Drum::kToneDecay) == 127 && e.param(Drum::kToneDecay) == Drum::kPreset[0].pots[Drum::kToneDecay]);
		e.setParam(Drum::kToneDecay, 10);
		CHECK(e.playing(Drum::kToneDecay) == 127 && e.param(Drum::kToneDecay) == 10);
		Drum hat;
		hat.loadPreset(2); // all noise: the tone's four are idle
		CHECK(hat.controlIdle(0) && hat.controlIdle(1) && hat.controlIdle(2) && hat.controlIdle(3));
		CHECK(!hat.controlIdle(4) && !hat.controlIdle(5) && !hat.controlIdle(6) && !hat.controlIdle(7));
		Drum blip;
		blip.loadPreset(15); // all tone
		CHECK(blip.controlIdle(4) && blip.controlIdle(5) && !blip.controlIdle(0) && !blip.controlIdle(2));
		blip.setParam(Drum::kDrop, 0);
		CHECK(blip.controlIdle(2) && !blip.controlIdle(1));
		CHECK(!blip.controlIdle(-1) && !blip.controlIdle(8));
	}
	{ // a control changes the next hit, not the one that sounds
		Drum a, b;
		a.noteOn(60, 100);
		b.noteOn(60, 100);
		const auto head = render(a, 1000);
		CHECK(render(b, 1000) == head);
		b.setControl(0, 2147483647);
		CHECK(render(a, 3000) == render(b, 3000));
		a.noteOn(60, 100);
		b.noteOn(60, 100);
		CHECK(render(a, 3000) != render(b, 3000));
	}
	{ // the sound is pinned: a hit of each preset, hashed. A change here is a change of the sound: say so in the
	  // pull request and raise kSoundRevision.
		// The first sixteen, which have no CLICK, are what they were before there was one; those added later have a
		// number of their own.
		const auto hits = [](int first, int end) {
			uint64_t all = 1469598103934665603ULL;
			for (int preset = first; preset < end; preset++) {
				Drum e;
				e.loadPreset(preset);
				e.noteOn(60, 127);
				auto x = render(e, kRate);
				e.noteOn(55, 80);
				const auto y = render(e, kRate / 2);
				x.insert(x.end(), y.begin(), y.end());
				all = (all ^ hashOf(x)) * 1099511628211ULL;
			}
			return all;
		};
		const uint64_t kit = hits(0, Drum::kKitPresets);
		const uint64_t later = hits(Drum::kKitPresets, Drum::kPresets);
		std::printf("hash of the kit's presets' hits: 0x%016llxULL, of the later ones': 0x%016llxULL\n",
		            static_cast<unsigned long long>(kit), static_cast<unsigned long long>(later));
		CHECK(kit == 0x0a962e78b4009ba3ULL);
		CHECK(later == 0x5d989adedb027bbfULL);
	}
}

int main() {
	restTests();
	toneTests();
	aliasTests();
	noiseTests();
	mixAndDriveTests();
	referenceTests();
	clickTests();
	recordTests();
	slopeTests();
	eqTests();
	widthTests();
	shapedTests();
	seamTests();
	std::printf(failures == 0 ? "drum: all tests pass\n" : "drum: %d FAILED\n", failures);
	return failures == 0 ? 0 : 1;
}
