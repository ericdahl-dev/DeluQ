// The filters run in several ways, by how long a render is and whether it is stereo (dsp/filter). Whichever it is: silence
// stays silence (engine patch 0125), and a change of filter in a held note, a sound past full scale and a morph that a
// cable takes past its knob sound the same (engine patch 0126).
#include "CppUTest/TestHarness.h"
#include "dsp/filter/filter_set.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

using namespace deluge::dsp::filter;

namespace {
constexpr int32_t kMostResonance = 536870896;

bool isHighPass(FilterMode mode) {
	return mode == FilterMode::HPLADDER;
}
/// This filter alone: a low-pass, or the high-pass ladder.
void configure(FilterSet& filters, FilterMode mode, int32_t frequency, int32_t resonance) {
	bool const high = isHighPass(mode);
	filters.setConfig(frequency, resonance, high ? FilterMode::OFF : mode, 0, frequency, resonance,
	                  high ? mode : FilterMode::OFF, 0, 1 << 28, FilterRoute::HIGH_TO_LOW, false, nullptr);
}
/// What comes out of these frames, cut up into renders of the lengths next() gives. In stereo both sides have the same
/// input, and the left one comes back.
std::vector<int32_t> rendered(FilterSet& filters, bool inStereo, std::vector<int32_t> const& input,
                         std::function<size_t()> const& next) {
	std::vector<int32_t> heard;
	size_t done = 0;
	while (done < input.size()) {
		size_t const frames = std::min(next(), input.size() - done);
		std::vector<q31_t> buffer;
		for (size_t i = 0; i < frames; i++) {
			buffer.push_back(input[done + i]);
			if (inStereo) {
				buffer.push_back(input[done + i]);
			}
		}
		if (inStereo) {
			filters.renderLongStereo(buffer.data(), buffer.data() + buffer.size());
		}
		else {
			filters.renderLong(buffer.data(), buffer.data() + buffer.size(), frames);
		}
		for (size_t i = 0; i < frames; i++) {
			heard.push_back(buffer[inStereo ? 2 * i : i]);
		}
		done += frames;
	}
	return heard;
}
std::function<size_t()> always(size_t frames) {
	return [frames] { return frames; };
}
double loudest(std::vector<int32_t> const& heard) {
	double most = 0;
	for (int32_t const sample : heard) {
		most = std::max(most, std::abs(static_cast<double>(sample)));
	}
	return most;
}
double furthestApart(std::vector<int32_t> const& a, std::vector<int32_t> const& b) {
	double most = 0;
	for (size_t i = 0; i < a.size(); i++) {
		most = std::max(most, std::abs(static_cast<double>(a[i]) - b[i]));
	}
	return most;
}
double level(std::vector<int32_t> const& heard, size_t from) {
	double sum = 0;
	for (size_t i = from; i < heard.size(); i++) {
		sum += std::pow(static_cast<double>(heard[i]), 2);
	}
	return std::sqrt(sum / static_cast<double>(heard.size() - from));
}
std::vector<int32_t> sine(double hz, double peak, size_t frames) {
	std::vector<int32_t> samples;
	for (size_t i = 0; i < frames; i++) {
		samples.push_back(static_cast<int32_t>(peak * std::sin(2 * M_PI * hz * i / 44100)));
	}
	return samples;
}
std::string named(FilterMode mode, bool inStereo, size_t frames) {
	return "mode " + std::to_string(static_cast<int>(mode)) + (inStereo ? ", stereo" : ", mono") + ", "
	       + std::to_string(frames) + " frames";
}
} // namespace

TEST_GROUP(FilterLengths){};

// With a lot of resonance a ladder sounds by itself once something has gone through it, but nothing comes of nothing.
TEST(FilterLengths, SilenceStaysSilenceAtTheMostResonance) {
	auto const check = [](FilterMode mode, bool inStereo, int32_t frequency, int32_t resonance, size_t total,
	                      size_t frames) { // frames 0: any length, at random
		FilterSet filters;
		configure(filters, mode, frequency, resonance);
		std::mt19937 random(1);
		auto const next = [&]() -> size_t { return frames != 0 ? frames : 1 + random() % 128; };
		auto const heard = rendered(filters, inStereo, std::vector<int32_t>(total, 0), next);
		// The drive ladder's tanh on the way out gives a steady 16 for nothing, which isn't fed back: -162 dB
		double const most = mode == FilterMode::TRANSISTOR_24DB_DRIVE ? 16 : 0;
		CHECK_TEXT(loudest(heard) <= most, (named(mode, inStereo, frames) + ": " + std::to_string(loudest(heard))).c_str());
	};
	for (FilterMode const mode : {FilterMode::TRANSISTOR_12DB, FilterMode::TRANSISTOR_24DB,
	                              FilterMode::TRANSISTOR_24DB_DRIVE, FilterMode::HPLADDER}) {
		for (bool const inStereo : {false, true}) {
			for (int32_t const frequency : {2000000, 12000000}) {
				// Just into the high-pass ladder's plain saturation, and the most
				for (int32_t const resonance : {250000000, kMostResonance}) {
					for (size_t frames = 1; frames <= 128; frames++) {
						check(mode, inStereo, frequency, resonance, 2205, frames);
					}
					for (size_t const frames : {0, 1, 16, 33, 128}) {
						check(mode, inStereo, frequency, resonance, 44100, frames);
					}
				}
			}
		}
	}
}

// The 24 dB ladders have a fourth stage, which the 12 dB one leaves alone however long its renders are.
TEST(FilterLengths, AChangeFrom12dBIsTheSameWhateverTheRendersLength) {
	std::vector<int32_t> const steady(2048, 1 << 26);
	std::vector<int32_t> const after(128, 1 << 26);
	for (FilterMode const mode : {FilterMode::TRANSISTOR_24DB, FilterMode::TRANSISTOR_24DB_DRIVE}) {
		for (bool const inStereo : {false, true}) {
			for (int32_t const resonance : {30000000, 250000000}) { // without saturation, and with it
				auto const changed = [&](size_t before) {
					FilterSet filters;
					configure(filters, FilterMode::TRANSISTOR_12DB, 3000000, resonance);
					rendered(filters, inStereo, steady, always(before));
					configure(filters, mode, 3000000, resonance);
					return rendered(filters, inStereo, after, always(8));
				};
				auto const expected = changed(8);
				for (size_t const before : {16, 32, 128}) {
					// The noise on the cutoff makes for a little
					CHECK_TEXT(furthestApart(expected, changed(before)) < 0.05 * loudest(expected),
					           named(mode, inStereo, before).c_str());
				}
			}
		}
	}
}

// Past full scale every length clips, and none wraps round.
TEST(FilterLengths, PastFullScaleEveryLengthClips) {
	for (FilterMode const mode :
	     {FilterMode::TRANSISTOR_12DB, FilterMode::TRANSISTOR_24DB, FilterMode::HPLADDER}) {
		for (auto const& loud : {std::vector<int32_t>(4096, 0x60000000), sine(1000, 0x7FFFFF00, 4096),
		                         sine(5000, 0x7FFFFF00, 4096)}) {
			for (bool const inStereo : {false, true}) {
				for (int32_t const resonance : {10000000, 40000000}) {
					auto const heard = [&](size_t frames) {
						FilterSet filters;
						configure(filters, mode, isHighPass(mode) ? 100000 : 12000000, resonance);
						return rendered(filters, inStereo, loud, always(frames));
					};
					auto const even = heard(128);
					for (size_t const frames : {1, 3, 15, 17, 33, 127}) {
						double const apart = furthestApart(even, heard(frames)) / 0x1p31;
						CHECK_TEXT(apart < 0.1, (named(mode, inStereo, frames) + ": " + std::to_string(apart)).c_str());
					}
				}
			}
		}
	}
}

// A cable can take the morph of the high-pass SVFs past the knob's end, where the part it has faded to nothing comes back
// upside down.
TEST(FilterLengths, AMorphPastItsKnobsEndKeepsItsPart) {
	constexpr int32_t kKnobsEnd = (1 << 29) - 1;
	auto const heard = [](FilterMode mode, bool inStereo, int32_t morph, double hz) {
		FilterSet filters;
		filters.setConfig(0, 0, FilterMode::OFF, 0, 3000000, 0, mode, morph, 1 << 28, FilterRoute::HIGH_TO_LOW, false,
		                  nullptr);
		return level(rendered(filters, inStereo, sine(hz, 1 << 26, 8192), always(64)), 4096);
	};
	for (bool const inStereo : {false, true}) {
		// Well above the cutoff only the highs are left: as loud as the morph is far from the knob's end
		double const all = heard(FilterMode::SVF_NOTCH, inStereo, 0, 12000);
		for (int32_t const morph : {0x18000000, 0x1C000000, 0x24000000, 0x28000000, 0x30000000}) {
			double const share = std::abs(static_cast<double>(kKnobsEnd) - morph) / kKnobsEnd;
			DOUBLES_EQUAL(share, heard(FilterMode::SVF_NOTCH, inStereo, morph, 12000) / all, 0.05);
		}
		// The band one is all band at the middle of its knob, and again as far past its end
		double const band = heard(FilterMode::SVF_BAND, inStereo, 0x10000000, 1000);
		DOUBLES_EQUAL(1, heard(FilterMode::SVF_BAND, inStereo, 0x30000000, 1000) / band, 0.05);
	}
}

// The high-pass ladder's FM sets its output off center, and a 10 Hz filter in the ladder takes that out again. It runs
// with FM only, so what it held as the FM went off must not come back with the FM, when the sound that it came from is
// long gone. RED: not cured yet (finding 5 of the review of pull request #378).
TEST(FilterLengths, AHighPassFMThatComesBackOnSilenceIsSilent) {
	constexpr size_t kSecond = 44100;
	std::vector<int32_t> const silence(kSecond, 0);
	for (bool const inStereo : {false, true}) {
		for (int32_t const resonance : {10000000, 250000000}) { // without saturation, and with it
			auto const setFM = [&](FilterSet& filters, int32_t morph) {
				filters.setConfig(0, 0, FilterMode::OFF, 0, 3000000, resonance, FilterMode::HPLADDER, morph, 1 << 28,
				                  FilterRoute::HIGH_TO_LOW, false, nullptr);
			};
			/// The first 10 ms of silence with FM, after a loud bass with it and a second of silence with or without
			auto const comesBack = [&](int32_t morphMeanwhile) {
				FilterSet filters;
				setFM(filters, 1 << 28);
				auto const bass = rendered(filters, inStereo, sine(55, 1 << 26, kSecond), always(64));
				setFM(filters, morphMeanwhile);
				rendered(filters, inStereo, silence, always(64));
				setFM(filters, 1 << 28);
				auto const after = rendered(filters, inStereo, std::vector<int32_t>(441, 0), always(64));
				return loudest(after) / loudest(bass);
			};
			std::string const which = named(FilterMode::HPLADDER, inStereo, 64) + ", resonance " + std::to_string(resonance);
			double const left = comesBack(1 << 28);
			CHECK_TEXT(left < 0.001, (which + ", FM left on: " + std::to_string(left)).c_str());
			double const offAndOn = comesBack(0);
			CHECK_TEXT(offAndOn < 0.001, (which + ", FM off and on: " + std::to_string(offAndOn)).c_str());
		}
	}
}
