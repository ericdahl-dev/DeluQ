/* SPDX-License-Identifier: GPL-3.0-or-later */
// The 303 voice through hosted::Engine only. No firmware and no test framework: run.sh builds it with g++.
#include "bass303_hosted.h"
#include "open303_hosted.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using hosted::Bass303;
using hosted::Open303;

// What differs between the two voices and is not a fault of either.
template <class E> struct Facts;
template <> struct Facts<Bass303> {
	static constexpr double kTuneZeroA2 = 103.83; // 100 cents down
	static constexpr bool kBends = true, kAccentBuilds = false;
	static int max(int id) { return id == Bass303::kWave ? 1 : 127; }
};
template <> struct Facts<Open303> {
	static constexpr double kTuneZeroA2 = 100.0; // A4 = 400 Hz
	static constexpr bool kBends = true, kAccentBuilds = true;
	static int max(int id) { return Open303::paramMax(id); }
};

static int failures = 0;
#define CHECK(what)                                                                                                    \
	do {                                                                                                               \
		if (!(what)) {                                                                                                 \
			std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #what);                                                 \
			failures++;                                                                                                \
		}                                                                                                              \
	} while (0)

static constexpr int kRate = 44100;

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

// Brightness: the level of the sample-to-sample difference against the level itself.
static double brightness(const std::vector<float>& x, int from, int to) {
	std::vector<float> d(x.size(), 0.0f);
	for (int i = from + 1; i < to; i++) {
		d[static_cast<size_t>(i)] = x[static_cast<size_t>(i)] - x[static_cast<size_t>(i - 1)];
	}
	return rms(d, from, to) / rms(x, from, to);
}

// The pitch in Hz from the best autocorrelation lag (with a parabola through its neighbors).
static double pitchHz(const std::vector<float>& x, int from, int length) {
	double best = -1e30;
	int bestLag = 0;
	std::vector<double> r(1001, 0.0);
	for (int lag = 40; lag <= 1000; lag++) {
		double sum = 0;
		for (int i = from; i < from + length; i++) {
			sum += static_cast<double>(x[static_cast<size_t>(i)]) * x[static_cast<size_t>(i + lag)];
		}
		r[static_cast<size_t>(lag)] = sum;
	}
	// the first strong peak, so an octave below is not taken for the pitch
	double top = -1e30;
	for (int lag = 40; lag <= 1000; lag++) {
		top = r[static_cast<size_t>(lag)] > top ? r[static_cast<size_t>(lag)] : top;
	}
	for (int lag = 41; lag < 1000; lag++) {
		const double v = r[static_cast<size_t>(lag)];
		if (v > 0.9 * top && v >= r[static_cast<size_t>(lag - 1)] && v >= r[static_cast<size_t>(lag + 1)]) {
			best = v;
			bestLag = lag;
			break;
		}
	}
	(void)best;
	const double a = r[static_cast<size_t>(bestLag - 1)], b = r[static_cast<size_t>(bestLag)],
	             c = r[static_cast<size_t>(bestLag + 1)];
	const double shift = 0.5 * (a - c) / (a - 2 * b + c);
	return kRate / (bestLag + shift);
}

template <class E> static void open(E& e) { // a plain, open sound for pitch measurements
	e.setParam(Bass303::kCutoff, 110);
	e.setParam(Bass303::kResonance, 0);
	e.setParam(Bass303::kEnvMod, 0);
}

template <class Bass303> static void suite(const char* name) {
	const int before = failures;
	using F = Facts<Bass303>;
	{ // pitch: A2 is 110 Hz, saw and square; tuning moves it
		for (int wave = 0; wave < 2; wave++) {
			Bass303 e;
			open(e);
			e.setParam(Bass303::kWave, wave);
			e.noteOn(45, 80);
			auto x = render(e, kRate);
			const double hz = pitchHz(x, 8000, 16000);
			CHECK(std::fabs(hz - 110.0) < 0.3);
		}
		Bass303 e;
		open(e);
		e.setParam(Bass303::kTune, 0); // the pot at its lowest
		e.noteOn(45, 80);
		auto x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 8000, 16000) - F::kTuneZeroA2) < 0.3);
	}
	{ // slide: an overlapping note glides (between the two pitches at 10 ms, there by 150 ms); a note after a
	  // release jumps
		Bass303 e;
		open(e);
		e.noteOn(45, 80);
		render(e, 8000);
		e.noteOn(57, 80);
		auto x = render(e, kRate);
		const double early = pitchHz(x, 441, 2000);
		CHECK(early > 120.0 && early < 210.0);
		CHECK(std::fabs(pitchHz(x, 6615, 8000) - 220.0) < 1.0);
		e.noteOff(57); // 45 is still held: back down, sliding
		x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 8000, 8000) - 110.0) < 0.5);
		e.noteOff(45);
		render(e, 2000);
		e.noteOn(57, 80);
		x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 100, 3000) - 220.0) < 1.5);
	}
	{ // accent: velocity 100 and up is louder and brighter; 99 is not accented
		auto play = [](int velocity) {
			Bass303 e;
			e.setParam(Bass303::kAccent, 127);
			e.noteOn(40, velocity);
			return render(e, 8000);
		};
		const auto soft = play(99), softer = play(1), hard = play(100), harder = play(127);
		CHECK(soft == softer);
		CHECK(hard == harder);
		CHECK(rms(hard, 0, 4000) > 1.3 * rms(soft, 0, 4000));
		CHECK(brightness(hard, 0, 2000) > 1.2 * brightness(soft, 0, 2000)); // the first 45 ms: the accent's decay is short
	}
	{ // decay: a short decay has closed the filter by 300 ms, a long one has not; envelope amount opens it
		auto play = [](int decay, int envMod) {
			Bass303 e;
			e.setParam(Bass303::kDecay, decay);
			e.setParam(Bass303::kEnvMod, envMod);
			e.setParam(Bass303::kResonance, 0);
			e.noteOn(40, 80);
			return render(e, kRate);
		};
		const auto shortDecay = play(0, 100), longDecay = play(127, 100), noEnv = play(0, 0);
		CHECK(brightness(longDecay, 13000, 17000) > 1.5 * brightness(shortDecay, 13000, 17000));
		CHECK(brightness(shortDecay, 0, 2000) > 1.5 * brightness(noEnv, 0, 2000));
		CHECK(brightness(shortDecay, 0, 2000) > 1.5 * brightness(shortDecay, 30000, 34000));
	}
	{ // block size: the same notes at the same times give the same samples, however the time is cut
		auto play = [](int block) {
			Bass303 e;
			e.setParam(Bass303::kResonance, 120);
			std::vector<float> all;
			auto add = [&](int frames) {
				auto x = render(e, frames, block);
				all.insert(all.end(), x.begin(), x.end());
			};
			e.noteOn(36, 127);
			add(5003);
			e.noteOn(48, 80);
			add(2501);
			e.noteOff(36);
			e.setParam(Bass303::kCutoff, 90);
			add(2999);
			e.noteOff(48);
			add(30000);
			e.noteOn(43, 60);
			add(4001);
			return all;
		};
		const auto ref = play(1);
		CHECK(play(7) == ref);
		CHECK(play(64) == ref);
		CHECK(play(128) == ref);
		CHECK(play(100000) == ref);
	}
	{ // silence: nothing before a note; after a release the tail ends and render adds nothing
		Bass303 e;
		CHECK(!e.sounding());
		CHECK(rms(render(e, 1000), 0, 1000) == 0.0);
		e.noteOn(40, 127);
		CHECK(e.sounding());
		CHECK(rms(render(e, 4000), 0, 4000) > 0.001);
		e.noteOff(40);
		CHECK(e.sounding()); // the release is still out
		render(e, 2 * kRate); // an accented release in Open303 is 50 ms a time constant: 0.7 s to -120 dB
		CHECK(!e.sounding());
		CHECK(rms(render(e, 1000), 0, 1000) == 0.0);
		e.noteOn(40, 127);
		render(e, 1000);
		e.allSoundOff();
		CHECK(!e.sounding());
		CHECK(rms(render(e, 1000), 0, 1000) == 0.0);
		e.noteOn(128, 100); // not notes
		e.noteOn(40, 0);
		e.noteOn(-1, 100);
		CHECK(!e.sounding());
	}
	{ // the record: save and load give the sound back; a bad record changes nothing
		Bass303 a, b;
		int values[Bass303::kParamCount];
		for (int id = 0; id < Bass303::kParamCount; id++) {
			values[id] = (11 + 17 * id) % (F::max(id) + 1);
		}
		for (int id = 0; id < Bass303::kParamCount; id++) {
			a.setParam(id, values[id]);
		}
		uint8_t record[64];
		CHECK(a.maxRecordBytes() <= sizeof(record));
		const size_t bytes = a.save(record);
		CHECK(bytes == a.maxRecordBytes());
		CHECK(a.save(std::span<uint8_t>(record, bytes - 1)) == 0);
		b.noteOn(40, 100);
		CHECK(b.load(std::span<const uint8_t>(record, bytes)));
		for (int id = 0; id < Bass303::kParamCount; id++) {
			CHECK(b.param(id) == values[id]);
		}
		render(b, kRate / 2); // a good load released the note
		CHECK(!b.sounding());
		b.allSoundOff(); // b played before: both from cold
		a.noteOn(40, 100);
		b.noteOn(40, 100);
		CHECK(render(a, 4000) == render(b, 4000));
		uint8_t bad[64];
		for (size_t i = 0; i < bytes; i++) {
			bad[i] = record[i];
		}
		bad[0] = 'X';
		CHECK(!b.load(std::span<const uint8_t>(bad, bytes)));
		bad[0] = 'B';
		bad[5] = 200; // a value over the limit
		CHECK(!b.load(std::span<const uint8_t>(bad, bytes)));
		bad[5] = record[5];
		bad[5 + Bass303::kWave] = 2;
		CHECK(!b.load(std::span<const uint8_t>(bad, bytes)));
		CHECK(!b.load(std::span<const uint8_t>(record, bytes - 1)));
		CHECK(b.param(Bass303::kCutoff) == 11);
	}
	{ // limits: values clamp, ids out of range do nothing
		Bass303 e;
		CHECK(e.paramCount() == Bass303::kParamCount);
		for (int id = 0; id < e.paramCount(); id++) {
			e.setParam(id, 9999);
			CHECK(e.param(id) == F::max(id));
			e.setParam(id, -9999);
			CHECK(e.param(id) == 0);
		}
		e.setParam(-1, 5);
		e.setParam(Bass303::kParamCount, 5);
		CHECK(e.param(Bass303::kParamCount) == 0 && e.param(-1) == 0);
		CHECK(e.voiceLimit() == 1);
	}
	{ // full resonance, everything open, both waves, low and high notes: finite, and under 0 dBFS with room
		for (int wave = 0; wave < 2; wave++) {
			for (int cutoff = 0; cutoff <= 127; cutoff += 127) {
				Bass303 e;
				e.setParam(Bass303::kCutoff, cutoff);
				e.setParam(Bass303::kResonance, 127);
				e.setParam(Bass303::kEnvMod, 127);
				e.setParam(Bass303::kAccent, 127);
				e.setParam(Bass303::kDecay, 127);
				e.setParam(Bass303::kWave, wave);
				double peak = 0;
				const int notes[] = {0, 24, 36, 60, 96, 127};
				for (int note : notes) {
					e.noteOn(note, 127);
					e.pitchBend(8191);
					for (float v : render(e, kRate)) {
						CHECK(std::isfinite(v));
						peak = std::fabs(v) > peak ? std::fabs(v) : peak;
					}
					e.noteOff(note);
					render(e, 3000);
				}
				std::printf("  full resonance, wave %d, cutoff %d: peak %.3f of full scale\n", wave, cutoff, peak);
				CHECK(peak > 0.001 && peak < 0.25);
			}
		}
	}
	if (F::kBends) { // bend: 2 semitones at the ends, on a held note and on the next one; the center gives the note back
		Bass303 e;
		open(e);
		e.noteOn(45, 80);
		render(e, 4000);
		e.pitchBend(8191);
		auto x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 2000, 16000) - 123.47) < 0.4);
		e.pitchBend(-8192);
		x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 2000, 16000) - 98.0) < 0.4);
		e.noteOff(45);
		render(e, 4000);
		e.noteOn(45, 80); // a new note starts bent
		x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 2000, 16000) - 98.0) < 0.4);
		e.pitchBend(0);
		x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 2000, 16000) - 110.0) < 0.3);
		e.pitchBend(99999); // clamped
		x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 2000, 16000) - 123.47) < 0.4);
	}
	if (F::kAccentBuilds) {
		// The accent builds up: the third accented 16th in a row opens the filter further than the first (the
		// 303's accent capacitor has not drained). And it works with the resonance: at full resonance an accent
		// adds more brightness than at none.
		auto run = [](int resonance, int velocity, int count) {
			Bass303 e;
			e.setParam(Bass303::kResonance, resonance);
			e.setParam(Bass303::kAccent, 127);
			std::vector<float> last;
			for (int n = 0; n < count; n++) {
				e.noteOn(40, velocity);
				last = render(e, 2800);
				e.noteOff(40);
				auto gap = render(e, 2288);
				last.insert(last.end(), gap.begin(), gap.end());
			}
			return last;
		};
		const double first = brightness(run(100, 127, 1), 0, 2800), third = brightness(run(100, 127, 3), 0, 2800);
		std::printf("  accent build-up: brightness of accent 1 %.4f, accent 3 %.4f\n", first, third);
		CHECK(third > 1.05 * first);
		const double dry = brightness(run(0, 127, 1), 0, 2800) / brightness(run(0, 80, 1), 0, 2800);
		const double wet = brightness(run(127, 127, 1), 0, 2800) / brightness(run(127, 80, 1), 0, 2800);
		std::printf("  accent against plain, brightness ratio: resonance 0 %.3f, resonance 127 %.3f\n", dry, wet);
		CHECK(wet > 1.1 * dry);
	}
	std::printf("%s: %s\n", name, failures == before ? "passed" : "FAILED");
}

// The pots only the port has: drive, slide time, accent decay. And the Push's eight.
static void open303Controls() {
	const int before = failures;
	using E = Open303;
	auto peakOf = [](const std::vector<float>& x) {
		double peak = 0;
		for (float v : x) {
			CHECK(std::isfinite(v));
			peak = std::fabs(v) > peak ? std::fabs(v) : peak;
		}
		return peak;
	};
	{ // drive: both types change the sound, stay finite and stay in range, at any
	  // drive and at full resonance
		auto play = [](int type, int drive, int resonance) {
			E e;
			e.setParam(E::kDriveType, type);
			e.setParam(E::kDrive, drive);
			e.setParam(E::kResonance, resonance);
			e.noteOn(40, 127);
			auto x = render(e, kRate / 2);
			e.noteOff(40);
			auto tail = render(e, kRate / 2);
			x.insert(x.end(), tail.begin(), tail.end());
			return x;
		};
		const auto clean = play(BASS303_DRV_SOFT, 0, 64);
		CHECK(play(BASS303_DRV_RAT, 0, 64) == clean); // drive 0 is a bypass, whatever the type
		for (int type = BASS303_DRV_SOFT; type <= BASS303_DRV_RAT; type++) {
			const auto half = play(type, 64, 64), full = play(type, 127, 64), worst = play(type, 127, 127);
			std::printf("  drive type %d: brightness clean %.3f, at 64 %.3f, at 127 %.3f; peak clean %.3f, at 127 %.3f, "
			            "at 127 with full resonance %.3f\n",
			            type, brightness(clean, 0, 8000), brightness(half, 0, 8000), brightness(full, 0, 8000),
			            peakOf(clean), peakOf(full), peakOf(worst));
			CHECK(half != clean && full != half);
			// audible: the driven note is far from the clean one, sample by sample, and squashed (peak over level)
			std::vector<float> apart(8000);
			for (size_t i = 0; i < apart.size(); i++) {
				apart[i] = full[i] - clean[i];
			}
			const double crestClean = peakOf(clean) / rms(clean, 0, 8000), crestFull = peakOf(full) / rms(full, 0, 8000);
			std::printf("    apart from clean %.2f of its level; peak over level: clean %.2f, driven %.2f\n",
			            rms(apart, 0, 8000) / rms(clean, 0, 8000), crestClean, crestFull);
			CHECK(rms(apart, 0, 8000) > 0.3 * rms(clean, 0, 8000));
			CHECK(crestFull < 0.9 * crestClean);
			CHECK(peakOf(full) < 4 * peakOf(clean) && peakOf(full) > 0.25 * peakOf(clean)); // the makeup gain holds
			CHECK(peakOf(worst) < 0.25);
		}
	}
	{ // slide time: 30 ms into a slide of an octave, a short time is there and a long one is not; both arrive
		auto play = [](int slideTime) {
			E e;
			open(e);
			e.setParam(E::kSlideTime, slideTime);
			e.noteOn(45, 80);
			render(e, 8000);
			e.noteOn(57, 80);
			return render(e, 2 * kRate);
		};
		const auto fast = play(0), stock = play(21), slow = play(127);
		const double fastHz = pitchHz(fast, 1323, 2000), stockHz = pitchHz(stock, 1323, 2000),
		             slowHz = pitchHz(slow, 1323, 2000);
		std::printf("  slide of an octave, 30 to 75 ms in: pot 0 %.1f Hz, pot 21 %.1f Hz, pot 127 %.1f Hz\n", fastHz,
		            stockHz, slowHz);
		CHECK(std::fabs(fastHz - 220.0) < 1.0);
		CHECK(stockHz > slowHz + 10.0 && stockHz <= 221.0);
		CHECK(slowHz > 110.0 && slowHz < 175.0);
		CHECK(std::fabs(pitchHz(slow, 60000, 8000) - 220.0) < 1.0);
	}
	{ // accent decay: only accented notes hear it; a long one keeps the filter open at 250 ms
		auto play = [](int accentDecay, int velocity) {
			E e;
			e.setParam(E::kResonance, 0);
			e.setParam(E::kEnvMod, 100);
			e.setParam(E::kAccentDecay, accentDecay);
			e.noteOn(40, velocity);
			return render(e, kRate);
		};
		const auto shortDecay = play(0, 127), longDecay = play(127, 127);
		std::printf("  accent decay, brightness 250 to 340 ms in: pot 0 %.4f, pot 127 %.4f\n",
		            brightness(shortDecay, 11000, 15000), brightness(longDecay, 11000, 15000));
		CHECK(brightness(longDecay, 11000, 15000) > 1.5 * brightness(shortDecay, 11000, 15000));
		CHECK(play(0, 80) == play(127, 80));
		peakOf(shortDecay);
		peakOf(longDecay);
	}
	{ // the Push's eight: cutoff, resonance, envelope amount, decay, accent, drive, slide time, waveform
		const int want[8] = {E::kCutoff, E::kResonance, E::kEnvMod, E::kDecay,
		                     E::kAccent, E::kDrive,     E::kSlideTime, E::kWave};
		for (int i = 0; i < 8; i++) {
			CHECK(E::kLiveControls[i] == want[i]);
		}
	}
	std::printf("open303's own controls: %s\n", failures == before ? "passed" : "FAILED");
}

int main() {
	suite<Bass303>("bass303 (DeluQ's own)");
	suite<Open303>("open303 (fm1-x0x's port)");
	open303Controls();
	return failures == 0 ? 0 : 1;
}
