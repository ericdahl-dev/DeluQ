/* SPDX-License-Identifier: GPL-3.0-or-later */
// M24 through hosted::Engine, and its bare voice against the source's. No firmware and no test framework: run.sh builds
// it with g++.
#include "m24_hosted.h"

#include "../control_curves.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#if defined(__i386__) || defined(__x86_64__)
#include <xmmintrin.h>
#endif

using hosted::M24;
using hosted::m24::kModels;
using hosted::m24::Voice;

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

static std::vector<int32_t> raw(hosted::Engine& e, int frames, int block = 64) {
	std::vector<int32_t> buf(static_cast<size_t>(frames) * 2, 0);
	for (int at = 0; at < frames; at += block) {
		e.renderAdd(buf.data() + 2 * at, static_cast<size_t>(std::min(block, frames - at)));
	}
	return buf;
}
// One side in the voice's own units
static std::vector<double> render(hosted::Engine& e, int frames, int side = 0) {
	const auto buf = raw(e, frames);
	std::vector<double> out(static_cast<size_t>(frames));
	for (size_t i = 0; i < out.size(); i++) {
		out[i] = buf[2 * i + static_cast<size_t>(side)] / kScale;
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
static double peak(const std::vector<double>& x) {
	double p = 0;
	for (double v : x) {
		p = std::max(p, std::fabs(v));
	}
	return p;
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
static std::string controlText(const M24& e, int control, int32_t position) {
	char text[16];
	e.controlText(control, position, text);
	return text;
}
static std::string settingText(const M24& e, int slot, int value) {
	char text[16];
	e.settingText(0, slot, value, text);
	return text;
}
// A sound that is that model's home, whatever preset it began with
static void home(M24& e, int number) {
	e.loadPreset(0);
	e.setControl(M24::kModel, M24::positionOfNumber(number));
}
// The whole range a control has, as a param's value, from 0 to 1000
static int32_t at(int value) {
	return static_cast<int32_t>(static_cast<int64_t>(value) * 4294967295LL / 1000 - 2147483648LL);
}

// The bare voice is the source's own: each model at two settings, a note held for 0.5 s, against what the study's
// adapted copy of the original program gave for the same (PIN.md). dB of three stretches, the two outputs in turn. The two
// were also compared sample by sample when this was written: the same to the original's 16 bits.
struct Heard {
	int setting, number;
	double db[6];
};
static const Heard kSource[42] = {
    {0, 1, {-11.74, -27.90, -15.27, -35.11, -22.86, -47.29}},
    {0, 2, {-8.01, -7.69, -13.32, -13.35, -25.32, -26.19}},
    {0, 6, {-12.71, -7.75, -16.62, -11.80, -25.21, -20.28}},
    {0, 7, {-19.51, -19.58, -23.81, -24.14, -33.55, -34.12}},
    {0, 8, {-6.30, -10.46, -6.32, -10.27, -6.32, -10.26}},
    {0, 9, {-10.89, -12.44, -15.01, -15.63, -22.67, -24.43}},
    {0, 10, {-10.68, -12.94, -14.77, -17.54, -23.34, -27.13}},
    {0, 11, {-8.85, -10.02, -13.14, -13.77, -23.00, -22.17}},
    {0, 12, {-15.78, -17.60, -19.77, -23.93, -29.19, -35.70}},
    {0, 13, {-14.42, -10.54, -20.13, -14.84, -34.38, -25.07}},
    {0, 14, {-15.94, -16.26, -19.88, -20.22, -29.47, -29.84}},
    {0, 15, {-16.86, -12.79, -21.11, -17.06, -30.87, -26.43}},
    {0, 16, {-23.76, -21.89, -28.34, -25.63, -37.86, -34.26}},
    {0, 17, {-15.28, -20.65, -15.99, -22.30, -15.82, -21.80}},
    {0, 18, {-9.32, -10.15, -13.40, -13.18, -22.02, -22.61}},
    {0, 19, {-90.00, -90.00, -90.00, -90.00, -22.02, -39.33}},
    {0, 20, {-24.51, -25.98, -31.46, -90.00, -42.94, -90.00}},
    {0, 21, {-13.65, -27.38, -26.94, -90.00, -48.72, -90.00}},
    {0, 22, {-8.65, -10.59, -23.32, -27.92, -71.70, -89.80}},
    {0, 23, {-17.58, -16.48, -36.50, -29.28, -89.40, -68.58}},
    {0, 24, {-20.92, -14.97, -40.21, -39.47, -89.98, -90.00}},
    {1, 1, {-12.36, -28.18, -20.04, -34.01, -34.17, -49.53}},
    {1, 2, {-8.87, -9.03, -16.63, -17.51, -31.86, -33.21}},
    {1, 6, {-9.11, -9.56, -16.77, -18.47, -32.16, -33.82}},
    {1, 7, {-20.53, -20.91, -31.08, -31.73, -48.04, -48.96}},
    {1, 8, {-6.22, -10.20, -6.22, -10.26, -6.22, -10.26}},
    {1, 9, {-12.98, -8.61, -18.98, -16.55, -33.37, -31.01}},
    {1, 10, {-12.48, -14.89, -22.40, -24.85, -38.92, -41.14}},
    {1, 11, {-9.99, -10.48, -17.13, -16.06, -31.84, -30.10}},
    {1, 12, {-16.04, -12.20, -22.72, -19.54, -37.19, -34.12}},
    {1, 13, {-11.47, -8.82, -25.53, -17.77, -42.93, -34.92}},
    {1, 14, {-14.29, -14.57, -22.15, -22.42, -37.81, -38.11}},
    {1, 15, {-16.80, -10.26, -21.46, -17.89, -35.17, -31.07}},
    {1, 16, {-20.96, -21.59, -22.41, -25.56, -38.80, -41.08}},
    {1, 17, {-17.16, -25.15, -10.22, -15.36, -11.98, -16.77}},
    {1, 18, {-9.00, -8.84, -22.36, -22.08, -40.01, -36.05}},
    {1, 19, {-90.00, -90.00, -90.00, -90.00, -21.06, -42.75}},
    {1, 20, {-18.94, -26.29, -22.89, -90.00, -26.46, -90.00}},
    {1, 21, {-10.60, -32.50, -17.53, -90.00, -26.74, -90.00}},
    {1, 22, {-11.06, -8.25, -16.98, -17.19, -32.42, -46.16}},
    {1, 23, {-13.43, -14.07, -25.08, -21.66, -46.06, -43.76}},
    {1, 24, {-15.51, -13.30, -20.87, -24.52, -39.29, -77.42}},
};
static void sourceTests() {
	static Voice v;
	double worst = 0;
	for (const Heard& want : kSource) {
		const int n = want.number, s = want.setting;
		uint32_t dice = 33;
		const hosted::m24::FlushDenormals flushed;
		const hosted::m24::Dice rolling(dice);
		v.become(n);
		uint8_t arpeggio[Voice::kArpeggioBytes] = {};
		const bool cloud = n == 17 || n == 19;
		hosted::m24::Playing p;
		p.note = s == 1 ? 57.0f : 45.0f;
		p.knobs[0] = n == 16 ? (s == 1 ? 0.3f : 0.1f) : (s == 1 ? 0.3f : 0.6f);
		p.knobs[1] = s == 1 ? 0.4f : 0.55f;
		p.knobs[2] = s == 1 ? 0.6f : 0.3f;
		p.decay = s == 1 ? 0.4f : 0.6f;
		p.env = s == 1 && !cloud && n != 8 ? 0.5f : 0.0f;
		if (cloud || n == 8) { // these ran on by themselves there: an open gate
			p.sustain = 1.0f;
			p.darken = 0.0f;
		}
		double sums[6] = {}, means[6] = {};
		const int edges[4] = {44, 200, 1000, 3000};
		for (int b = 0; b < 3000; b++) {
			if (b == (cloud ? 0 : 44)) {
				v.trigger();
			}
			p.held = cloud || (b >= 44 && (b < 1844 || n == 8));
			float x[2][Voice::kBlock];
			v.render(p, x[0], x[1], arpeggio);
			for (int k = 0; k < 3; k++) {
				if (b >= edges[k] && b < edges[k + 1]) {
					for (int o = 0; o < 2; o++) {
						for (float y : x[o]) {
							const double clipped = std::clamp(static_cast<double>(y), -1.0, 1.0);
							sums[2 * k + o] += clipped * clipped;
							means[2 * k + o] += clipped;
						}
					}
				}
			}
		}
		for (int k = 0; k < 6; k++) {
			const double count = 12.0 * (edges[k / 2 + 1] - edges[k / 2]);
			const double mean = means[k] / count;
			const double off = std::fabs(10 * std::log10(sums[k] / count - mean * mean + 1e-9) - want.db[k]);
			// Under -55 dB the original's 16 bits are heard in its figure; and a chip starts through our gate here
			const double may = want.db[k] < -55 ? 0.5 : (n == 8 && k < 2 ? 0.3 : 0.05);
			worst = std::max(worst, off);
			if (off > may) {
				std::printf("model %d setting %d stretch %d: %.2f dB off\n", n, s, k, off);
			}
			CHECK(off <= may);
		}
	}
	std::printf("the bare voice against the source: within %.3f dB\n", worst);
}

static void modelTests() {
	for (const auto& model : kModels) { // each one that plays sounds at its home, over the keys, and ends
		if (!model.plays) {
			continue;
		}
		for (int key : {24, 60, 96}) {
			M24 e;
			home(e, model.number);
			CHECK(!e.sounding());
			CHECK(peak(render(e, 1000)) == 0.0);
			e.noteOn(key, 100);
			CHECK(e.sounding());
			const auto x = render(e, kRate);
			e.noteOff(key);
			if (peak(x) < 0.02 || peak(x) > 4.0) {
				std::printf("%s at %d: peak %.3f\n", model.name, key, peak(x));
			}
			CHECK(peak(x) > 0.02 && peak(x) < 4.0);
			render(e, 40 * kRate);
			CHECK(!e.sounding());
			CHECK(peak(render(e, 1000)) == 0.0);
		}
	}
	M24 e;
	home(e, 13); // PARTIALS, near a sine: A4 is 440 Hz, a key a semitone; FINE and the bend
	e.setControl(M24::kKnob2, at(0));
	e.setControl(M24::kKnob3, at(0));
	e.setControl(M24::kKnob4, at(1000));
	const auto pitch = [&e](int key) {
		e.noteOn(key, 100);
		const double hz = pitchHz(render(e, 20000), 2000, 18000);
		e.allSoundOff();
		return hz;
	};
	CHECK(std::fabs(pitch(69) - 440.0) < 0.3);
	CHECK(std::fabs(pitch(70) - 466.16) < 0.3);
	CHECK(std::fabs(pitch(57) - 220.0) < 0.2);
	e.setSetting(0, 6, 127);
	CHECK(std::fabs(pitch(69) - 440.0 * std::pow(2.0, 63.0 / 128 / 12)) < 0.3);
	e.setSetting(0, 6, 64);
	e.pitchBend(8191);
	CHECK(std::fabs(pitch(69) - 493.88) < 0.4);
	e.pitchBend(0);
	{ // nothing stands off the middle: PHASE, whose wave does
		M24 off;
		home(off, 2);
		off.setControl(M24::kSustain, at(1000));
		off.noteOn(57, 100);
		const auto x = render(off, 2 * kRate);
		double mean = 0;
		for (int i = kRate; i < 2 * kRate; i++) {
			mean += x[static_cast<size_t>(i)] / kRate;
		}
		CHECK(std::fabs(mean) < 0.002 * peak(x));
	}
	{ // the drums: C3 is the drum as it is, PITCH moves it by semitones
		M24 kick, moved;
		home(kick, 22);
		home(moved, 22);
		moved.setControl(M24::kEnv, at(750)); // +12
		kick.noteOn(60, 100);
		moved.noteOn(48, 100);
		CHECK(raw(kick, 8000) == raw(moved, 8000));
	}
}

static void envelopeTests() {
	M24 e;
	home(e, 13);
	e.setControl(M24::kSustain, at(1000)); // an organ: as loud after 3 s, gone after the key
	e.noteOn(60, 100);
	auto x = render(e, 3 * kRate);
	CHECK(std::fabs(20 * std::log10(rms(x, 2 * kRate, 3 * kRate) / rms(x, 4410, 8820))) < 0.5);
	e.noteOff(60);
	x = render(e, 30 * kRate);
	CHECK(!e.sounding());
	e.setControl(M24::kSustain, at(0)); // struck: letting go changes nothing with RELEASE at DECAY
	e.noteOn(60, 100);
	const auto held = raw(e, 40000);
	e.allSoundOff();
	M24 f;
	home(f, 13);
	f.noteOn(60, 100);
	auto let = raw(f, 4000);
	f.noteOff(60);
	const auto rest = raw(f, 36000);
	let.insert(let.end(), rest.begin(), rest.end());
	M24 g; // the first instance has played before, so it is compared with a new one
	home(g, 13);
	g.noteOn(60, 100);
	CHECK(raw(g, 40000) == let);
	CHECK(peak(render(g, 100)) > 0.0 && !held.empty());
	{ // RELEASE of its own: 30 dB down after its time
		M24 r;
		home(r, 13);
		r.setControl(M24::kSustain, at(1000));
		r.setSetting(0, 2, 0);
		r.setSetting(0, 1, 53); // 10 ms * 2^(52 * 9.64 / 126): 157 ms
		r.noteOn(60, 100);
		const auto before = render(r, 20000);
		r.noteOff(60);
		const auto after = render(r, 20000);
		const double fall = 20 * std::log10(rms(after, 6924 - 300, 6924 + 300) / rms(before, 15000, 20000));
		std::printf("RELEASE at %s: %.1f dB down by then\n", settingText(r, 1, 53).c_str(), fall);
		CHECK(std::fabs(fall + 30) < 3);
	}
	{ // ATTACK: half way up after half of it
		M24 a;
		home(a, 13);
		a.setControl(M24::kSustain, at(1000));
		a.setSetting(0, 2, 0);
		a.setSetting(0, 0, 98); // 604 ms
		a.noteOn(60, 100);
		const auto y = render(a, 2 * kRate);
		CHECK(rms(y, 0, 1000) < 0.1 * rms(y, kRate, 2 * kRate));
		const double half = rms(y, 13230 - 500, 13230 + 500) / rms(y, kRate, 2 * kRate);
		CHECK(half > 0.35 && half < 0.6);
	}
	{ // DARKEN: a bright sound loses its highs as it fades, and with none it only gets quieter
		const auto highs = [](int darken) { // how much of the differences between samples is left late in a note
			M24 d;
			home(d, 9);
			d.setSetting(0, 2, darken);
			d.noteOn(48, 100);
			const auto y = render(d, kRate);
			std::vector<double> steps(y.size());
			for (size_t i = 1; i < y.size(); i++) {
				steps[i] = y[i] - y[i - 1];
			}
			return (rms(steps, 22050, 26460) / rms(y, 22050, 26460)) / (rms(steps, 441, 4410) / rms(y, 441, 4410));
		};
		const double none = highs(0), all = highs(100);
		std::printf("highs left late in a note: %.2f with DARKEN 0, %.2f with 100\n", none, all);
		CHECK(none > 0.9 && all < 0.5);
	}
	{ // velocity is the level; VEL TONE moves knob 3 with it
		M24 v;
		home(v, 1);
		v.setSetting(0, 3, 0);
		v.noteOn(48, 127);
		const auto loud = render(v, 20000);
		v.allSoundOff();
		M24 w;
		home(w, 1);
		w.setSetting(0, 3, 0);
		w.noteOn(48, 64);
		const auto soft = render(w, 20000);
		CHECK(std::fabs(20 * std::log10(peak(soft) / peak(loud)) - 20 * std::log10(64.0 / 127)) < 0.05);
	}
}

static void homeTests() {
	M24 e;
	CHECK(e.loadPreset(0)); // a FILTER
	CHECK(e.setting(0, 4) == 0); // one voice
	CHECK(std::strcmp(e.controlInfo(2).name, "CUTOFF") == 0);
	const int32_t bell = M24::positionOfNumber(21);
	e.setControl(M24::kModel, bell);
	CHECK(std::strcmp(e.controlInfo(1).name, "MATERIAL") == 0);
	CHECK(e.patchPosition(1) == hosted::curve::linearPosition(300, 0, 1000)); // the bell's home, not the bass's 12 %
	CHECK(e.patchPosition(3) == hosted::curve::linearPosition(550, 0, 1000));
	CHECK(e.setting(0, 4) == 7); // the settings nobody has set follow too
	CHECK(e.settingHome(0, 4, 0) == 7);
	CHECK(e.param(M24::kModel) == 1 && e.param(M24::kVoices) == 0); // and the record is as it was
	e.releaseControl(M24::kModel);
	CHECK(e.patchPosition(1) == hosted::curve::linearPosition(120, 0, 1000));
	CHECK(e.setting(0, 4) == 0);
	{ // a setting set by hand stays, with every model, and until it is put back; the record remembers which those are
		e.setSetting(0, 2, 80);
		e.setControl(M24::kModel, bell);
		CHECK(e.setting(0, 2) == 80 && e.setting(0, 5) == 0);
		uint8_t record[M24::kRecordBytes];
		CHECK(e.save(record) == M24::kRecordBytes);
		M24 other;
		CHECK(other.load(record));
		other.setControl(M24::kModel, bell);
		CHECK(other.setting(0, 2) == 80 && other.setting(0, 4) == 7);
		e.setSetting(0, 2, e.settingHome(0, 2, M24::kPreset[0].settings[2]));
		CHECK(e.setting(0, 2) == 50 && e.param(M24::kByHand) == 0);
		e.releaseControl(M24::kModel);
		CHECK(e.setting(0, 2) == M24::kPreset[0].settings[2]);
	}
	{ // a note keeps the model it began with; the next has the new one
		M24 a, b;
		a.loadPreset(3);
		b.loadPreset(3);
		a.noteOn(48, 100);
		b.noteOn(48, 100);
		CHECK(raw(a, 5000) == raw(b, 5000));
		b.setControl(M24::kModel, bell);
		CHECK(raw(a, 5000) == raw(b, 5000));
		a.noteOn(55, 100);
		b.noteOn(55, 100);
		CHECK(raw(a, 5000) != raw(b, 5000));
	}
	{ // what is looked at is not what plays
		M24 a, b;
		a.look(&bell);
		CHECK(std::strcmp(a.controlInfo(1).name, "MATERIAL") == 0 && a.controlIdle(4));
		a.noteOn(48, 100);
		a.look(nullptr);
		CHECK(std::strcmp(a.controlInfo(1).name, "RES") == 0 && !a.controlIdle(4));
		b.noteOn(48, 100);
		CHECK(raw(a, 5000) == raw(b, 5000));
	}
}

// How far one sample goes from the last at most
static double step(const std::vector<double>& x, int from, int to) {
	double most = 0;
	for (int i = std::max(from, 1); i < to; i++) {
		most = std::max(most, std::fabs(x[static_cast<size_t>(i)] - x[static_cast<size_t>(i - 1)]));
	}
	return most;
}

static void voiceTests() {
	{ // eight keys are eight notes: all their sum, as played alone
		std::vector<int32_t> sum(2 * 8000, 0);
		M24 chord;
		home(chord, 9);
		for (int i = 0; i < 8; i++) {
			M24 one;
			home(one, 9);
			one.noteOn(48 + 3 * i, 90);
			const auto x = raw(one, 8000);
			for (size_t k = 0; k < x.size(); k++) {
				sum[k] += x[k];
			}
			chord.noteOn(48 + 3 * i, 90);
		}
		const auto x = raw(chord, 8000);
		int most = 0;
		for (size_t k = 0; k < x.size(); k++) {
			most = std::max(most, std::abs(x[k] - sum[k]));
		}
		std::printf("a chord against its notes: %d of 2^25 apart\n", most);
		CHECK(most < 64); // rounding: eight truncations against one
	}
	{ // a ninth takes the oldest, without a step: PARTIALS is smooth enough to see one
		M24 e;
		home(e, 13);
		e.setControl(M24::kSustain, at(1000));
		for (int i = 0; i < 8; i++) {
			e.noteOn(48 + i, 100);
			render(e, 2000);
		}
		const double plain = step(render(e, 8000), 0, 8000);
		e.noteOn(70, 100);
		const auto after = render(e, 8000);
		std::printf("a stolen voice: steps of %.4f, %.4f before\n", step(after, 0, 400), plain);
		CHECK(step(after, 0, 400) < 1.6 * plain);
		e.noteOff(48); // the one that went: nothing happens
		e.noteOff(70);
		CHECK(e.sounding());
	}
	{ // a choke: gone in 3 ms, on a ramp
		M24 e;
		home(e, 13);
		e.setControl(M24::kSustain, at(1000));
		e.noteOn(48, 100);
		const double plain = step(render(e, 8000), 4000, 8000);
		e.choke();
		const auto after = render(e, 1000);
		CHECK(step(after, 0, 200) < 2.0 * plain);
		CHECK(peak(std::vector<double>(after.begin() + 133, after.end())) == 0.0);
		CHECK(!e.sounding());
	}
	{ // one voice: overlapping notes are tied, the envelope goes on and the pitch slides; the last key let go goes back
		M24 e;
		home(e, 13);
		e.setControl(M24::kKnob2, at(0));
		e.setControl(M24::kKnob3, at(0));
		e.setControl(M24::kKnob4, at(1000));
		e.setControl(M24::kSustain, at(1000));
		e.setSetting(0, 4, 0);
		e.setSetting(0, 5, 73); // 116 ms
		e.noteOn(57, 100);
		render(e, 20000);
		e.noteOn(69, 100);
		const auto slide = render(e, 20000);
		const double early = pitchHz(slide, 0, 1500);
		CHECK(early > 230 && early < 400);
		CHECK(std::fabs(pitchHz(slide, 14000, 20000) - 440.0) < 1.5);
		CHECK(rms(slide, 0, 2000) > 0.7 * rms(slide, 10000, 20000));
		e.noteOff(69);
		CHECK(std::fabs(pitchHz(render(e, 40000), 30000, 40000) - 220.0) < 1.0);
		e.noteOff(57);
		render(e, 20 * kRate);
		CHECK(!e.sounding());
	}
	{ // the pedal holds what is let go
		M24 e;
		home(e, 13);
		e.setControl(M24::kSustain, at(1000));
		e.setSetting(0, 1, 40);
		e.sustainPedal(true);
		e.noteOn(60, 100);
		render(e, 8000);
		e.noteOff(60);
		render(e, 3 * kRate);
		CHECK(e.sounding());
		e.sustainPedal(false);
		render(e, 3 * kRate);
		CHECK(!e.sounding());
	}
	{ // a chip's arpeggio goes on from note to note, whichever voice has the note
		const auto pitches = [](int voices) {
			M24 e;
			home(e, 8);
			e.setSetting(0, 4, voices - 1);
			e.setControl(M24::kSecond, at(0));
			std::vector<int> got;
			for (int i = 0; i < 6; i++) {
				e.noteOn(60, 100);
				got.push_back(static_cast<int>(std::lround(pitchHz(render(e, 6000), 500, 5500))));
				e.noteOff(60);
			}
			return got;
		};
		const auto one = pitches(1), eight = pitches(8);
		CHECK(one == eight);
		CHECK(std::abs(one[0] - one[1]) > 20 && std::abs(one[1] - one[2]) > 20);
	}
}

static void mapTests() {
	M24 e;
	CHECK(e.places(0) == 21 && e.places(1) == 0);
	const char* order[21] = {"FILTER", "DUO",     "FOLD",   "PHASE",  "WAVES",   "PARTIALS", "TERRAIN",
	                         "FM",     "STRINGS", "CHORDS", "CHIP",   "FORMANT", "VOWELS",   "PLUCK",
	                         "BELL",   "SWARM",   "NOISE",  "DUST",   "KICK",    "SNARE",    "HAT"};
	for (int place = 0; place < 21; place++) {
		CHECK(std::strcmp(e.placeInfo(0, place).name, order[place]) == 0);
		CHECK(std::strlen(e.placeInfo(0, place).group) <= 8 && std::strlen(e.placeInfo(0, place).line) <= 44);
		CHECK(e.placeOf(0, e.placePosition(0, place)) == place);
		CHECK(controlText(e, 0, e.placePosition(0, place)) == order[place]);
	}
	CHECK(std::strcmp(e.placeInfo(0, 21).name, "") == 0);
	// What songs and automation hold for a model. These must never change: a saved song would play another model.
	CHECK(M24::positionOfNumber(1) == -2046820352);
	CHECK(M24::positionOfNumber(11) == -1375731712);
	CHECK(M24::positionOfNumber(24) == -503316480);
	for (int number = 1; number < 64; number++) {
		CHECK(M24::numberAt(M24::positionOfNumber(number)) == number);
	}
	const int numbers[24] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24};
	const char* names[24] = {"FILTER",  "PHASE",  "FM BASS",  "FM KEYS", "FM PADS", "TERRAIN", "STRINGS", "CHIP",
	                         "DUO",     "FOLD",   "FM",       "FORMANT", "PARTIALS", "WAVES",  "CHORDS",  "VOWELS",
	                         "SWARM",   "NOISE",  "DUST",     "PLUCK",   "BELL",    "KICK",    "SNARE",   "HAT"};
	for (int i = 0; i < 24; i++) {
		CHECK(std::strcmp(hosted::m24::modelOf(numbers[i])->name, names[i]) == 0);
	}
	// A model this build doesn't have, reserved or never heard of: something sounds, and the record is written as it was
	for (int number : {3, 5, 40, 63}) {
		uint8_t record[M24::kRecordBytes], again[M24::kRecordBytes];
		e.save(record);
		record[4] = static_cast<uint8_t>(number);
		record[6] = 77;
		M24 later;
		CHECK(later.load(record));
		later.noteOn(60, 100);
		CHECK(peak(render(later, 8000)) > 0.05);
		CHECK(later.save(again) == M24::kRecordBytes && std::memcmp(record, again, sizeof record) == 0);
		CHECK(later.placeOf(0, later.patchPosition(0)) == (number < 6 ? 7 : 0)); // FM, or FILTER
		later.setControl(0, M24::positionOfNumber(number));
		later.noteOn(64, 100);
		CHECK(peak(render(later, 8000)) > 0.05);
	}
	CHECK(controlText(e, 0, M24::positionOfNumber(3)) == "FM BASS");
	CHECK(controlText(e, 0, M24::positionOfNumber(40)) == "NEW 40");
}

static void textTests() {
	M24 e;
	const auto says = [&e](int number, int encoder, int value) {
		home(e, number);
		return controlText(e, encoder - 1, at(value));
	};
	CHECK(says(1, 2, 120) == "RES:68 SLOPE:24");
	CHECK(says(1, 2, 500) == "OFF");
	CHECK(says(1, 2, 880) == "RES:68 SLOPE:12");
	CHECK(says(1, 3, 360) == "+19 ST");
	CHECK(says(1, 3, 0) == "-24 ST");
	CHECK(says(1, 4, 250) == "SAW");
	CHECK(says(1, 5, 775) == "+55 %");
	CHECK(says(1, 5, 500) == "0 %");
	CHECK(says(1, 8, 0) == "OFF");
	CHECK(says(9, 2, 500) == "UNISON");
	CHECK(says(9, 2, 1000) == "+24.0 ST");
	CHECK(says(9, 2, 0) == "-24.0 ST");
	CHECK(says(9, 3, 1000) == "SYNC 100");
	CHECK(says(11, 2, 0) == "0.50 X");
	CHECK(says(11, 2, 1000) == "8.00 X");
	CHECK(says(11, 4, 0) == "-100 %");
	CHECK(says(14, 2, 0) == "A" && says(14, 2, 1000) == "A STEP");
	CHECK(says(6, 2, 0) == "1.0" && says(6, 2, 1000) == "8.0");
	CHECK(says(15, 2, 410) == "MIN7");
	CHECK(says(7, 2, 500) == "MIN9");
	CHECK(says(15, 4, 150) == "ORGAN");
	CHECK(says(8, 3, 300) == "DN 1OCT");
	CHECK(says(8, 3, 1000) == "RND 4OCT");
	CHECK(says(12, 2, 0) == "-24 ST");
	CHECK(says(12, 3, 0) == "33 Hz");
	CHECK(says(12, 3, 1000) == "4.18 kHz");
	CHECK(says(16, 2, 100) == "SOFT" && says(16, 2, 1000) == "ROBOT");
	CHECK(says(16, 4, 0) == "A" && says(16, 4, 1000) == "U");
	CHECK(says(18, 2, 300) == "LOW:40 BAND:60");
	CHECK(says(19, 4, 1000) == "RING 100");
	CHECK(says(21, 6, 0) == "--");
	CHECK(says(22, 5, 460) == "-2 ST");
	CHECK(std::strcmp(e.controlInfo(5).name, "") == 0 && says(22, 6, 500).empty());
	CHECK(settingText(e, 0, 0) == "OFF" && settingText(e, 0, 98) == "604 ms" && settingText(e, 0, 127) == "4.09 s");
	CHECK(settingText(e, 1, 0) == "DECAY" && settingText(e, 4, 7) == "8" && settingText(e, 6, 127) == "+49 ct");
	for (const auto& model : kModels) { // every text there is fits
		if (!model.plays) {
			continue;
		}
		home(e, model.number);
		for (int control = 0; control < 8; control++) {
			const auto about = e.controlInfo(control);
			CHECK(std::strlen(about.name) <= 8 && std::strlen(e.controlIdleWhy(control)) <= 9);
			for (int value = 0; value <= 1000; value += 5) {
				const std::string text = controlText(e, control, at(value));
				CHECK(text.empty() == (about.name[0] == 0));
				CHECK(text.size() <= 9 || text.find(':') != std::string::npos);
			}
		}
	}
	for (int slot = 0; slot < 8; slot++) {
		CHECK(std::strlen(e.settingInfo(0, slot).name) <= 8);
		for (int value = 0; value < e.settingInfo(0, slot).values; value++) {
			CHECK(!settingText(e, slot, value).empty() && settingText(e, slot, value).size() <= 9);
		}
	}
}

// What is said to be idle changes nothing at the next note, and nothing else is without effect
static void idleTests() {
	for (const auto& model : kModels) {
		if (!model.plays) {
			continue;
		}
		const auto play = [&model](int control, int value, int slot, int setting) {
			M24 e;
			home(e, model.number);
			if (slot == 5 || control == 5) {
				e.setSetting(0, 4, slot == 5 ? 0 : 7);
			}
			if (control == 6) {
				e.setSetting(0, 0, 0); // up at once, so that there is something to sustain
			}
			if (control >= 0) {
				e.setControl(control, at(value));
			}
			if (slot >= 0) {
				e.setSetting(0, slot, setting);
			}
			e.noteOn(48, 70);
			auto x = raw(e, 6000);
			e.noteOn(55, 120); // tied, where there is one voice
			const auto y = raw(e, 6000);
			e.noteOff(48);
			e.noteOff(55);
			const auto z = raw(e, 12000);
			x.insert(x.end(), y.begin(), y.end());
			x.insert(x.end(), z.begin(), z.end());
			return x;
		};
		M24 e;
		home(e, model.number);
		for (int control = 1; control < 8; control++) {
			const bool there = e.controlInfo(control).name[0] != 0 && !e.controlIdle(control);
			const bool changes = play(control, 100, -1, 0) != play(control, 900, -1, 0);
			if (there != changes) {
				std::printf("%s encoder %d: %s\n", model.name, control + 1, there ? "does nothing" : "does something");
			}
			CHECK(there == changes);
		}
		for (int slot = 0; slot < 8; slot++) {
			if (slot == 5) {
				e.setSetting(0, 4, 0);
			}
			const int top = e.settingInfo(0, slot).values - 1;
			const bool there = e.settingIdle(0, slot) == nullptr;
			const bool changes = play(-1, 0, slot, slot == 4 ? 0 : top / 8) != play(-1, 0, slot, top);
			const bool struck = slot == 5 && Voice::ownEnvelope(model.number); // it glides only where notes are tied
			if (there != changes && !struck) {
				std::printf("%s setting %d: %s\n", model.name, slot + 1, there ? "does nothing" : "does something");
			}
			CHECK(there == changes || struck);
		}
	}
}

static uint64_t hashOf(const std::vector<int32_t>& x, uint64_t h) {
	for (int32_t v : x) {
		h = (h ^ static_cast<uint32_t>(v)) * 1099511628211ULL;
	}
	return h;
}
static void seamTests() {
	for (int preset = 0; preset < M24::kPresets; preset++) { // the samples do not depend on how the caller cuts time
		std::vector<std::vector<int32_t>> runs;
		for (int block : {1, 7, 64, 128, 1000}) {
			M24 e;
			e.loadPreset(preset);
			e.noteOn(60, 110);
			auto x = raw(e, 3000, block);
			e.noteOn(64, 90);
			e.noteOff(60);
			auto y = raw(e, 6000, block);
			e.choke();
			const auto z = raw(e, 500, block);
			x.insert(x.end(), y.begin(), y.end());
			x.insert(x.end(), z.begin(), z.end());
			runs.push_back(x);
		}
		for (size_t i = 1; i < runs.size(); i++) {
			CHECK(runs[i] == runs[0]);
		}
	}
	for (int number : {18, 19, 24, 20}) { // an instance stands alone, its random numbers too
		M24 alone, a, b;
		home(alone, number);
		home(a, number);
		home(b, 19);
		alone.noteOn(60, 100);
		a.noteOn(60, 100);
		const auto want = raw(alone, 6400);
		std::vector<int32_t> got;
		for (int i = 0; i < 100; i++) {
			if (i % 9 == 0) {
				b.noteOn(50 + i / 9, 100);
			}
			const auto part = raw(a, 64);
			raw(b, 100);
			got.insert(got.end(), part.begin(), part.end());
		}
		CHECK(got == want);
	}
	{ // no call the audio routine makes allocates, whatever comes; nothing it plays is out of bounds or no number
		M24 e;
		std::vector<int32_t> buf(2 * 512, 0);
		uint32_t seed = 5;
		const auto random = [&seed](int below) {
			seed = seed * 1664525u + 1013904223u;
			return static_cast<int>((seed >> 8) % static_cast<uint32_t>(below));
		};
		const long before = allocations;
		double most = 0;
		for (int i = 0; i < 30000; i++) {
			switch (random(8)) {
			case 0:
			case 1:
				e.noteOn(random(128), 1 + random(127));
				break;
			case 2:
			case 3:
				e.noteOff(random(128));
				break;
			case 4:
				e.setControl(random(8), static_cast<int32_t>(seed * 2654435761u));
				break;
			case 5:
				e.setSetting(0, random(8), random(128));
				break;
			case 6:
				if (random(20) == 0) {
					e.loadPreset(random(M24::kPresets));
				}
				e.releaseControl(random(8));
				break;
			default:
				random(6) == 0 ? e.choke() : (random(5) == 0 ? e.allNotesOff() : e.sustainPedal(random(3) == 0));
				e.pitchBend(random(16384) - 8192);
				break;
			}
			std::fill(buf.begin(), buf.end(), 0);
			e.renderAdd(buf.data(), static_cast<size_t>(random(512)));
			for (int32_t v : buf) {
				most = std::max(most, std::fabs(v / kScale));
			}
		}
		CHECK(allocations == before);
		std::printf("30000 random things: peak %.1f\n", most);
		CHECK(most < 30.0 && most > 0.3); // no 64, which is a number that isn't one
	}
	{ // the processor's setting for tiny numbers is as the caller had it
#if defined(__i386__) || defined(__x86_64__)
		const uint32_t was = _mm_getcsr();
		M24 e;
		e.noteOn(60, 100);
		raw(e, 1000);
		e.choke();
		CHECK((_mm_getcsr() & 0xFFC0u) == (was & 0xFFC0u));
#endif
	}
	{ // the record: every preset saves and loads back the same sound; what is not a record changes nothing
		uint8_t record[M24::kRecordBytes];
		for (int preset = 0; preset < M24::kPresets; preset++) {
			M24 e, other;
			CHECK(e.loadPreset(preset));
			CHECK(e.save(record) == M24::kRecordBytes);
			CHECK(std::memcmp(record, "M24\x01", 4) == 0);
			CHECK(other.load(record));
			for (int id = 0; id < M24::kParamCount; id++) {
				CHECK(other.param(id) == e.param(id) && e.param(id) <= M24::paramMax(id));
			}
			e.noteOn(60, 100);
			other.noteOn(60, 100);
			CHECK(raw(e, 8000) == raw(other, 8000));
			CHECK(std::strlen(M24::kPreset[preset].name) > 0 && std::strlen(M24::kPreset[preset].name) <= 14);
		}
		M24 e;
		e.save(record);
		for (int bad : {0, 3, 5, 22}) { // the magic, the version, a control past 1000, VOICES past 8
			uint8_t wrong[M24::kRecordBytes];
			std::memcpy(wrong, record, sizeof wrong);
			wrong[bad] = 0x70;
			CHECK(!e.load(wrong));
		}
		CHECK(!e.load(std::span<const uint8_t>(record, 5)));
		CHECK(e.param(M24::kModel) == 1 && e.save(std::span<uint8_t>(record, 4)) == 0);
		CHECK(!e.loadPreset(-1) && !e.loadPreset(M24::kPresets));
	}
	{ // the sound is pinned: a hit of each preset, hashed. A change here is a change of the sound, and of songs that have
	  // it: say so in the pull request and raise kSoundRevision.
		uint64_t all = 1469598103934665603ULL;
		for (int preset = 0; preset < M24::kPresets; preset++) {
			M24 e;
			e.loadPreset(preset);
			e.noteOn(60, 100);
			all = hashOf(raw(e, kRate), all);
			e.noteOff(60);
			e.noteOn(67, 60);
			all = hashOf(raw(e, kRate / 2), all);
		}
		std::printf("hash of every preset: 0x%016llxULL\n", static_cast<unsigned long long>(all));
		CHECK(all == 0xc2a7ca0eda7d7e46ULL);
	}
}

// The loudest 400 ms by BS.1770's weighting (its filters as designed for 44100 Hz), in LUFS
static double loudness(const std::vector<int32_t>& stereo) {
	double best = 0;
	const size_t frames = stereo.size() / 2;
	std::vector<double> weighed(frames, 0.0);
	for (size_t side = 0; side < 2; side++) {
		const double b[3] = {1.5308412300503478, -2.6509799951547297, 1.1690790799215869};
		const double a[2] = {-1.6636551132560204, 0.7125954280732254};
		const double c[2] = {-1.9891696736297957, 0.9891990357870394};
		double x1 = 0, x2 = 0, y1 = 0, y2 = 0, v1 = 0, v2 = 0;
		for (size_t i = 0; i < frames; i++) {
			const double x = stereo[2 * i + side] / kScale;
			const double y = b[0] * x + b[1] * x1 + b[2] * x2 - a[0] * y1 - a[1] * y2;
			const double v = y - 2 * y1 + y2 - c[0] * v1 - c[1] * v2;
			x2 = x1, x1 = x, y2 = y1, y1 = y, v2 = v1, v1 = v;
			weighed[i] += v * v;
		}
	}
	double sum = 0;
	for (size_t i = 0; i < frames; i++) {
		sum += weighed[i] - (i >= 17640 ? weighed[i - 17640] : 0.0);
		best = std::max(best, sum / 17640);
	}
	return -0.691 + 10 * std::log10(best + 1e-15);
}

// A note of each preset is as loud as any other's, and so is every model at its home: -19 LUFS for its loudest 400 ms,
// the mean of three keys. The drums are where DRUM's are: kick -14, snare -16.5, hat -24.
static void loudnessTests() {
	const auto of = [](int preset, int number) {
		double sum = 0;
		int count = 0;
		M24 look;
		look.loadPreset(std::max(preset, 0));
		const bool drum = number >= 22, low = preset >= 0 && !drum && look.param(M24::kVoices) == 0;
		for (int key : {48, 60, 72}) {
			if (drum && key != 60) {
				continue;
			}
			M24 e;
			if (preset >= 0) {
				e.loadPreset(preset);
			}
			else {
				home(e, number);
			}
			e.noteOn(key - (low ? 12 : 0), 100);
			auto x = raw(e, 66150);
			e.noteOff(key - (low ? 12 : 0));
			const auto y = raw(e, 22050);
			x.insert(x.end(), y.begin(), y.end());
			sum += loudness(x);
			count++;
		}
		const double wanted = number == 22 ? -14.0 : (number == 23 ? -16.5 : (number == 24 ? -24.0 : -19.0));
		return sum / count - wanted;
	};
	double worst = 0;
	for (int preset = 0; preset < M24::kPresets; preset++) {
		// WOOD BAR is over so soon that 400 ms of it are mostly silence: it is as loud to the ear a little lower
		const bool wood = std::strcmp(M24::kPreset[preset].name, "WOOD BAR") == 0;
		const double off = of(preset, M24::kPreset[preset].number) + (wood ? 2.0 : 0.0);
		worst = std::max(worst, std::fabs(off));
		if (std::fabs(off) > 1.0) {
			std::printf("%s: %+.1f dB\n", M24::kPreset[preset].name, off);
		}
		CHECK(std::fabs(off) <= 1.0);
	}
	for (const auto& model : kModels) {
		if (model.plays) {
			const double off = of(-1, model.number);
			worst = std::max(worst, std::fabs(off));
			if (std::fabs(off) > 1.0) {
				std::printf("%s at home: %+.1f dB\n", model.name, off);
			}
			CHECK(std::fabs(off) <= 1.0);
		}
	}
	std::printf("every preset and every home within %.1f dB of its loudness\n", worst);
}

int main() {
	sourceTests();
	modelTests();
	envelopeTests();
	homeTests();
	voiceTests();
	mapTests();
	textTests();
	idleTests();
	seamTests();
	loudnessTests();
	std::printf(failures == 0 ? "m24: all tests pass\n" : "m24: %d FAILED\n", failures);
	return failures == 0 ? 0 : 1;
}
