// The converter from the ring's 44.1 kHz to a 48 kHz card (rate_converter.h), by what comes out of it: tones in, and what is
// there beside the tone. The figures its header gives, and the docs, are held here.
#include "CppUTest/TestHarness.h"
#include "rate_converter.h"
#include <cmath>
#include <numbers>
#include <vector>

namespace {
using host_audio::RateConverter;
constexpr double kFull = 2147483648.0;

/// What comes out for a tone at this frequency and level (of full scale) on the left, and this level standing on the right.
struct Out {
	std::vector<double> left, right;
};
Out converted(double hertz, double level, unsigned periods, double standing = 0) {
	RateConverter converter;
	converter.start(1);
	Out out;
	uint64_t frame = 0;
	for (unsigned p = 0; p < periods; p++) {
		unsigned const n = converter.begin();
		int32_t to[RateConverter::kMostOut * 2];
		converter.pair(
		    0,
		    [&](size_t i) { return int32_t(std::lround(level * (kFull - 1) * std::sin(2 * std::numbers::pi * std::fmod(hertz * double(frame + i) / 44100, 1.0)))); },
		    [&](size_t) { return int32_t(standing * (kFull - 1)); }, to);
		frame += RateConverter::kIn;
		for (unsigned i = 0; i < n; i++) {
			out.left.push_back(to[i * 2] / kFull);
			out.right.push_back(to[i * 2 + 1] / kFull);
		}
	}
	return out;
}
double decibels(double of) {
	return 20 * std::log10(of + 1e-15);
}
/// The tone's level in the last second and what is left without it (its RMS as a sine's peak), and its lag in frames of 44.1.
struct Tone {
	double level, rest, lag;
};
Tone toneIn(std::vector<double> const& samples, double hertz) {
	size_t const first = samples.size() - 48000; // whole turns of any whole frequency
	double c = 0, s = 0;
	auto const angle = [&](size_t i) { return 2 * std::numbers::pi * std::fmod(hertz * double(i) / 48000, 1.0); };
	for (size_t i = first; i < samples.size(); i++) {
		c += samples[i] * std::cos(angle(i));
		s += samples[i] * std::sin(angle(i));
	}
	c /= 24000;
	s /= 24000;
	double rest = 0;
	for (size_t i = first; i < samples.size(); i++) {
		double const off = samples[i] - c * std::cos(angle(i)) - s * std::sin(angle(i));
		rest += off * off;
	}
	return {.level = std::hypot(c, s), .rest = std::sqrt(rest / 24000), .lag = std::atan2(-c, s) / (2 * std::numbers::pi * hertz) * 44100};
}
constexpr unsigned kTwoSeconds = 2 * 44100 / 32;
} // namespace

TEST_GROUP(RateConverter){};

// 160 frames for each 147, exactly, 34 or 35 at a time.
TEST(RateConverter, ItMakes48000FramesOf44100) {
	RateConverter converter;
	converter.start(1);
	unsigned out = 0;
	for (int i = 0; i < 147 * 100; i++) {
		unsigned const n = converter.begin();
		CHECK(n == 34 || n == 35);
		out += n;
	}
	CHECK_EQUAL(160u * 32 * 100, out);
}

// Tones at half of full scale: as loud as they went in, and nothing else beside them, their images above all.
TEST(RateConverter, ATonePassesAndNothingComesWithIt) {
	double worst = -200;
	for (int const hertz : {20, 100, 997, 5000, 10007, 15000, 18000}) {
		Tone const tone = toneIn(converted(hertz, 0.5, kTwoSeconds).left, hertz);
		DOUBLES_EQUAL(0, decibels(tone.level / 0.5), 0.001);
		worst = std::max(worst, decibels(tone.rest / 0.5));
	}
	std::printf("rate converter: beside a tone up to 18 kHz: %.1f dB\n", worst);
	CHECK(worst < -100);
	Tone const highest = toneIn(converted(20000, 0.5, kTwoSeconds).left, 20000);
	std::printf("rate converter: at 20 kHz: level %.4f dB, beside it %.1f dB\n", decibels(highest.level / 0.5), decibels(highest.rest / 0.5));
	DOUBLES_EQUAL(0, decibels(highest.level / 0.5), 0.02);
	CHECK(decibels(highest.rest / 0.5) < -96);
}

// What rounding alone adds: a tone low enough to have its images far out in the window's floor.
TEST(RateConverter, ALevelThatStandsStillStaysIt) {
	Out const out = converted(0, 0, 100, 0.7);
	for (size_t i = 100; i < out.right.size(); i++) {
		CHECK(decibels(std::abs(out.right[i] - 0.7) / 0.7) < -120);
		CHECK_EQUAL(0, out.left[i]);
	}
}

// 32 frames late, whatever the pitch, and so held() says between two periods.
TEST(RateConverter, ItIsAsLateAsItSays) {
	DOUBLES_EQUAL(32, toneIn(converted(100, 0.5, kTwoSeconds).left, 100).lag, 0.001);
	DOUBLES_EQUAL(32, toneIn(converted(600, 0.5, kTwoSeconds).left, 600).lag, 0.001);
	RateConverter converter;
	converter.start(1);
	uint64_t in = 0;
	uint64_t out = 0;
	for (int i = 0; i < 1000; i++) {
		in += 32;
		out += converter.begin();
		DOUBLES_EQUAL(double(in) - (double(out) * 147 / 160 - 32), converter.held() , 1e-6);
	}
}

// Full scale and past it: cut there, never wrapped to the other side.
TEST(RateConverter, TooLoudIsCutAndNotWrapped) {
	RateConverter converter;
	converter.start(1);
	int cut = 0;
	uint64_t out = 0;
	for (int p = 0; p < 200; p++) {
		unsigned const n = converter.begin();
		int32_t to[RateConverter::kMostOut * 2];
		converter.pair( // 50 frames all the way up, then 50 all the way down
		    0, [&](size_t i) { return (p * 32 + int(i)) / 50 % 2 == 0 ? INT32_MAX : INT32_MIN; }, [](size_t) { return INT32_MAX; }, to);
		for (unsigned i = 0; i < n; i++, out++) {
			double const in = double(out) * 147 / 160 - 32; // the frame it is of
			double const edge = std::fmod(in, 50);
			if (in > 100 && edge > 2 && edge < 48) {
				CHECK_EQUAL(int(in / 50) % 2 == 0, to[i * 2] > 0);
				CHECK(to[i * 2 + 1] > INT32_MAX / 100 * 99);
				cut += to[i * 2] == INT32_MAX || to[i * 2] == INT32_MIN;
			}
		}
	}
	CHECK(cut > 100);
}

// Each pair has a past of its own.
TEST(RateConverter, ThePairsDontMix) {
	RateConverter converter;
	converter.start(3);
	for (int p = 0; p < 20; p++) {
		unsigned const n = converter.begin();
		int32_t to[3][RateConverter::kMostOut * 2];
		for (unsigned pair = 0; pair < 3; pair++) {
			converter.pair(
			    pair, [&](size_t) { return int32_t(pair) << 28; }, [&](size_t) { return -int32_t(pair) * (1 << 28); }, to[pair]);
		}
		for (unsigned pair = 0; pair < 3 && p > 2; pair++) {
			for (unsigned i = 0; i < n; i++) {
				DOUBLES_EQUAL(double(pair) * (1 << 28), to[pair][i * 2], 200);
				DOUBLES_EQUAL(-double(pair) * (1 << 28), to[pair][i * 2 + 1], 200);
			}
		}
	}
}
