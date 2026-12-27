/* SPDX-License-Identifier: GPL-3.0-or-later */
// HAZE's sound and its part of the audio routine, with no firmware and no test framework: run.sh builds it with g++. The
// suites in CI run it too, as a function (HAZE_TESTS_IN_A_SUITE, deluge/tests/unit/parameters/haze_texture_tests.cpp).
#include "haze/haze.h"
#include "haze/haze_texture.h"
#include "hosted_slot.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

using namespace hosted::haze;
using hazelib::FloatFrame;

// Every allocation of the program is counted, so a test can say that a stretch of calls made none.
static long allocations = 0;
#ifndef HAZE_TESTS_IN_A_SUITE // which has its own of these
void* operator new(std::size_t size) {
	allocations++;
	void* p = std::malloc(size);
	if (p == nullptr) {
		std::abort();
	}
	return p;
}
void* operator new(std::size_t size, std::nothrow_t const&) noexcept {
	allocations++;
	return std::malloc(size);
}
void operator delete(void* p) noexcept {
	allocations++;
	std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
	allocations++;
	std::free(p);
}
#endif

static int failures = 0;
#define CHECK(what)                                                                                                    \
	do {                                                                                                               \
		if (!(what)) {                                                                                                 \
			std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #what);                                                 \
			failures++;                                                                                                \
		}                                                                                                              \
	} while (0)
static void near(double got, double want, double by, int line) {
	if (!(std::fabs(got - want) <= by)) {
		std::printf("FAIL %s:%d got %.6g, want %.6g within %.3g\n", __FILE__, line, got, want, by);
		failures++;
	}
}
#define NEAR(got, want, by) near(got, want, by, __LINE__)

static constexpr double kPi = 3.14159265358979323846;
static constexpr double kAt126 = 44100 * 60.0 / 126 / 4; // a sixteenth: 5250 samples

using Audio = std::vector<FloatFrame>;

/// A pluck every 0.21 s, each of another pitch: no second of it is like another.
static Audio plucks(size_t frames, uint32_t seed = 1) {
	Audio x(frames);
	double phase = 0;
	double hertz = 0;
	for (size_t i = 0; i < frames; i++) {
		size_t const at = i % 9261;
		if (at == 0) {
			seed = seed * 1103515245u + 12345u;
			hertz = 110 * std::pow(2.0, (seed >> 16) % 24 / 12.0);
		}
		phase += hertz / 44100;
		float const v = static_cast<float>(0.5 * std::exp(-double(at) / 3000) * std::sin(2 * kPi * phase));
		x[i] = {v, 0.7f * v};
	}
	return x;
}
static Audio silence(size_t frames) {
	return Audio(frames, FloatFrame{0, 0});
}

static Settings settingsOf(Mode mode) {
	Settings s;
	s.mode = mode;
	return s;
}
/// DELAY with nothing on the echo but the delay.
static Settings bareDelay(int time, int loop) {
	Settings s = settingsOf(Mode::delay);
	s.set(Mode::delay, Control::position, time);
	s.set(Mode::delay, Control::size, loop);
	s.set(Mode::delay, Control::feedback, 0);
	s.set(Mode::delay, Control::reverb, 0);
	return s;
}

static Audio play(Texture& t, Audio const& in, size_t block = 32) {
	Audio out(in.size());
	for (size_t at = 0; at < in.size(); at += block) {
		t.render(&in[at], &out[at], std::min(block, in.size() - at));
	}
	return out;
}
static double rms(Audio const& x, size_t from, size_t to) {
	double sum = 0;
	for (size_t i = from; i < to; i++) {
		sum += double(x[i].l) * x[i].l + double(x[i].r) * x[i].r;
	}
	return std::sqrt(sum / double(2 * (to - from)));
}
/// The largest step from one sample to the next, twice over: a click is a corner no sound here has.
static double corner(Audio const& x, size_t from, size_t to) {
	double most = 0;
	for (size_t i = std::max<size_t>(from, 2); i < to; i++) {
		most = std::max({most, std::fabs(double(x[i].l) - 2.0 * x[i - 1].l + x[i - 2].l),
		                 std::fabs(double(x[i].r) - 2.0 * x[i - 1].r + x[i - 2].r)});
	}
	return most;
}
static uint64_t hashOf(Audio const& x, uint64_t h = 1469598103934665603ULL) {
	for (FloatFrame const& f : x) {
		for (float const v : {f.l, f.r}) {
			int32_t const whole = static_cast<int32_t>(v * 8388608.0f);
			for (int b = 0; b < 4; b++) {
				h = (h ^ ((static_cast<uint32_t>(whole) >> (8 * b)) & 255)) * 1099511628211ULL;
			}
		}
	}
	return h;
}

/// The worked examples of the design, section 10.
static void values() {
	Settings s;
	NEAR(grainSize(s) / 44.1, 171, 0.6);
	NEAR(grainPosition(s) / 44.1, 102, 0.6);
	s.set(Mode::granular, Control::size, 0);
	NEAR(grainSize(s) / 44.1, 32, 0.1);
	s.set(Mode::granular, Control::position, 100);
	s.set(Mode::granular, Control::pitch, -24);
	NEAR(grainPosition(s) / 44.1, 982, 0.6);
	s.set(Mode::granular, Control::pitch, 0);
	s.set(Mode::granular, Control::size, 100);
	NEAR(grainSize(s) / 44.1, 338, 0.5);
	NEAR(grainPosition(s) / 44.1, 346, 0.6);
	s.set(Mode::granular, Control::pitch, 12);
	NEAR(grainSize(s) / 44.1, 128, 0.5);

	auto const sixteenthAt = [](double bpm) { return 44100 * 60 / bpm / 4; };
	auto const plays = [&](char const* chosen, double bpm) {
		int i = 0;
		while (std::strcmp(kTimes[size_t(i)].name, chosen) != 0) {
			i++;
		}
		int const p = timeThatPlays(i, sixteenthAt(bpm));
		return std::string(p == kAll ? "MAX" : p < 0 ? "MIN" : kTimes[size_t(p)].name);
	};
	CHECK(plays("1/2", 126) == "1/2");
	CHECK(plays("1/2", 119) == "1/2");
	CHECK(plays("1/2", 118) == "1/4");
	CHECK(plays("1/2", 100) == "1/4");
	CHECK(plays("1/4.", 89) == "1/4.");
	CHECK(plays("1/4.", 60) == "1/8.");
	CHECK(plays("1/4", 60) == "1/4");
	CHECK(plays("1/4", 58) == "1/8");
	CHECK(plays("1/16.", 20) == "1/16T");
	CHECK(plays("1/32", 7) == "MAX");
	CHECK(plays("1/2", 7) == "MAX");
	CHECK(timesThatFit(sixteenthAt(126)) == 12);
	CHECK(timesThatFit(sixteenthAt(100)) == 11);
	CHECK(timesThatFit(sixteenthAt(600)) == 10); // Even 1/16T is shorter than the echo path
	CHECK(plays("1/32", 600) == "1/16");
	Settings const shortest = bareDelay(0, 0);
	Sound const fast = soundOf(shortest, sixteenthAt(600), 0);
	NEAR(fast.loop.delay, 1103 - 745, 0);
	NEAR(fast.loop.loop_duration, 551.25, 0); // LOOP has room for 1/32 here
	NEAR(soundOf(shortest, sixteenthAt(2000), 0).loop.loop_duration, 220.5, 1e-6); // 1/16T
	CHECK(timesThatFit(sixteenthAt(10000)) == 0);
	CHECK(plays("1/32", 10000) == "MIN");
	NEAR(soundOf(shortest, sixteenthAt(10000), 0).loop.delay, 0, 0);
	CHECK(mostStepsBack(5, kAt126) == 6);
	CHECK(mostStepsBack(8, kAt126) == 4);
	CHECK(mostStepsBack(11, kAt126) == 0);
	NEAR(toneLowpass(0), 31, 0.5);
	NEAR(toneLowpass(50), 16000, 1);
	NEAR(toneHighpass(100), 8000, 1);
	CHECK(returnDecibels(1) == -48 && returnDecibels(49) == 0 && returnDecibels(55) == 6);

	s.set(Mode::delay, Control::position, 99);
	CHECK(s.get(Mode::delay, Control::position) == 11);
	s.set(Mode::delay, Control::pitch, -99);
	CHECK(s.get(Mode::delay, Control::pitch) == -24);
	NEAR(sendGain(128), 1, 0);
	NEAR(sendGain(64), 0.25, 0);
}

/// What is heard doesn't depend on how the audio routine cuts its time.
static void anyCut() {
	for (Mode const mode : {Mode::granular, Mode::delay}) {
		Audio const in = plucks(2 * 44100);
		std::vector<uint64_t> hashes;
		for (int way = 0; way < 4; way++) {
			auto t = std::make_unique<Texture>();
			Settings s = settingsOf(mode);
			t->set(soundOf(s, kAt126, 0));
			Audio out(in.size());
			size_t at = 0;
			uint32_t random = 7;
			while (at < in.size()) {
				random = random * 1103515245u + 12345u;
				size_t n = way == 0 ? 128 : way == 1 ? 32 : way == 2 ? 1 : 1 + (random >> 16) % 128;
				for (size_t const event : {size_t(52800), size_t(70400)}) { // whole steps: settings are looked at there
					if (at < event) {
						n = std::min(n, event - at);
					}
				}
				n = std::min(n, in.size() - at);
				if (at == 52800) {
					t->freeze(true);
				}
				if (at == 70400) {
					t->freeze(false);
					s.set(mode, Control::reverb, 90);
					t->set(soundOf(s, kAt126, 0));
				}
				t->render(&in[at], &out[at], n);
				at += n;
			}
			hashes.push_back(hashOf(out));
			CHECK(rms(out, 44100, 88200) > 0.01);
		}
		for (uint64_t const h : hashes) {
			CHECK(h == hashes[0]);
		}
	}
}

/// An echo is its note value behind, to the sample, and so is each of its repeats.
static void echoesInTime() {
	Settings s = bareDelay(7, 8); // 1/8.
	s.set(Mode::delay, Control::feedback, 80);
	auto t = std::make_unique<Texture>();
	t->set(soundOf(s, kAt126, 0));
	Audio in = silence(2 * 44100);
	in[1000] = {0.8f, 0.8f};
	Audio const out = play(*t, in);
	for (int repeat = 1; repeat <= 3; repeat++) {
		size_t const want = 1000 + size_t(repeat) * 15750;
		size_t loudest = want - 2000;
		for (size_t i = want - 2000; i < want + 2000; i++) {
			if (std::fabs(out[i].l) > std::fabs(out[loudest].l)) {
				loudest = i;
			}
		}
		NEAR(double(loudest), double(want), repeat); // the filters' own part of a sample each time round
	}
	CHECK(rms(out, 0, 16000) < 1e-6); // and nothing before it
}

/// A turn of TIME glides, and gets there.
static void timeGetsThere() {
	Settings s = bareDelay(5, 8);
	auto t = std::make_unique<Texture>();
	t->set(soundOf(s, kAt126, 0));
	play(*t, silence(4410));
	s.set(Mode::delay, Control::position, 7);
	t->set(soundOf(s, kAt126, 0));
	play(*t, silence(8 * 44100));
	Audio in = silence(20000);
	in[100] = {0.8f, 0.8f};
	Audio const out = play(*t, in);
	size_t loudest = 0;
	for (size_t i = 0; i < out.size(); i++) {
		if (std::fabs(out[i].l) > std::fabs(out[loudest].l)) {
			loudest = i;
		}
	}
	NEAR(double(loudest), 100 + 15750, 1);
}

/// FREEZE holds what was sent: from then on nothing that is sent is heard.
static void freezeHolds() {
	for (Mode const mode : {Mode::granular, Mode::delay}) {
		uint64_t first = 0;
		for (int with = 0; with < 2; with++) {
			auto t = std::make_unique<Texture>();
			Settings s = settingsOf(mode);
			t->set(soundOf(s, kAt126, 0));
			play(*t, plucks(2 * 44100));
			t->freeze(true);
			// The feedback's last step is still on its way in
			play(*t, silence(44));
			Audio const out = play(*t, with != 0 ? plucks(6 * 44100, 99) : silence(6 * 44100));
			CHECK(rms(out, 5 * 44100, 6 * 44100) > 0.01); // and it goes on
			if (with == 0) {
				first = hashOf(out);
			}
			else {
				CHECK(hashOf(out) == first);
			}
		}
	}
}

/// It takes effect with the sample it is asked at: a delay's loop is heard at once.
static void freezeAtOnce() {
	Settings s = bareDelay(11, 5); // the echo of what goes in is a half note away
	auto t = std::make_unique<Texture>();
	t->set(soundOf(s, kAt126, 0));
	Audio in = silence(44100);
	for (size_t i = 44100 - 10500; i < 44100; i++) { // sound in the last 1/8 alone
		float const v = 0.5f * static_cast<float>(std::sin(2 * kPi * 441 * double(i) / 44100));
		in[i] = {v, v};
	}
	Audio const before = play(*t, in);
	CHECK(rms(before, 40000, 44100) < 1e-6);
	t->freeze(true);
	Audio const after = play(*t, silence(4410));
	size_t heard = 0;
	while (heard < after.size() && std::fabs(after[heard].l) < 0.05f) {
		heard++;
	}
	CHECK(heard < 1000); // the shifter's 16 ms and the crossfade
}

/// A loop is as long as LOOP to the sample, over a hundred rounds, at a tempo where it ends between two samples.
static void loopsToTheSample() {
	double const sixteenth = 44100 * 60 / 127.3 / 4;
	for (int pitch : {0, 7}) {
		Settings s = bareDelay(5, 5); // 1/8
		s.set(Mode::delay, Control::pitch, pitch);
		auto t = std::make_unique<Texture>();
		t->set(soundOf(s, sixteenth, 0));
		play(*t, plucks(2 * 44100));
		t->freeze(true);
		Audio const out = play(*t, silence(size_t(102 * 2 * sixteenth)));
		// The first round against the hundredth after it
		double best = -1;
		int bestAt = 0;
		int const later = int(std::lround(100 * 2 * sixteenth));
		if (pitch == 0) {
			for (int off = -20; off <= 20; off++) {
				double sum = 0, a = 0, b = 0;
				for (int i = 2000; i < 9000; i++) {
					double const x = out[size_t(i)].l;
					double const y = out[size_t(i + later + off)].l;
					sum += x * y;
					a += x * x;
					b += y * y;
				}
				double const alike = sum / std::sqrt(a * b + 1e-30);
				if (alike > best) {
					best = alike;
					bestAt = off;
				}
			}
			CHECK(std::abs(bestAt) <= 1);
			CHECK(best > 0.98);
		}
		else {
			CHECK(rms(out, size_t(later), size_t(later) + 9000) > 0.02);
		}
	}
}

/// A step back is a sixteenth older; it is heard from the loop's end, and one with no room is the furthest there is.
static void stepsBack() {
	Settings s = bareDelay(5, 2); // LOOP 1/16
	auto t = std::make_unique<Texture>();
	t->set(soundOf(s, kAt126, 0));
	Audio in = silence(44100);
	for (int k = 0; k < 8; k++) { // each sixteenth a level of its own, the newest the loudest
		for (size_t i = 0; i < 5250; i++) {
			float const v =
			    0.1f * static_cast<float>(8 - k) * static_cast<float>(std::sin(2 * kPi * 440 * double(i) / 44100));
			in[44100 - 44 - size_t(k + 1) * 5250 + i] = {v, v};
		}
	}
	play(*t, in);
	t->freeze(true);
	Audio out = play(*t, silence(5250 * 3));
	double const newest = rms(out, 7000, 9000);
	t->set(soundOf(s, kAt126, 4));
	out = play(*t, silence(5250 * 3));
	NEAR(rms(out, 9000, 11000) / newest, 0.5, 0.02); // 4 of 8 back
	t->set(soundOf(s, kAt126, 100)); // 7 is the furthest with room
	out = play(*t, silence(5250 * 3));
	NEAR(rms(out, 9000, 11000) / newest, 0.125, 0.02);

	// Release, then freeze again a sample into a step. Even the first round is the newest.
	t->freeze(false);
	play(*t, silence(Texture::kStep + 1 - (in.size() + 9 * 5250) % Texture::kStep));
	t->freeze(true);
	t->set(soundOf(s, kAt126, 0));
	out = play(*t, silence(5250 * 2));
	NEAR(rms(out, 1750, 3750) / rms(out, 7000, 9000), 1, 0.02);
	// Both commands can also run before the next render.
	t->set(soundOf(s, kAt126, 4));
	play(*t, silence(5250 * 2));
	t->freeze(false);
	t->freeze(true);
	t->set(soundOf(s, kAt126, 0));
	out = play(*t, silence(5250));
	NEAR(rms(out, 1750, 3750) / newest, 1, 0.02);
}

/// What the next mode is set to mustn't change what is heard of this one on its way out.
static void modeFadesAtItsOwnLevel() {
	auto const fade = [](int level, int feedback, int reverb) {
		auto t = std::make_unique<Texture>();
		Settings s = bareDelay(2, 5);
		s.set(Mode::delay, Control::level, 1);
		t->set(soundOf(s, kAt126, 0));
		play(*t, plucks(44000));
		s.mode = Mode::granular;
		s.set(s.mode, Control::level, level);
		s.set(s.mode, Control::feedback, feedback);
		s.set(s.mode, Control::reverb, reverb);
		t->set(soundOf(s, kAt126, 0));
		return play(*t, silence(220));
	};
	Audio const quiet = fade(1, 0, 0);
	CHECK(rms(quiet, 0, quiet.size()) > 1e-5);
	CHECK(hashOf(quiet) == hashOf(fade(55, 100, 100)));
}

/// The mode's change keeps the second that is held, and neither it nor a freeze nor a turn makes a click.
static void noClicks() {
	Audio in(4 * 44100);
	for (size_t i = 0; i < in.size(); i++) { // smooth, so any corner is the effect's own
		float const v = 0.4f * static_cast<float>(std::sin(2 * kPi * 220 * double(i) / 44100));
		in[i] = {v, v};
	}
	double const own = 0.4 * std::pow(2 * kPi * 220 / 44100, 2);
	for (Mode const mode : {Mode::granular, Mode::delay}) {
		Settings s = settingsOf(mode);
		for (Mode const m : {Mode::granular, Mode::delay}) {
			s.set(m, Control::reverb, 0);
			s.set(m, Control::smooth, m == Mode::granular ? 70 : 50);
		}
		auto t = std::make_unique<Texture>();
		t->set(soundOf(s, kAt126, 0));
		play(*t, in);
		Audio out = play(*t, in);
		double const usual = std::max(corner(out, 0, out.size()), own);
		auto const then = [&](char const* what, auto&& change) {
			change();
			t->set(soundOf(s, kAt126, 0));
			Audio const after = play(*t, Audio(in.begin(), in.begin() + 44100));
			double const c = corner(after, 2, after.size());
			Audio const settled = play(*t, in); // what it is like now that it has changed
			double const now = std::max(usual, corner(settled, 3 * 44100, settled.size()));
			if (c > std::max(4 * now, 0.012)) { // a crossfade of 2 ms has 0.01
				std::printf("FAIL no clicks: %s: a corner of %.5f, usually %.5f\n", what, c, now);
				failures++;
			}
			CHECK(rms(after, 22050, 44100) > 0.01);
		};
		then("freeze", [&] { t->freeze(true); });
		then("the other mode, frozen", [&] { s.mode = mode == Mode::granular ? Mode::delay : Mode::granular; });
		then("back", [&] { s.mode = mode; });
		then("unfreeze", [&] { t->freeze(false); });
		then("the other mode", [&] { s.mode = mode == Mode::granular ? Mode::delay : Mode::granular; });
		then("back again", [&] { s.mode = mode; });
		then("return", [&] { s.set(mode, Control::level, 55); });
		then("feedback", [&] { s.set(mode, Control::feedback, 60); });
	}
}

/// With little time left grains go, quickly and without a click, and it says so.
static void fewerGrains() {
	Settings s;
	s.set(Mode::granular, Control::density, 100);
	auto t = std::make_unique<Texture>();
	t->set(soundOf(s, kAt126, 0));
	play(*t, plucks(3 * 44100));
	CHECK(t->grains() > 20);
	CHECK(!t->limited());
	t->limitGrains(4);
	play(*t, plucks(441));
	CHECK(t->grains() <= 4);
	bool held = false;
	Audio more = plucks(44100);
	for (size_t at = 0; at + 32 <= more.size(); at += 32) {
		t->render(&more[at], &more[at], 32);
		held = held || t->limited();
		CHECK(t->grains() <= 4);
	}
	CHECK(held);
	CHECK(rms(more, 0, more.size()) > 0.01);
	t->limitGrains(Texture::kMostGrains);
	play(*t, plucks(44100));
	CHECK(t->grains() > 20);
	CHECK(!t->limited());
}

/// Nothing gets out of hand at the ends of every control, with a loud and an ugly input.
static void theEnds() {
	uint32_t random = 5;
	Audio loud(44100);
	for (FloatFrame& f : loud) {
		random = random * 1664525u + 1013904223u;
		f = {static_cast<float>(static_cast<int32_t>(random)) / 134217728.0f, (random & 65536) != 0 ? 15.9f : -15.9f};
	}
	for (Mode const mode : {Mode::granular, Mode::delay}) {
		for (int corner = 0; corner < 256; corner += 5) {
			Settings s = settingsOf(mode);
			for (int c = 0; c < kControls; c++) {
				Range const range = rangeOf(mode, Control(c));
				s.set(mode, Control(c), (corner >> c & 1) != 0 ? range.most : range.least);
			}
			auto t = std::make_unique<Texture>();
			for (double const sixteenth : {kAt126, 827.0 * 2, 90000.0}) {
				t->set(soundOf(s, sixteenth, corner % 9));
				Audio out = play(*t, loud, 128);
				t->freeze(!t->frozen());
				Audio const more = play(*t, loud, 60);
				out.insert(out.end(), more.begin(), more.end());
				for (FloatFrame const& f : out) {
					if (!(std::fabs(f.l) <= 4.0f && std::fabs(f.r) <= 4.0f)) {
						std::printf("FAIL %d: %g %g\n", corner, f.l, f.r);
						failures++;
						return;
					}
				}
			}
		}
	}
}

// --- The part of the audio routine ---

/// One render of a song with one track.
struct FakeSong {
	std::unique_ptr<Part> part = std::make_unique<Part>();
	Send send;
	float gain = 1;
	int renders = 0; ///< Those HAZE took part in
	void prepare() { part->prepare(send.amount != 0); }
};
static std::vector<int32_t> render(FakeSong& song, Audio const& track, Moment const& moment = {.sixteenth = kAt126, .direness = 0},
                                   size_t block = 32) {
	hosted::InAudioRoutine here;
	std::vector<int32_t> all;
	for (size_t at = 0; at < track.size(); at += block) {
		std::vector<int32_t> mix(2 * block, 1000); // another track's
		bool const runs = starts(*song.part, block);
		song.renders += runs;
		auto const plays = [&] {
			for (size_t i = 0; i < block && at + i < track.size(); i++) {
				mix[2 * i] += static_cast<int32_t>(track[at + i].l * 67108864.0f);
				mix[2 * i + 1] += static_cast<int32_t>(track[at + i].r * 67108864.0f);
			}
		};
		if (runs && listening() && song.send.wants()) {
			TrackTap const tap(song.send, mix.data(), block);
			plays();
		}
		else {
			plays();
		}
		if (runs) {
			returns(*song.part, mix.data(), block, moment);
		}
		if (song.gain != 1) {
			for (int32_t& sample : mix) {
				sample = int32_t(float(sample) * song.gain);
			}
		}
		if (runs) {
			songGain(song.gain);
		}
		all.insert(all.end(), mix.begin(), mix.end());
	}
	return all;
}
/// What HAZE added.
static Audio added(std::vector<int32_t> const& mix, Audio const& track, int32_t other = 1000) {
	Audio x(track.size());
	for (size_t i = 0; i < track.size(); i++) {
		x[i] = {float(mix[2 * i] - other - static_cast<int32_t>(track[i].l * 67108864.0f)) / 134217728.0f,
		        float(mix[2 * i + 1] - other - static_cast<int32_t>(track[i].r * 67108864.0f)) / 134217728.0f};
	}
	return x;
}

static void nothingSentCostsNothing() {
	FakeSong song;
	song.prepare();
	CHECK(!song.part->made());
	Audio const track = plucks(44100);
	Audio const x = added(render(song, track), track);
	CHECK(rms(x, 0, x.size()) == 0);
	CHECK(song.renders == 0);
	song.send.amount = 100;
	song.part->settings.set(Mode::granular, Control::level, 0); // RETURN off
	song.prepare();
	CHECK(!song.part->made());
	CHECK(!song.part->freeze(true)); // nothing to freeze
}

static void sentAndHeard() {
	FakeSong song;
	song.send.amount = kMostSend;
	song.prepare();
	CHECK(song.part->made());
	Audio const track = plucks(3 * 44100);
	Audio x = added(render(song, track), track);
	double const full = rms(x, 44100, x.size());
	CHECK(full > 0.01);
	// Half the knob is a quarter of the level, and what it does to it is no other
	FakeSong half;
	half.send.amount = kMostSend / 2;
	half.part->settings.set(Mode::granular, Control::feedback, 0);
	half.prepare();
	FakeSong whole;
	whole.send.amount = kMostSend;
	whole.part->settings.set(Mode::granular, Control::feedback, 0);
	whole.prepare();
	x = added(render(half, track), track);
	Audio const y = added(render(whole, track), track);
	NEAR(rms(x, 44100, x.size()) / rms(y, 44100, y.size()), 0.25, 0.01);
}

static void noMemoryInTheAudioRoutine() {
	FakeSong song;
	song.send.amount = 90;
	song.prepare();
	Audio const in = plucks(1024);
	std::vector<int32_t> mix(256);
	hosted::InAudioRoutine here;
	long const had = allocations;
	for (int i = 0; i < 2000; i++) {
		if (i == 500) {
			song.part->freeze(true);
		}
		if (i == 700) {
			song.part->settings.mode = Mode::delay;
		}
		if (i == 900) {
			song.part->freeze(false);
		}
		if (i == 1200) {
			song.part->settings.set(Mode::delay, Control::level, 0);
		}
		starts(*song.part, 128);
		if (listening()) {
			TrackTap const tap(song.send, mix.data(), 128);
		}
		returns(*song.part, mix.data(), 128, {.sixteenth = kAt126, .direness = i % 15});
		songGain(1);
		song.prepare(); // refused in here
	}
	CHECK(allocations == had);
}

/// Turned off it goes out softly, and starts empty; turned off frozen it keeps its second.
static void offAndOn() {
	FakeSong song;
	song.part->settings = bareDelay(5, 5);
	song.send.amount = kMostSend;
	song.prepare();
	Audio const track = plucks(44100);
	render(song, track);
	song.part->settings.set(Mode::delay, Control::level, 0);
	Audio x = added(render(song, track), track);
	CHECK(rms(x, 1000, x.size()) == 0);
	song.prepare();
	CHECK(!song.part->made());

	song.part->settings.set(Mode::delay, Control::level, 49);
	song.prepare();
	render(song, track);
	CHECK(song.part->freeze(true));
	render(song, silence(44100));
	song.part->settings.set(Mode::delay, Control::level, 0);
	x = added(render(song, track), track);
	CHECK(rms(x, 1000, x.size()) == 0);
	song.prepare();
	CHECK(song.part->made() && song.part->frozen());
	int const renders = song.renders;
	render(song, track);
	CHECK(song.renders == renders); // silent, it isn't run
	song.part->settings.set(Mode::delay, Control::level, 49);
	Audio const quiet = silence(44100);
	x = added(render(song, quiet), quiet);
	CHECK(rms(x, 10000, x.size()) > 0.01); // the same second again
	song.part->settings.set(Mode::delay, Control::level, 0);
	render(song, quiet);
	song.part->freeze(false);
	song.prepare();
	CHECK(!song.part->made());
}

/// The last send turned off: what is there dies away, then nothing is run and the memory is free.
static void theTail() {
	FakeSong song;
	song.send.amount = kMostSend;
	song.prepare();
	Audio const track = plucks(44100);
	render(song, track);
	song.send.amount = 0;
	song.prepare();
	Audio x = added(render(song, track), track);
	CHECK(rms(x, 0, 11025) > 0.001);
	render(song, silence(14 * 44100));
	int const renders = song.renders;
	render(song, silence(44100));
	CHECK(song.renders == renders);
	song.prepare();
	CHECK(!song.part->made());
	// Frozen it stays, for as long as one likes
	song.send.amount = kMostSend;
	song.prepare();
	render(song, track);
	song.part->freeze(true);
	song.send.amount = 0;
	song.prepare();
	Audio const quiet = silence(20 * 44100);
	x = added(render(song, quiet), quiet);
	CHECK(rms(x, 19 * 44100, 20 * 44100) > 0.005);
}

/// Another song: the old one's is gone within 50 ms, softly, whether that song still exists or not, and the new one's has
/// nothing of it.
static void anotherSong() {
	for (int way = 0; way < 3; way++) { // the old song deleted later; before the first render; with no song for a while
		auto old = std::make_unique<FakeSong>();
		old->part->settings.set(Mode::granular, Control::density, 100);
		old->send.amount = kMostSend;
		old->prepare();
		render(*old, plucks(2 * 44100));
		old->part->freeze(true);
		render(*old, silence(4410));
		FakeSong song;
		song.send.amount = way == 1 ? kMostSend : 0;
		song.prepare();
		Audio const quiet = silence(44100 / 100 * 32);
		Audio x;
		if (way == 0) {
			x = added(render(song, quiet), quiet);
			old.reset();
		}
		else if (way == 1) {
			old.reset();
			x = added(render(song, quiet), quiet);
		}
		else {
			old.reset();
			x = silence(quiet.size());
			songGain(1);
			std::vector<int32_t> mix(64);
			for (size_t at = 0; at + 32 <= x.size(); at += 32) {
				std::fill(mix.begin(), mix.end(), 0);
				goesOn(mix.data(), 32);
				for (size_t i = 0; i < 32; i++) {
					x[at + i] = {float(mix[2 * i]) / 134217728.0f, float(mix[2 * i + 1]) / 134217728.0f};
				}
			}
		}
		CHECK(rms(x, 0, 441) > 0.001);
		CHECK(rms(x, 2205, x.size()) == 0);
		CHECK(corner(x, 2, x.size()) < 0.05);
		song.prepare(); // frees what was the old one's
	}
}

/// A direct swap: even a muted new song hears the old one's fade, at the old volume.
static void oldSongGain() {
	auto const tail = [](float before, float after) {
		FakeSong old, song;
		old.part->settings = bareDelay(5, 5);
		old.send.amount = kMostSend;
		old.prepare();
		render(old, plucks(44100));
		CHECK(old.part->freeze(true));
		Audio const quiet = silence(2048);
		old.gain = before;
		render(old, quiet);
		song.gain = after;
		Audio const x = added(render(song, quiet), quiet, int32_t(1000 * after));
		return rms(x, 0, x.size());
	};
	CHECK(tail(0, 1) == 0);
	double const full = tail(1, 1);
	CHECK(full > 0.001);
	NEAR(tail(0.25f, 0) / full, 0.25, 0.001);
}

/// The engine with little time: grains go from the first sign of it on.
static void littleTime() {
	FakeSong song;
	song.part->settings.set(Mode::granular, Control::density, 100);
	song.send.amount = kMostSend;
	song.prepare();
	Audio const track = plucks(2 * 44100);
	render(song, track);
	CHECK(!song.part->limited());
	render(song, track, {.sixteenth = kAt126, .direness = 1});
	CHECK(song.part->limited());
	render(song, plucks(44100));
	CHECK(song.part->limited()); // for 1.5 s after
	render(song, plucks(2 * 44100));
	CHECK(!song.part->limited());
}

static void firstDrumAttack() {
	auto its = std::make_unique<Part>();
	Part& part = *its;
	part.prepare(true);
	Send send{.amount = kMostSend, .byDrum = true, .byShare = 1};
	Share share{.percent = 0};
	int32_t mix[4]{};
	auto const hit = [&](int32_t first, int32_t last) {
		CHECK(starts(part, 2));
		TrackTap const track(send, mix, 2);
		int32_t kit[4]{};
		{
			DrumTap const tap(share, kit, 2);
			kit[0] = kit[2] = 1000;
		}
		int32_t const* const bus = drumsRendered();
		CHECK(bus != nullptr && bus[0] == first && bus[2] == last);
	};
	hit(0, 0);
	returns(part, mix, 2, {});
	songGain(1);
	share.percent = 100;
	hit(500, 1000); // A turn during the sound still glides
	returns(part, mix, 2, {});
	songGain(1);
	share.percent = 0; // Turned while the drum is silent, for a render or for many: its next hit is at the new share from the start
	for (int const silent : {1, 5}) {
		for (int i = 0; i < silent; i++) {
			CHECK(starts(part, 2));
			returns(part, mix, 2, {});
			songGain(1);
		}
		int32_t const whole = 10 * share.percent;
		hit(whole, whole);
		returns(part, mix, 2, {});
		songGain(1);
		share.percent = 100;
	}
	its.reset();
	for (int i = 0; i < 1764; i++) { // What was heard of it goes out here, not in the next test
		goesOn(mix, 2);
	}
}

/// A drum's share of 0 sends nothing while its kit does, and all of them at 100 % by their drums are the kit as it is.
static void drums() {
	Audio const kick = plucks(2 * 44100, 1);
	Audio const snare = plucks(2 * 44100, 2);
	auto const heard = [&](int kickShare, int snareShare, bool byDrum) {
		Part part;
		part.settings = bareDelay(5, 5);
		part.prepare(true);
		Send send;
		send.amount = kMostSend;
		send.byDrum = byDrum;
		Share a, b;
		a.percent = uint8_t(kickShare);
		b.percent = uint8_t(snareShare);
		hosted::InAudioRoutine here;
		Audio out(kick.size());
		for (size_t at = 0; at + 32 <= kick.size(); at += 32) {
			std::vector<int32_t> mix(64), buffer(64);
			starts(part, 32);
			{
				TrackTap const tap(send, mix.data(), 32);
				auto const drum = [&](Share& share, Audio const& x) {
					DrumTap const own(share, buffer.data(), 32);
					for (size_t i = 0; i < 32; i++) {
						buffer[2 * i] += static_cast<int32_t>(x[at + i].l * 67108864.0f);
						buffer[2 * i + 1] += static_cast<int32_t>(x[at + i].r * 67108864.0f);
					}
				};
				drum(a, kick);
				drum(b, snare);
				if (int32_t* const parts = drumsRendered(); parts != nullptr) { // the kit's volume, a half
					for (size_t i = 0; i < 64; i++) {
						parts[i] /= 2;
					}
				}
				for (size_t i = 0; i < 64; i++) {
					mix[i] += buffer[i] / 2;
				}
			}
			std::vector<int32_t> const dry = mix;
			returns(part, mix.data(), 32, {.sixteenth = kAt126, .direness = 0});
			songGain(1);
			for (size_t i = 0; i < 32; i++) {
				out[at + i] = {float(mix[2 * i] - dry[2 * i]) / 134217728.0f, float(mix[2 * i + 1] - dry[2 * i + 1]) / 134217728.0f};
			}
		}
		return out;
	};
	auto const apart = [](Audio const& a, Audio const& b) {
		Audio d(a.size());
		for (size_t i = 0; i < a.size(); i++) {
			d[i] = {a[i].l - b[i].l, a[i].r - b[i].r};
		}
		return rms(d, 22050, d.size());
	};
	Audio const whole = heard(100, 100, false);
	CHECK(rms(whole, 22050, whole.size()) > 0.01);
	CHECK(apart(whole, heard(100, 100, true)) < 1e-4);
	Audio const none = heard(0, 0, true);
	CHECK(rms(none, 22050, none.size()) < 1e-6);
	Audio const snareOnly = heard(0, 100, true);
	CHECK(apart(whole, snareOnly) > 0.01);
	Audio sum = heard(100, 0, true);
	for (size_t i = 0; i < sum.size(); i++) {
		sum[i].l += snareOnly[i].l;
		sum[i].r += snareOnly[i].r;
	}
	CHECK(apart(whole, sum) < 0.01);
}

/// The sound is pinned: a change here is a change of the sound, and of songs that are saved. armhf gives the same.
static void pinned() {
	uint64_t all = 1469598103934665603ULL;
	for (Mode const mode : {Mode::granular, Mode::delay}) {
		Settings s = settingsOf(mode);
		s.set(mode, Control::density, 80);
		s.set(mode, Control::smooth, 85);
		for (int pitch : {0, 12, -5}) {
			s.set(mode, Control::pitch, pitch);
			auto t = std::make_unique<Texture>();
			t->set(soundOf(s, kAt126, 0));
			all = hashOf(play(*t, plucks(44100)), all);
			t->freeze(true);
			all = hashOf(play(*t, plucks(44100)), all);
		}
	}
	std::printf("hash of the sound: 0x%016llxULL\n", static_cast<unsigned long long>(all));
	CHECK(all == 0x2c2cb2de96a74321ULL);
}

/// How many checks failed. few: the sound's own, for a slow machine.
int hazeTests(bool few) {
	values();
	echoesInTime();
	loopsToTheSample();
	pinned();
	if (!few) {
		anyCut();
		timeGetsThere();
		freezeHolds();
		freezeAtOnce();
		stepsBack();
		modeFadesAtItsOwnLevel();
		noClicks();
		fewerGrains();
		theEnds();
		nothingSentCostsNothing();
		sentAndHeard();
		noMemoryInTheAudioRoutine();
		offAndOn();
		theTail();
		anotherSong();
		oldSongGain();
		littleTime();
		firstDrumAttack();
		drums();
	}
	std::printf(failures == 0 ? "HAZE: all fine\n" : "HAZE: %d FAILED\n", failures);
	return failures;
}

#ifndef HAZE_TESTS_IN_A_SUITE
int main() {
	return hazeTests(false) == 0 ? 0 : 1;
}
#endif
