/* SPDX-License-Identifier: GPL-3.0-or-later */
// The MINI voice through hosted::Engine only. No firmware and no test framework: run.sh builds it with g++.
#include "mini_hosted.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

using hosted::Mini;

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
// The most the voice can put out, as a part of the Q31's full scale: 1 (the ladder's bound) times the volume's top
// (127 / 96) times the drive's most make-up (2^(64/48)) times the emphasis's (1 + 4.6 / 2) times 2^24.5.
static const double kBound = (127.0 / 96.0) * std::pow(2.0, 64.0 / 48.0) * (1 + 0.5 * 4.6) * 23726566.0 / 2147483648.0;

// Left channel as float, full scale 1.0 at Q31.
static std::vector<float> render(hosted::Engine& e, int frames, int block = 64) {
	std::vector<int32_t> buf(static_cast<size_t>(frames) * 2, 0);
	for (int at = 0; at < frames; at += block) {
		e.renderAdd(buf.data() + 2 * at, static_cast<size_t>(frames - at < block ? frames - at : block));
	}
	std::vector<float> out(static_cast<size_t>(frames));
	for (int i = 0; i < frames; i++) {
		out[static_cast<size_t>(i)] = static_cast<float>(buf[static_cast<size_t>(2 * i)]) / 2147483648.0f;
	}
	return out;
}

static double rms(const std::vector<float>& x, int from, int to) {
	double sum = 0;
	for (int i = from; i < to; i++) {
		sum += static_cast<double>(x[static_cast<size_t>(i)]) * x[static_cast<size_t>(i)];
	}
	return std::sqrt(sum / (to - from));
}

static double peak(const std::vector<float>& x) {
	double top = 0;
	for (float v : x) {
		top = std::fabs(v) > top ? std::fabs(v) : top;
	}
	return top;
}

// Brightness: the level of the sample-to-sample difference against the level itself.
static double brightness(const std::vector<float>& x, int from, int to) {
	std::vector<float> d(x.size(), 0.0f);
	for (int i = from + 1; i < to; i++) {
		d[static_cast<size_t>(i)] = x[static_cast<size_t>(i)] - x[static_cast<size_t>(i - 1)];
	}
	return rms(d, from, to) / rms(x, from, to);
}

// The pitch in Hz: the first strong peak of the autocorrelation, with a parabola through its neighbors.
static double pitchHz(const std::vector<float>& x, int from, int length, int maxLag = 1000) {
	std::vector<double> r(static_cast<size_t>(maxLag) + 1, 0.0);
	double top = -1e30;
	for (int lag = 20; lag <= maxLag; lag++) {
		double sum = 0;
		for (int i = from; i < from + length; i++) {
			sum += static_cast<double>(x[static_cast<size_t>(i)]) * x[static_cast<size_t>(i + lag)];
		}
		r[static_cast<size_t>(lag)] = sum;
		top = sum > top ? sum : top;
	}
	for (int lag = 21; lag < maxLag; lag++) {
		const double v = r[static_cast<size_t>(lag)];
		if (v > 0.9 * top && v >= r[static_cast<size_t>(lag - 1)] && v >= r[static_cast<size_t>(lag + 1)]) {
			const double a = r[static_cast<size_t>(lag - 1)], c = r[static_cast<size_t>(lag + 1)];
			return kRate / (lag + 0.5 * (a - c) / (a - 2 * v + c));
		}
	}
	return 0;
}

// One oscillator at 8', the filter open and plain, the loudness an organ's: for measuring pitch.
static void plain(Mini& e, int wave = 2) {
	const uint8_t pots[Mini::kParamCount] = {120, 0, 0, 0, 60, 127, 0, 64, 0, 60, 127, 0, 3, 3, 3,
	                                         static_cast<uint8_t>(wave), 2, 2, 110, 0, 0, 0, 0, 7, 7, 64, 64, 0, 96};
	for (int id = 0; id < Mini::kParamCount; id++) {
		e.setParam(id, pots[id]);
	}
}

static void pitchTests() {
	for (int wave = 0; wave <= 5; wave++) { // A2 is 110 Hz with every wave
		Mini e;
		plain(e, wave);
		e.noteOn(45, 80);
		auto x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 8000, 16000) - 110.0) < 0.3);
		CHECK(rms(x, 8000, 24000) > 0.001);
	}
	{ // the ranges are octaves: 16' is 55 Hz, 4' 220 Hz; the second oscillator a fifth up alone is 164.8 Hz
		Mini e;
		plain(e);
		e.setParam(Mini::kRange1, 2);
		e.noteOn(45, 80);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 55.0) < 0.2);
		e.setParam(Mini::kRange1, 4);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 220.0) < 0.6);
		e.setParam(Mini::kLevel1, 0);
		e.setParam(Mini::kLevel2, 110);
		e.setParam(Mini::kSemi2, 14);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 164.81) < 0.5);
		e.setParam(Mini::kSemi2, 7);
		e.setParam(Mini::kFine2, 127); // 49 cents up
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 110.0 * std::pow(2.0, 0.492 / 12)) < 0.4);
	}
	{ // the bend is 2 semitones each way
		Mini e;
		plain(e);
		e.noteOn(45, 80);
		e.pitchBend(8191);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 123.47) < 0.4);
		e.pitchBend(-8192);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 98.0) < 0.3);
	}
}

static void noteTests() {
	{ // silent when idle: nothing sounds before a note, and render adds nothing
		Mini e;
		CHECK(!e.sounding());
		CHECK(peak(render(e, 4096)) == 0.0);
		e.noteOn(45, 100);
		CHECK(e.sounding());
		CHECK(peak(render(e, 4096)) > 0.001);
		e.noteOff(45);
		render(e, 20 * kRate); // the longest tail of the first preset is long over
		CHECK(!e.sounding());
		CHECK(peak(render(e, 4096)) == 0.0);
		e.noteOn(45, 0); // not a note
		e.noteOn(128, 100);
		e.noteOn(-1, 100);
		CHECK(!e.sounding());
	}
	{ // the last note sounds; letting it go returns to the one still held; the first one let go changes nothing
		Mini e;
		plain(e);
		e.noteOn(45, 80);
		e.noteOn(57, 80);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 220.0) < 0.6);
		e.noteOn(52, 80);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 164.81) < 0.5);
		e.noteOff(57);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 164.81) < 0.5);
		e.noteOff(52);
		CHECK(std::fabs(pitchHz(render(e, kRate), 8000, 16000) - 110.0) < 0.3);
		CHECK(e.sounding());
		e.noteOff(45);
		render(e, kRate);
		CHECK(!e.sounding());
	}
	{ // legato: a note that overlaps does not start the contours again; one after a gap does
		Mini e;
		plain(e);
		e.setParam(Mini::kLoudDecay, 40); // 55 ms
		e.setParam(Mini::kLoudSustain, 10);
		e.noteOn(45, 80);
		auto x = render(e, kRate / 2);
		const double start = rms(x, 0, 2000), settled = rms(x, 20000, 22000);
		CHECK(start > 4 * settled);
		e.noteOn(57, 80); // overlapping
		x = render(e, kRate / 2);
		CHECK(rms(x, 0, 2000) < 1.5 * settled);
		CHECK(std::fabs(pitchHz(x, 8000, 8000) - 220.0) < 0.6);
		e.noteOff(57);
		e.noteOff(45);
		render(e, kRate / 2);
		e.noteOn(57, 80); // after a gap
		x = render(e, kRate / 2);
		CHECK(rms(x, 0, 2000) > 4 * settled);
	}
	{ // glide: off, the pitch is there at once; on, it is between the two for a while, and arrives
		Mini e;
		plain(e);
		e.noteOn(45, 80);
		render(e, 8000);
		e.noteOn(57, 80);
		auto x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 100, 2000) - 220.0) < 1.0);
		e.setParam(Mini::kGlide, 70); // 133 ms
		e.noteOff(57);
		x = render(e, kRate);
		const double early = pitchHz(x, 441, 1500);
		CHECK(early > 125.0 && early < 215.0);
		CHECK(std::fabs(pitchHz(x, 30000, 8000) - 110.0) < 0.5);
		e.noteOff(45); // and it glides without legato too, as the original does
		render(e, kRate / 4);
		e.setParam(Mini::kGlide, 90); // 444 ms
		e.noteOn(69, 80);
		x = render(e, 2 * kRate);
		const double up = pitchHz(x, 441, 1500, 500);
		CHECK(up > 112.0 && up < 300.0);
		CHECK(std::fabs(pitchHz(x, 70000, 8000) - 440.0) < 2.0);
	}
	{ // decay is the release: with the switch on a released note dies away over the decay time, off it stops
		for (int decays = 0; decays < 2; decays++) {
			Mini e;
			plain(e);
			e.setParam(Mini::kLoudDecay, 90); // 1.1 s
			e.setParam(Mini::kDecaySwitch, decays);
			e.noteOn(45, 80);
			auto x = render(e, kRate / 2);
			const double held = rms(x, 15000, 20000);
			e.noteOff(45);
			x = render(e, 3 * kRate);
			const double after = rms(x, 4410, 8820); // 100 to 200 ms after the key
			if (decays != 0) {
				CHECK(after > 0.3 * held && after < 0.95 * held);
				CHECK(rms(x, 2 * kRate, 2 * kRate + 4410) < 0.02 * held);
			}
			else {
				CHECK(after < 0.001 * held);
			}
			CHECK(!e.sounding());
		}
	}
	{ // a stop that must not ring; released notes ring out
		Mini e;
		e.setParam(Mini::kLoudDecay, 100);
		e.noteOn(45, 100);
		render(e, 8000);
		e.allNotesOff();
		CHECK(e.sounding());
		CHECK(peak(render(e, 2000)) > 0.0001);
		e.allSoundOff();
		CHECK(!e.sounding());
		CHECK(peak(render(e, 2000)) == 0.0);
		e.noteOn(45, 100);
		CHECK(peak(render(e, 2000)) > 0.001); // and it plays again
	}
}

static void filterTests() {
	{ // the cutoff closes the sound; the contour opens it at a note's start by its amount
		Mini e;
		plain(e);
		e.noteOn(45, 80);
		const double open = brightness(render(e, kRate / 2), 8000, 20000);
		e.setParam(Mini::kCutoff, 50);
		const double closed = brightness(render(e, kRate / 2), 8000, 20000);
		CHECK(open > 3 * closed);
		e.noteOff(45);
		render(e, kRate / 2);
		e.setParam(Mini::kContour, 100);
		e.setParam(Mini::kFilterDecay, 60); // 180 ms
		e.setParam(Mini::kFilterSustain, 0);
		e.noteOn(45, 80);
		auto x = render(e, kRate);
		CHECK(brightness(x, 200, 2200) > 2 * brightness(x, 30000, 40000));
		CHECK(std::fabs(brightness(x, 30000, 40000) - closed) < 0.15 * closed);
		// key tracking: with all of it, a note two octaves up is filtered as openly for its pitch
		e.setParam(Mini::kContour, 0);
		e.setParam(Mini::kKeyTrack, 3);
		e.noteOff(45);
		render(e, kRate / 2);
		e.noteOn(36, 80);
		const double low = brightness(render(e, kRate / 2), 8000, 20000);
		e.noteOff(36);
		render(e, kRate / 2);
		e.noteOn(60, 80);
		const double high = brightness(render(e, kRate / 2), 8000, 20000);
		CHECK(high > 3 * low); // four times the pitch through four times the cutoff
	}
	{ // emphasis: at the top the filter sings with no oscillator, an octave up for a key an octave up when it tracks
		Mini e;
		plain(e);
		e.setParam(Mini::kLevel1, 0);
		e.setParam(Mini::kEmphasis, 127);
		e.setParam(Mini::kCutoff, 60);
		e.setParam(Mini::kKeyTrack, 3);
		e.noteOn(60, 80);
		auto x = render(e, kRate);
		CHECK(rms(x, 20000, 40000) > 0.0005);
		const double low = pitchHz(x, 20000, 16000);
		e.noteOn(72, 80);
		x = render(e, kRate);
		const double high = pitchHz(x, 20000, 16000);
		std::printf("the filter sings at %.1f Hz for C4 and %.1f Hz for C5 (cutoff 60, all the key tracking)\n", low, high);
		CHECK(low > 100.0 && high / low > 1.9 && high / low < 2.1);
		// under the singing point it does not: the same with the emphasis at 100 is silent
		Mini quiet;
		plain(quiet);
		quiet.setParam(Mini::kLevel1, 0);
		quiet.setParam(Mini::kEmphasis, 100);
		quiet.noteOn(60, 80);
		CHECK(rms(render(quiet, kRate), 20000, 40000) < 0.00001);
	}
	{ // drive: more of it flattens a triangle's tips (its peak comes nearer its level) and the level does not run away
		Mini e;
		plain(e, 0);
		e.noteOn(45, 80);
		auto x = render(e, kRate / 2);
		std::vector<float> steady(x.begin() + 8000, x.end());
		const double cleanLevel = rms(x, 8000, 20000), cleanCrest = peak(steady) / cleanLevel;
		e.setParam(Mini::kDrive, 127);
		x = render(e, kRate / 2);
		steady.assign(x.begin() + 8000, x.end());
		CHECK(peak(steady) / rms(x, 8000, 20000) < 0.8 * cleanCrest);
		CHECK(rms(x, 8000, 20000) < 4 * cleanLevel);
	}
	{ // noise alone sounds, white brighter than pink
		Mini e;
		plain(e);
		e.setParam(Mini::kLevel1, 0);
		e.setParam(Mini::kNoise, 127);
		e.noteOn(60, 80);
		auto x = render(e, kRate / 2);
		const double white = brightness(x, 4000, 20000);
		CHECK(rms(x, 4000, 20000) > 0.001);
		e.setParam(Mini::kNoisePink, 1);
		x = render(e, kRate / 2);
		CHECK(rms(x, 4000, 20000) > 0.0003);
		CHECK(brightness(x, 4000, 20000) < 0.8 * white);
	}
}

// Stable and bounded at full emphasis and full drive for every note, with every level up, at three cutoffs
static void stabilityTests() {
	double top = 0;
	for (int cutoff = 0; cutoff <= 127; cutoff += 63) {
		for (int note = 0; note <= 127; note++) {
			Mini e;
			const uint8_t pots[Mini::kParamCount] = {static_cast<uint8_t>(cutoff == 126 ? 127 : cutoff), 127, 127, 0, 50, 64,
			                                         0, 127, 0, 60, 127, 1, 3, 4, 2, static_cast<uint8_t>(note % 6), 3, 2,
			                                         127, 127, 127, 127, 0, 14, 0, 127, 0, 3, 127};
			for (int id = 0; id < Mini::kParamCount; id++) {
				e.setParam(id, pots[id]);
			}
			e.noteOn(note, 127);
			e.pitchBend(note % 2 != 0 ? 8191 : -8192);
			const double p = peak(render(e, kRate / 4));
			top = p > top ? p : top;
			CHECK(p > 0.0);
			e.noteOff(note);
			render(e, 12 * kRate);
			CHECK(!e.sounding());
		}
	}
	std::printf("full emphasis, full drive, every note: peak %.4f of the Q31 (bound %.4f, %.1f dB under full scale)\n",
	            top, kBound, -20 * std::log10(top));
	CHECK(top <= kBound);
}

// How far under the fundamental the strongest partial lies that is no harmonic of `f0`: what the oscillator's edges
// folded back from above half the sample rate. One second, a Hann window, a plain transform of the bins asked for.
static double strayDb(const std::vector<float>& x, int from, double f0) {
	const int n = kRate;
	const double pi = 3.14159265358979323846;
	std::vector<double> w(n);
	for (int i = 0; i < n; i++) {
		w[i] = x[from + i] * (0.5 - 0.5 * std::cos(2 * pi * i / n));
	}
	auto power = [&](int bin) { // Goertzel
		const double c = 2 * std::cos(2 * pi * bin / n);
		double s1 = 0, s2 = 0;
		for (int i = 0; i < n; i++) {
			const double s0 = w[i] + c * s1 - s2;
			s2 = s1;
			s1 = s0;
		}
		return s1 * s1 + s2 * s2 - c * s1 * s2;
	};
	const double fundamental = power(static_cast<int>(f0 + 0.5));
	double stray = 0;
	for (int bin = 30; bin < n / 2; bin += 1) {
		const double harmonic = std::floor(bin / f0 + 0.5) * f0;
		if (std::fabs(bin - harmonic) < 6) {
			continue;
		}
		stray = std::max(stray, power(bin));
	}
	return 10 * std::log10(fundamental / stray);
}

static void aliasTests() {
	const auto hz = [](int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); };
	{ // a saw and a square at C7 (2093 Hz), filter open: what folds back stays 58 dB under the fundamental (60.5 and
	  // 59.3 as measured here; two-point edges left 49.3 and 48.4), and 51 dB under at C8 (54.0 and 52.1, from 42.7
	  // and 41.7)
		for (int wave : {2, 3}) {
			Mini e;
			plain(e, wave);
			e.setParam(Mini::kCutoff, 127);
			e.noteOn(96, 100);
			const double c7 = strayDb(render(e, 2 * kRate), kRate / 2, hz(96));
			e.allSoundOff();
			e.noteOn(108, 100);
			const double c8 = strayDb(render(e, 2 * kRate), kRate / 2, hz(108));
			std::printf("wave %d: stray partial %.1f dB under the fundamental at C7, %.1f dB at C8\n", wave, c7, c8);
			CHECK(c7 > 58.0);
			CHECK(c8 > 51.0);
		}
	}
	{ // a triangle's corners are rounded up there too: 75.8 dB under at C7 (54.4 before)
		Mini e;
		plain(e, 0);
		e.setParam(Mini::kCutoff, 127);
		e.noteOn(96, 100);
		const double c7 = strayDb(render(e, 2 * kRate), kRate / 2, hz(96));
		std::printf("triangle: stray partial %.1f dB under the fundamental at C7\n", c7);
		CHECK(c7 > 72.0);
	}
	{ // and low notes are the samples they were: A1, every wave, against a hash of the two-point engine's output
		static const uint64_t kWas[6] = {0xffb15b4f37971cd7ULL, 0x7c294a23b042bef2ULL, 0x2c8ef228e7197ac7ULL,
		                                 0x05a9622da8e5fc91ULL, 0xed2bcd4186d7aee5ULL, 0xde149e60369e754aULL};
		for (int wave = 0; wave <= 5; wave++) {
			Mini e;
			plain(e, wave);
			e.noteOn(33, 100);
			const auto x = render(e, kRate);
			uint64_t h = 1469598103934665603ULL;
			for (float v : x) {
				uint32_t bits;
				std::memcpy(&bits, &v, 4);
				h = (h ^ bits) * 1099511628211ULL;
			}
			if (kWas[wave] != h) {
				std::printf("wave %d at A1: 0x%016llxULL\n", wave, static_cast<unsigned long long>(h));
			}
			CHECK(kWas[wave] == h);
		}
	}
}

static void idleTests() {
	Mini e; // with CONTOUR at 0 the contour's ATTACK, DECAY and SUSTAIN (controls 3 to 5) do nothing, and say so
	e.setParam(Mini::kContour, 0);
	for (int control = 0; control < 8; control++) {
		CHECK(e.controlIdle(control) == (control >= 3 && control <= 5));
	}
	e.setControl(2, 0x20000000); // CONTOUR turned up on the Push: they work again
	for (int control = 0; control < 8; control++) {
		CHECK(!e.controlIdle(control));
	}
	e.setParam(Mini::kContour, 64);
	e.setControl(2, -0x7FFFFFFF - 1); // and turned to nothing by hand, over a record that has some
	CHECK(e.controlIdle(3) && e.controlIdle(4) && e.controlIdle(5) && !e.controlIdle(2) && !e.controlIdle(6));
	CHECK(!e.controlIdle(-1) && !e.controlIdle(8));
}

static void seamTests() {
	{ // the samples do not depend on how the caller cuts time
		std::vector<std::vector<float>> runs;
		for (int block : {1, 7, 64, 128, 1000}) {
			Mini e;
			e.loadPreset(4); // with glide
			e.noteOn(45, 100);
			auto x = render(e, 10000, block);
			e.noteOn(57, 100);
			e.setParam(Mini::kCutoff, 90);
			auto y = render(e, 10000, block);
			e.noteOff(57);
			e.noteOff(45);
			auto z = render(e, 10000, block);
			x.insert(x.end(), y.begin(), y.end());
			x.insert(x.end(), z.begin(), z.end());
			runs.push_back(x);
		}
		for (size_t i = 1; i < runs.size(); i++) {
			CHECK(runs[i] == runs[0]);
		}
	}
	{ // no call the audio routine makes allocates
		Mini e;
		std::vector<int32_t> buf(2 * 4096, 0);
		const long before = allocations;
		e.noteOn(45, 100);
		e.renderAdd(buf.data(), 4096);
		e.setControl(0, 0x7FFFFFFF);
		e.setParam(Mini::kEmphasis, 100);
		e.noteOn(57, 100);
		e.pitchBend(1000);
		e.renderAdd(buf.data(), 4096);
		e.noteOff(57);
		e.allNotesOff();
		e.renderAdd(buf.data(), 4096);
		e.allSoundOff();
		CHECK(allocations == before);
	}
	{ // the record: every preset saves and loads back the same sound; what is not a record changes nothing
		for (int preset = 0; preset < Mini::kPresets; preset++) {
			Mini e;
			CHECK(e.loadPreset(preset));
			uint8_t record[Mini::kRecordBytes];
			CHECK(e.save(record) == Mini::kRecordBytes);
			CHECK(std::memcmp(record, "MINI\x01", 5) == 0);
			Mini other;
			CHECK(other.load(record));
			for (int id = 0; id < Mini::kParamCount; id++) {
				CHECK(other.param(id) == Mini::kPreset[preset].pots[id]);
				CHECK(Mini::kPreset[preset].pots[id] <= Mini::paramMax(id));
			}
			e.noteOn(45, 100);
			other.noteOn(45, 100);
			CHECK(render(e, 8000) == render(other, 8000));
			CHECK(std::strlen(Mini::kPreset[preset].name) > 0);
		}
		Mini e;
		uint8_t record[Mini::kRecordBytes];
		e.save(record);
		uint8_t small[4];
		CHECK(e.save(small) == 0);
		e.setParam(Mini::kCutoff, 99);
		record[0] = 'O';
		CHECK(!e.load(record));
		record[0] = 'M';
		record[5 + Mini::kWave1] = 6;
		CHECK(!e.load(record));
		record[5 + Mini::kWave1] = 2;
		CHECK(!e.load(std::span<const uint8_t>(record, Mini::kRecordBytes - 1)));
		CHECK(e.param(Mini::kCutoff) == 99);
		CHECK(e.load(record));
		CHECK(e.param(Mini::kCutoff) == Mini::kPreset[0].pots[Mini::kCutoff]);
		e.setParam(Mini::kWave1, 99); // clamped
		CHECK(e.param(Mini::kWave1) == 5);
		CHECK(!e.loadPreset(Mini::kPresets) && !e.loadPreset(-1));
	}
	{ // the eight live controls lie on top of the record
		Mini e;
		const char* names[8] = {"CUTOFF", "EMPHASIS", "CONTOUR", "ATTACK", "DECAY", "SUSTAIN", "GLIDE", "DRIVE"};
		uint8_t before[Mini::kRecordBytes], after[Mini::kRecordBytes];
		e.save(before);
		for (int control = 0; control < 8; control++) {
			const int id = Mini::kLiveControls[control];
			CHECK(std::strcmp(e.controlInfo(control).name, names[control]) == 0);
			CHECK(std::strlen(e.controlInfo(control).name) <= 8);
			e.setControl(control, e.patchPosition(control));
			CHECK(e.playing(id) == e.param(id)); // the record's own value, exactly
			e.setControl(control, 0x7FFFFFFF);
			CHECK(e.playing(id) == 127);
			CHECK(e.param(id) == Mini::kPreset[0].pots[id]);
			e.setControl(control, static_cast<int32_t>(0x80000000u));
			CHECK(e.playing(id) == 0);
		}
		e.save(after);
		CHECK(std::memcmp(before, after, sizeof before) == 0);
		e.setParam(Mini::kCutoff, 10); // the record moves under a control that plays on
		CHECK(e.param(Mini::kCutoff) == 10 && e.playing(Mini::kCutoff) == 0);
		CHECK(std::strcmp(e.controlInfo(8).name, "") == 0);
		char text[16];
		const auto shown = [&](int control, int32_t position) {
			e.controlText(control, position, text);
			return std::string(text);
		};
		const int32_t bottom = static_cast<int32_t>(0x80000000u), top = 0x7FFFFFFF;
		CHECK(shown(0, bottom) == "16 Hz" && shown(0, top) == "16.7 kHz");
		CHECK(shown(1, top) == "100 %" && shown(1, 0) == "50 %");
		CHECK(shown(3, bottom) == "1 ms" && shown(3, top).find(" s") != std::string::npos);
		CHECK(shown(4, bottom) == "5 ms" && shown(4, top) == "10.2 s");
		CHECK(shown(6, bottom) == "OFF" && shown(6, top) == "4.09 s");
		CHECK(shown(8, 0) == "");
		// a control is heard: the cutoff control at the bottom closes the first preset
		Mini open, closed;
		closed.setControl(0, bottom);
		open.setControl(0, top);
		open.noteOn(45, 100);
		closed.noteOn(45, 100);
		CHECK(brightness(render(open, 8000), 100, 8000) > 3 * brightness(render(closed, 8000), 100, 8000));
	}
	{ // every preset sounds and no two are the same; what each puts out
		std::vector<std::vector<float>> heard;
		for (int preset = 0; preset < Mini::kPresets; preset++) {
			Mini e;
			e.loadPreset(preset);
			const int note = preset < 4 ? 33 : 69;
			e.noteOn(note, 100);
			auto x = render(e, kRate);
			e.noteOff(note);
			std::printf("%-12s note %d: peak %.1f dBFS, rms %.1f dBFS, brightness %.3f\n", Mini::kPreset[preset].name,
			            note, 20 * std::log10(peak(x)), 20 * std::log10(rms(x, 0, kRate)), brightness(x, 4000, kRate));
			CHECK(peak(x) > 0.002);
			e.loadPreset(preset);
			e.noteOn(45, 100);
			heard.push_back(render(e, 8000));
			for (size_t earlier = 0; earlier + 1 < heard.size(); earlier++) {
				CHECK(heard[earlier] != heard.back());
			}
		}
	}
}

int main() {
	pitchTests();
	noteTests();
	filterTests();
	stabilityTests();
	seamTests();
	aliasTests();
	idleTests();
	std::printf(failures == 0 ? "mini: all tests pass\n" : "mini: %d FAILED\n", failures);
	return failures == 0 ? 0 : 1;
}
