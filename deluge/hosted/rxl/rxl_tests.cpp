/* SPDX-License-Identifier: GPL-3.0-only */
// The RXL voice through hosted::Engine only. No firmware and no test framework: run.sh builds it with g++.
#include "rxl_hosted.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

using hosted::Rxl;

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

// Left channel in the voice's own units (1.0 is a full hit's limit at LEVEL 96).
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
static std::vector<double> powerOf(std::vector<double> re) {
	const int n = static_cast<int>(re.size());
	std::vector<double> im(re.size(), 0.0);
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
// The power at each frequency of the `n` frames around a hit at the start of `x`, the hit in the middle of a Hann window
// so that its attack counts whole (`n` a power of two; bin k is k * 44100 / n Hz).
static std::vector<double> spectrum(const std::vector<double>& x, int n) {
	std::vector<double> windowed(static_cast<size_t>(n), 0.0);
	for (int i = n / 2; i < n; i++) {
		const auto at = static_cast<size_t>(i - n / 2);
		windowed[static_cast<size_t>(i)] = (at < x.size() ? x[at] : 0.0) * (0.5 - 0.5 * std::cos(2 * kPi * i / n));
	}
	return powerOf(std::move(windowed));
}
// And of the `n` frames from `from` on, once a sound is under way
static std::vector<double> steady(const std::vector<double>& x, int from, int n) {
	std::vector<double> windowed(static_cast<size_t>(n));
	for (int i = 0; i < n; i++) {
		windowed[static_cast<size_t>(i)] = x[static_cast<size_t>(from + i)] * (0.5 - 0.5 * std::cos(2 * kPi * i / n));
	}
	return powerOf(std::move(windowed));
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


// One type, plain: a sine at A4 (440 Hz) with nothing on it but a long straight decay
static void plain(Rxl& e, int type = Rxl::kTone) {
	for (int id = 0; id < Rxl::kParamCount; id++) {
		e.setParam(id, 0);
	}
	e.setParam(Rxl::kPitch, 69);
	e.setParam(Rxl::kDecay, 110);
	e.setParam(Rxl::kType, type);
	e.setParam(Rxl::kFilterType, Rxl::kFilterOff);
	for (int id : {Rxl::kSlope, Rxl::kSweepSlope, Rxl::kClickPitch, Rxl::kFine}) {
		e.setParam(id, 64);
	}
	e.setParam(Rxl::kLevel, 96);
}
static std::vector<double> hit(Rxl& e, int frames, int note = 60, int velocity = 127) {
	e.noteOn(note, velocity);
	return render(e, frames);
}

static void restTests() {
	Rxl e;
	CHECK(!e.sounding()); // nothing before a hit, and nothing added
	CHECK(peak(render(e, 4096)) == 0.0);
	e.noteOn(60, 0); // not a note
	e.noteOn(128, 100);
	CHECK(!e.sounding());
	for (int type = 0; type < Rxl::kTypes; type++) { // each type sounds, rings out by itself and is cut on request
		plain(e, type);
		e.setParam(Rxl::kDecay, 60);
		e.setParam(Rxl::kColor, 100);
		e.setParam(Rxl::kAmount, 64);
		e.noteOn(60, 127);
		CHECK(e.sounding());
		e.noteOff(60);
		e.allNotesOff();
		CHECK(peak(render(e, kRate)) > 0.3);
		CHECK(!e.sounding());
		CHECK(peak(render(e, 4096)) == 0.0);
		e.noteOn(60, 127);
		CHECK(peak(render(e, 500)) > 0.3);
		e.allSoundOff();
		CHECK(!e.sounding() && peak(render(e, 2000)) == 0.0);
	}
	{ // a choke: gone in 15 ms (the ramp's 12 and what is left of a block), and it is a ramp
		Rxl hat;
		hat.loadPreset(3); // OPEN HAT
		const auto open = hit(hat, 2000);
		hat.choke();
		const auto after = render(hat, kRate);
		CHECK(rms(after, 0, 100) > 0.2 * rms(open, 1900, 2000));
		CHECK(peak(after, 662) == 0.0);
		CHECK(!hat.sounding());
		hat.choke(); // nothing to choke
		CHECK(!hat.sounding());
	}
}

static void toneTests() {
	for (int wave = 0; wave <= 3; wave++) { // A4 is 440 Hz with every wave, and a key is a semitone
		Rxl e;
		plain(e);
		e.setParam(Rxl::kWave, wave);
		CHECK(std::fabs(pitchHz(hit(e, kRate), 100, 30000) - 440.0) < 0.5);
		CHECK(std::fabs(pitchHz(hit(e, kRate, 72), 100, 30000) - 880.0) < 1.0);
		CHECK(std::fabs(pitchHz(hit(e, kRate, 48), 100, 30000) - 220.0) < 0.3);
		e.setParam(Rxl::kFine, 127);
		CHECK(std::fabs(pitchHz(hit(e, kRate), 100, 30000) - 440.0 * std::pow(2.0, 63.0 / 64 * 0.5 / 12)) < 0.5);
	}
	{ // a sine is one: no harmonic within 80 dB
		Rxl e;
		plain(e);
		const auto p = steady(hit(e, 40000), 4000, 16384);
		const double stray = band(p, 16384, 500, 22050), all = band(p, 16384, 400, 480);
		std::printf("sine at 440 Hz: all else above it is %.1f dB under it\n", -db(stray / all));
		CHECK(db(stray / all) < -60.0);
	}
	{ // the sweep: a hit starts SWEEP up and is on the pitch after SWP TIME
		Rxl e;
		plain(e);
		e.setParam(Rxl::kPitch, 45);      // 110 Hz
		e.setParam(Rxl::kSweep, 63);      // 1 + 32 * 0.246: 8.87 times
		e.setParam(Rxl::kSweepTime, 83);  // 187 ms
		const auto x = hit(e, kRate);
		const double start = pitchHz(x, 0, 400), middle = pitchHz(x, 4000, 4260);
		std::printf("sweep from 976 Hz to 110 Hz: %.0f Hz over the first 9 ms, %.0f Hz halfway, %.1f Hz after it\n", start,
		            middle, pitchHz(x, 9000, 40000));
		CHECK(start > 930 && start < 980);
		CHECK(std::fabs(middle - (110 + 866 * 0.5)) < 30); // straight, with SWP SLOPE in the middle
		CHECK(std::fabs(pitchHz(x, 9000, 40000) - 110.0) < 0.3);
		e.setParam(Rxl::kSweepSlope, 10); // bent: it falls fast at first
		CHECK(pitchHz(hit(e, kRate), 4000, 5000) < 250);
	}
	{ // the decay ends when it says, straight at SLOPE 64; a lower slope falls faster at first, a higher one holds
		Rxl e;
		plain(e);
		e.setParam(Rxl::kDecay, 70); // 10 ms * 2^(70 * 9 / 127): 311 ms
		const auto x = hit(e, kRate);
		CHECK(std::fabs(length(x) - 0.311 * kRate) < 0.01 * kRate);
		CHECK(std::fabs(peak(x, 6800, 6950) - 0.5) < 0.02);
		e.setParam(Rxl::kSlope, 20);
		CHECK(peak(hit(e, kRate), 6800, 6950) < 0.25);
		e.setParam(Rxl::kSlope, 108);
		CHECK(peak(hit(e, kRate), 6800, 6950) > 0.75);
		e.setParam(Rxl::kSlope, 64);
		e.setParam(Rxl::kAttack, 90); // 1 ms * 2^(90 * 8 / 127): 51 ms
		const auto y = hit(e, kRate);
		CHECK(peak(y, 0, 220) < 0.15);
		CHECK(peak(y, 2200, 2500) > 0.95);
	}
	{ // repeats: three short decays, then the real one
		Rxl e;
		plain(e);
		e.setParam(Rxl::kRepeat, 3);
		e.setParam(Rxl::kRepeatTime, 53); // 3 ms * 2^(53 * 6 / 127): 17 ms
		e.setParam(Rxl::kDecay, 70);
		const auto x = hit(e, kRate);
		int hits = 0;
		for (int i = 200; i < 6000; i += 100) { // a rise to full after a fall to nothing
			if (peak(x, i, i + 100) > 0.8 && peak(x, i - 200, i - 100) < 0.45) {
				hits++;
				i += 300;
			}
		}
		CHECK(hits == 3);
		CHECK(length(x) > 14000);
	}
}

// The share of a sound's power that lies on the harmonics of `f0`
static double onHarmonics(const std::vector<double>& x, double f0) {
	const auto p = steady(x, 200, 16384);
	double on = 0;
	for (double hz = f0; hz < 20000; hz += f0) {
		on += band(p, 16384, hz - 12, hz + 12);
	}
	return on / band(p, 16384, 20, 22050);
}

static void metalTests() {
	{ // FM: none is the sine alone; with it there are partials that are no harmonic; it fades with the sweep's time
		Rxl e;
		plain(e);
		e.setParam(Rxl::kColor, 77); // F5 and a bit: no ratio of small numbers
		e.setParam(Rxl::kSweepTime, 127);
		const double clean = onHarmonics(hit(e, kRate), 440);
		e.setParam(Rxl::kAmount, 100);
		const auto x = hit(e, 2 * kRate);
		const double bentShare = onHarmonics(x, 440);
		std::printf("on the harmonics of 440 Hz: %.4f without FM, %.4f with it\n", clean, bentShare);
		CHECK(clean > 0.99 && bentShare < 0.8);
		CHECK(band(steady(x, 50000, 8192), 8192, 600, 20000) < 0.05 * band(steady(x, 0, 8192), 8192, 600, 20000));
		e.setParam(Rxl::kMixed, 1); // the two side by side: both are there and nothing else
		const auto p = steady(hit(e, kRate), 500, 16384);
		CHECK(band(p, 16384, 420, 460) + band(p, 16384, 680, 718) > 0.99 * band(p, 16384, 20, 22050));
	}
	for (int type : {Rxl::kCymbal, Rxl::kHat}) { // metal: neither of the oscillators' harmonics holds most of it
		Rxl e;
		plain(e, type);
		e.setParam(Rxl::kPitch, 95);
		e.setParam(Rxl::kSweep, 80);
		e.setParam(Rxl::kSweepTime, 107);
		for (int id : {Rxl::kWave, Rxl::kWave2, Rxl::kWave3}) {
			e.setParam(id, Rxl::kSquare);
		}
		const auto bare = hit(e, kRate);
		CHECK(onHarmonics(bare, 1975.53) > 0.95);
		e.setParam(Rxl::kColor, 60);
		e.setParam(Rxl::kAmount, 60);
		const double left = onHarmonics(hit(e, kRate), 1975.53);
		std::printf("metal: %.3f of it on the main oscillator's harmonics\n", left);
		CHECK(left < 0.75);
	}
}

static void snareAndFilterTests() {
	Rxl e;
	plain(e, Rxl::kSnare);
	e.setParam(Rxl::kColor, 127);
	const double toneOnly = onHarmonics(hit(e, kRate), 440);
	CHECK(toneOnly > 0.99); // MIX at the tone
	e.setParam(Rxl::kAmount, 127);
	CHECK(onHarmonics(hit(e, kRate), 440) < 0.15); // and at the noise
	double low[3], high[3];
	const int types[3] = {Rxl::kLow, Rxl::kHigh, Rxl::kBand};
	for (int i = 0; i < 3; i++) {
		e.setParam(Rxl::kFilterType, types[i]);
		e.setParam(Rxl::kFilterDrive, 40);
		e.setParam(Rxl::kResonance, 60);
		e.setParam(Rxl::kCutoff, 78); // 1.6 kHz
		const auto p = spectrum(hit(e, kRate), 32768);
		const double all = band(p, 32768, 20, 22050);
		low[i] = db(band(p, 32768, 20, 500) / all);
		high[i] = db(band(p, 32768, 6000, 22050) / all);
	}
	std::printf("noise at 1.6 kHz, share under 500 Hz and over 6 kHz: low %.0f %.0f dB, high %.0f %.0f dB, band %.0f %.0f dB\n",
	            low[0], high[0], low[1], high[1], low[2], high[2]);
	CHECK(low[0] > low[2] + 3 && high[0] < -15);
	CHECK(low[1] < -20 && high[1] > -6);
	CHECK(low[2] < -8 && high[2] < -8);
}

static void levelTests() {
	{ // velocity is the level, as it is: half is 6 dB down
		Rxl e;
		plain(e);
		const double loud = peak(hit(e, 4000)), soft = peak(hit(e, 4000, 60, 64));
		CHECK(std::fabs(20 * std::log10(soft / loud) - 20 * std::log10(64.0 / 127)) < 0.05);
	}
	{ // drive makes it fuller, and never louder than its limit
		Rxl e;
		plain(e);
		const auto clean = hit(e, 8000);
		e.setParam(Rxl::kDrive, 110);
		const auto driven = hit(e, 8000);
		CHECK(peak(driven) <= 1.001);
		CHECK(rms(driven, 0, 8000) > 1.3 * rms(clean, 0, 8000));
	}
	{ // a click adds an attack that wasn't there, each of the five its own
		std::vector<std::vector<double>> heard;
		for (int click = 0; click < Rxl::kClicks; click++) {
			Rxl e;
			plain(e);
			e.setParam(Rxl::kPitch, 33); // 55 Hz
			e.setParam(Rxl::kClickType, click);
			const double none = band(spectrum(hit(e, 8000), 4096), 4096, 1000, 22050);
			e.setParam(Rxl::kClick, 100);
			const auto x = hit(e, 8000);
			CHECK(band(spectrum(x, 4096), 4096, 1000, 22050) > 3 * none);
			for (const auto& other : heard) {
				CHECK(other != x);
			}
			heard.push_back(x);
		}
	}
	{ // every preset, a few keys, every type and both ends of every param: within the level's top, and it ends
		double worst = 0;
		for (int preset = 0; preset < Rxl::kPresets; preset++) {
			for (int note : {0, 60, 127}) {
				for (int id = -1; id < Rxl::kParamCount; id++) {
					for (int end = 0; end < (id < 0 ? 1 : 2); end++) {
						Rxl e;
						e.loadPreset(preset);
						if (id >= 0) {
							e.setParam(id, end * 127);
						}
						e.setParam(Rxl::kLevel, 96);
						if (id != Rxl::kDecay) {
							e.setParam(Rxl::kDecay, 40);
						}
						e.noteOn(note, 127);
						worst = std::max(worst, peak(render(e, 6 * kRate, 4096)));
						CHECK(!e.sounding());
					}
				}
			}
		}
		uint32_t seed = 1;
		const auto random = [&seed](int below) {
			seed = seed * 1664525u + 1013904223u;
			return static_cast<int>((seed >> 8) % static_cast<uint32_t>(below));
		};
		for (int sound = 0; sound < 4000; sound++) { // and any sound at all
			Rxl e;
			for (int id = 0; id < Rxl::kParamCount; id++) {
				e.setParam(id, random(Rxl::paramMax(id) + 1));
			}
			e.setParam(Rxl::kLevel, 96);
			e.setParam(Rxl::kDecay, 30 + random(40));
			for (int hits = 0; hits < 3; hits++) {
				e.noteOn(random(128), 1 + random(127));
				worst = std::max(worst, peak(render(e, 1 + random(8000), 4096)));
			}
		}
		std::printf("every preset, end and key and 4000 random sounds: peak %.3f\n", worst);
		CHECK(worst <= 1.001 && worst > 0.5);
	}
}

// The listening clip Eric approved (2026-12-25, "Drums sound good"): its ten sounds, measured as this file measures from
// the program that made it (PIN.md), which used the firmware's own wave tables. The first ten presets are those
// sounds set by pots; each must be that sound within what the pots' steps cost.
struct Heard {
	const char* name;
	int velocity;
	double peak;     // 1.0 as here
	double loudness; // the first 100 ms, dB
	int length;      // frames to 1 % of the peak
	double bands[8]; // dB, from 20, 60, 120, 400, 1000, 2500, 6000 and 12000 Hz
};
static const Heard kClip[20] = {
    {"kick", 127, 0.7400, -5.27, 18461, {75.2, 74.3, 70.6, 52.7, 42.6, 43.0, 38.9, 33.4}},
    {"kick", 99, 0.6407, -6.68, 18447, {73.6, 72.9, 69.2, 50.5, 40.7, 41.6, 37.6, 32.0}},
    {"snare", 127, 0.6200, -12.76, 11659, {41.7, 47.2, 62.5, 55.9, 61.4, 63.6, 62.9, 57.6}},
    {"snare", 99, 0.6178, -14.43, 11545, {39.8, 45.6, 60.9, 54.2, 59.7, 61.9, 61.1, 55.9}},
    {"closed hat", 127, 0.4600, -22.00, 3682, {10.2, 5.6, 6.2, 13.3, 32.2, 43.7, 56.3, 56.6}},
    {"closed hat", 99, 0.3573, -24.18, 3682, {8.1, 3.6, 4.1, 11.1, 30.0, 41.5, 54.2, 54.4}},
    {"open hat", 127, 0.3300, -18.29, 21570, {14.9, 7.0, 13.5, 16.3, 36.9, 48.6, 61.3, 62.0}},
    {"open hat", 99, 0.2564, -20.47, 21570, {12.9, 5.0, 11.4, 14.2, 34.7, 46.5, 59.1, 59.8}},
    {"fm tom", 127, 0.5539, -8.86, 18287, {61.4, 67.2, 71.1, 65.4, 52.0, 37.7, 17.9, -1.1}},
    {"fm tom", 99, 0.4540, -10.69, 18133, {59.5, 65.3, 69.2, 63.5, 50.0, 35.4, 15.6, -4.1}},
    {"cowbell", 127, 0.4767, -15.71, 14490, {22.2, 20.0, 38.6, 65.3, 57.0, 55.4, 41.1, 27.5}},
    {"cowbell", 99, 0.4162, -17.35, 14333, {19.1, 17.0, 35.8, 63.6, 55.3, 53.8, 39.2, 25.5}},
    {"wood", 127, 0.7200, -15.74, 3171, {36.7, 38.5, 47.0, 64.6, 59.0, 51.1, 38.1, 30.4}},
    {"wood", 99, 0.5593, -17.92, 3171, {34.5, 36.3, 44.8, 62.4, 56.8, 48.9, 35.9, 28.2}},
    {"rim", 127, 0.6600, -16.85, 1995, {27.8, 29.3, 40.8, 55.2, 64.0, 50.6, 43.0, 40.0}},
    {"rim", 99, 0.5715, -18.47, 1994, {25.9, 27.2, 39.5, 53.7, 62.3, 49.0, 41.4, 38.4}},
    {"ride", 127, 0.2396, -18.92, 62291, {12.9, 23.4, 27.8, 33.1, 42.8, 61.4, 60.6, 56.9}},
    {"ride", 99, 0.1861, -21.10, 62291, {10.7, 21.2, 25.6, 30.9, 40.6, 59.2, 58.4, 54.7}},
    {"zap", 127, 0.3331, -14.61, 11380, {28.6, 48.2, 59.1, 63.0, 64.0, 57.7, 48.7, 38.6}},
    {"zap", 99, 0.2779, -16.38, 11373, {26.7, 46.1, 57.2, 61.1, 62.3, 56.1, 46.9, 36.3}},
};
static void clipTests() {
	static const double edges[9] = {20, 60, 120, 400, 1000, 2500, 6000, 12000, 22050};
	for (int i = 0; i < 20; i++) {
		const Heard& want = kClip[i];
		Rxl e;
		e.loadPreset(i / 2);
		const auto got = hit(e, 2 * kRate, 60, want.velocity);
		const double level = 20 * std::log10(peak(got) / want.peak);
		const double loudness = 20 * std::log10(rms(got, 0, 4410)) - want.loudness;
		const double longer = 100.0 * (length(got) - want.length) / want.length;
		const auto p = spectrum(got, 65536);
		double top = -300, worst = 0;
		for (double b : want.bands) {
			top = std::max(top, b);
		}
		for (int k = 0; k < 8; k++) {
			if (want.bands[k] > top - 25) {
				worst = std::max(worst, std::fabs(db(band(p, 65536, edges[k], edges[k + 1])) - want.bands[k]));
			}
		}
		std::printf("%-10s at %3d against the clip's: peak %+.2f dB, first 100 ms %+.2f dB, length %+.1f %%, bands within "
		            "%.2f dB\n",
		            Rxl::kPreset[i / 2].name, want.velocity, level, loudness, longer, worst);
		CHECK(std::fabs(level) < (i / 2 == 1 ? 1.5 : 0.5)); // the snare's is one sample of noise
		CHECK(std::fabs(loudness) < 0.5);
		CHECK(std::fabs(longer) < 6.0); // a decay pot's step is 5 %
		CHECK(worst < 1.0);
	}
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
		for (int preset = 0; preset < Rxl::kPresets; preset++) {
			std::vector<std::vector<double>> runs;
			for (int block : {1, 7, 64, 128, 1000}) {
				Rxl e;
				e.loadPreset(preset);
				auto x = (e.noteOn(60, 110), render(e, 5000, block));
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
	{ // an instance stands alone: a second one playing in between changes nothing
		Rxl alone, a, b;
		alone.loadPreset(8);
		a.loadPreset(8);
		b.loadPreset(1);
		const auto want = hit(alone, 6400);
		a.noteOn(60, 127);
		std::vector<double> got;
		for (int i = 0; i < 100; i++) {
			if (i % 9 == 0) {
				b.noteOn(50 + i / 9, 100);
			}
			const auto part = render(a, 64);
			render(b, 100);
			got.insert(got.end(), part.begin(), part.end());
		}
		CHECK(got == want);
	}
	{ // no call the audio routine makes allocates, and a flood of hits is only more hits
		Rxl e;
		std::vector<int32_t> buf(2 * 4096, 0);
		const long before = allocations;
		for (int i = 0; i < 2000; i++) {
			e.loadPreset(i % Rxl::kPresets);
			e.setControl(i % 8, i * 1000003);
			e.noteOn(i % 128, 1 + i % 127);
			std::fill(buf.begin(), buf.end(), 0);
			e.renderAdd(buf.data(), static_cast<size_t>(i % 90));
			if (i % 7 == 0) {
				e.choke();
			}
		}
		e.setSetting(0, 1, 3);
		e.allSoundOff();
		CHECK(allocations == before);
	}
	{ // the record: every preset saves and loads back the same sound; what is not a record changes nothing
		uint8_t record[Rxl::kRecordBytes];
		for (int preset = 0; preset < Rxl::kPresets; preset++) {
			Rxl e, other;
			CHECK(e.loadPreset(preset));
			CHECK(e.save(record) == Rxl::kRecordBytes);
			CHECK(std::memcmp(record, "RXL\x01", 4) == 0);
			CHECK(other.load(record));
			for (int id = 0; id < Rxl::kParamCount; id++) {
				CHECK(other.param(id) == Rxl::kPreset[preset].pots[id]);
				CHECK(Rxl::kPreset[preset].pots[id] <= Rxl::paramMax(id));
			}
			CHECK(hit(e, 8000) == hit(other, 8000));
			CHECK(std::strlen(Rxl::kPreset[preset].name) > 0 && std::strlen(Rxl::kPreset[preset].name) <= 12);
		}
		Rxl e;
		e.save(record);
		record[0] = 'X';
		CHECK(!e.load(record));
		record[0] = 'R';
		record[4 + Rxl::kWave] = 9;
		CHECK(!e.load(record));
		CHECK(!e.load(std::span<const uint8_t>(record, 5)));
		CHECK(e.param(Rxl::kWave) == Rxl::kPreset[0].pots[Rxl::kWave]);
		CHECK(e.save(std::span<uint8_t>(record, 4)) == 0);
		CHECK(!e.loadPreset(-1) && !e.loadPreset(Rxl::kPresets));
	}
	{ // a control changes the next hit, not the one that sounds, and lies on top of the record
		Rxl a, b;
		a.noteOn(60, 100);
		b.noteOn(60, 100);
		b.setControl(0, 2147483647);
		CHECK(render(a, 3000) == render(b, 3000));
		CHECK(hit(a, 3000) != hit(b, 3000));
		CHECK(b.playing(Rxl::kPitch) == 127 && b.param(Rxl::kPitch) == Rxl::kPreset[0].pots[Rxl::kPitch]);
		b.setParam(Rxl::kPitch, 10);
		CHECK(b.playing(Rxl::kPitch) == 127 && b.param(Rxl::kPitch) == 10);
		for (int control = 0; control < 8; control++) {
			a.setControl(control, a.patchPosition(control)); // plays exactly the record
			CHECK(a.playing(control) == a.param(control));
		}
	}
	{ // a control or a setting that is said to be idle changes nothing at the next hit, whatever it is set to; and one
	  // that is not does, at one of its values at least
		int idle = 0;
		for (int preset = 0; preset < Rxl::kPresets; preset++) {
			for (int id = 0; id < Rxl::kParamCount; id++) {
				Rxl e;
				e.loadPreset(preset);
				const char* why = nullptr;
				if (id < 8) {
					why = e.controlIdle(id) ? e.controlIdleWhy(id) : nullptr;
				}
				else {
					for (int page = 0; page < 3; page++) {
						for (int slot = 0; slot < 8; slot++) {
							if (e.settingInfo(page, slot).name[0] != 0) {
								Rxl probe;
								probe.loadPreset(preset);
								const int other = probe.param(id) == 0 ? 1 : 0;
								probe.setSetting(page, slot, other);
								if (probe.param(id) == other) {
									why = e.settingIdle(page, slot);
								}
							}
						}
					}
				}
				const auto want = hit(e, 12000);
				bool changes = false;
				for (int value : {0, 1, 2, 3, 6, 64, 100, 127}) {
					Rxl turned;
					turned.loadPreset(preset);
					turned.setParam(id, value);
					changes = changes || hit(turned, 12000) != want;
				}
				idle += why != nullptr;
				if (changes == (why != nullptr)) {
					std::printf("%s: param %d is said to be %s\n", Rxl::kPreset[preset].name, id, why != nullptr ? why : "in use");
				}
				CHECK(changes == (why == nullptr));
				CHECK(why == nullptr || std::strlen(why) <= 9);
			}
		}
		CHECK(idle > 20);
	}
	{ // the sound is pinned: a hit of each preset, hashed. A change here is a change of the sound: say so in the
	  // pull request and raise kSoundRevision.
		uint64_t all = 1469598103934665603ULL;
		for (int preset = 0; preset < Rxl::kPresets; preset++) {
			Rxl e;
			e.loadPreset(preset);
			auto x = hit(e, kRate);
			const auto y = hit(e, kRate / 2, 55, 80);
			x.insert(x.end(), y.begin(), y.end());
			all = (all ^ hashOf(x)) * 1099511628211ULL;
		}
		std::printf("hash of every preset's hits: 0x%016llxULL\n", static_cast<unsigned long long>(all));
		CHECK(all == 0xf520883b27656ab8ULL);
	}
}

int main() {
	restTests();
	toneTests();
	metalTests();
	snareAndFilterTests();
	levelTests();
	clipTests();
	seamTests();
	std::printf(failures == 0 ? "rxl: all tests pass\n" : "rxl: %d FAILED\n", failures);
	return failures == 0 ? 0 : 1;
}
