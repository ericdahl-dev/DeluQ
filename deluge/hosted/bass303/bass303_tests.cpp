/* SPDX-License-Identifier: GPL-3.0-or-later */
// The 303 voice through hosted::Engine only. No firmware and no test framework: run.sh builds it with g++.
#include "bass303_hosted.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using hosted::Bass303;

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

static void open(Bass303& e) { // a plain, open sound for pitch measurements
	e.setParam(Bass303::kCutoff, 110);
	e.setParam(Bass303::kResonance, 0);
	e.setParam(Bass303::kEnvMod, 0);
}

int main() {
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
		e.setParam(Bass303::kTune, 0); // 100 cents down: 103.83 Hz
		e.noteOn(45, 80);
		auto x = render(e, kRate);
		CHECK(std::fabs(pitchHz(x, 8000, 16000) - 103.83) < 0.3);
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
		render(e, kRate / 2);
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
		const int values[Bass303::kParamCount] = {11, 22, 33, 44, 55, 1, 77};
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
		CHECK(!b.load(std::span<const uint8_t>(record, bytes - 1)));
		CHECK(b.param(Bass303::kCutoff) == 11);
	}
	{ // limits: values clamp, ids out of range do nothing
		Bass303 e;
		CHECK(e.paramCount() == 7);
		for (int id = 0; id < e.paramCount(); id++) {
			e.setParam(id, 9999);
			CHECK(e.param(id) == (id == Bass303::kWave ? 1 : 127));
			e.setParam(id, -9999);
			CHECK(e.param(id) == 0);
		}
		e.setParam(-1, 5);
		e.setParam(7, 5);
		CHECK(e.param(7) == 0 && e.param(-1) == 0);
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
				CHECK(peak > 0.001 && peak < 0.25);
			}
		}
	}
	std::printf(failures == 0 ? "bass303: all passed\n" : "bass303: %d FAILED\n", failures);
	return failures == 0 ? 0 : 1;
}
