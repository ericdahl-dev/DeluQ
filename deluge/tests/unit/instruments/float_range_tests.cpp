// Floating point values past the end of the integer they're made into. ARM's conversion stops at the largest integer;
// an x86's gives the smallest, and C++ promises nothing: the effects sounded wrong there only. Checked against a setting
// next to the one at fault, which has always converted well. A delay's are in ../headless/sample_memory_tests.cpp.
#include "CppUTest/TestHarness.h"
#include "dsp/filter/filter_set.h"
#include "dsp/reverb/freeverb/freeverb.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace {
double furthestApart(std::vector<double> const& a, std::vector<double> const& b) {
	double most = 0;
	for (size_t i = 0; i < a.size(); i++) {
		most = std::max(most, std::abs(a[i] - b[i]));
	}
	return most;
}
double loudest(std::vector<double> const& a) {
	return furthestApart(a, std::vector<double>(a.size()));
}

std::vector<double> reverbOfAClick(float width) {
	auto reverb = std::make_unique<deluge::dsp::reverb::Freeverb>();
	reverb->setPanLevels(1 << 30, 1 << 30);
	reverb->setWidth(width);
	std::vector<double> heard;
	for (int32_t block = 0; block < 100; block++) {
		std::array<int32_t, 128> input{};
		std::array<StereoSample, 128> output{};
		if (block == 0) {
			input[0] = 1 << 26;
		}
		reverb->process(input, output);
		for (StereoSample const& sample : output) {
			heard.push_back(sample.l);
			heard.push_back(sample.r);
		}
	}
	return heard;
}

std::vector<double> filtered(FilterMode mode, int32_t frequency) {
	using deluge::dsp::filter::FilterSet;
	bool const high = mode == FilterMode::HPLADDER;
	auto filters = std::make_unique<FilterSet>();
	filters->setConfig(frequency, 1 << 26, high ? FilterMode::OFF : mode, 0, frequency, 1 << 26,
	                   high ? mode : FilterMode::OFF, 0, 1 << 28, FilterRoute::HIGH_TO_LOW, false, nullptr);
	std::vector<double> heard;
	for (int32_t block = 0; block < 40; block++) {
		std::array<q31_t, 128> buffer{};
		for (size_t i = 0; i < buffer.size(); i++) {
			buffer[i] = ((block * 128 + i) / 50) % 2 == 0 ? 1 << 24 : -(1 << 24);
		}
		filters->renderLong(buffer.data(), buffer.data() + buffer.size(), buffer.size());
		heard.insert(heard.end(), buffer.begin(), buffer.end());
	}
	return heard;
}
} // namespace

TEST_GROUP(FloatRange){};

TEST(FloatRange, TheNarrowestReverbSoundsAsOneHardlyWider) {
	std::vector<double> const narrowest = reverbOfAClick(0);
	CHECK_TRUE(loudest(narrowest) > 1000);
	CHECK_TRUE(furthestApart(narrowest, reverbOfAClick(1e-6f)) < 1e-3 * loudest(narrowest));
}

TEST(FloatRange, AFilterClosedAllTheWaySoundsAsOneHardlyOpen) {
	for (FilterMode mode :
	     {FilterMode::TRANSISTOR_12DB, FilterMode::TRANSISTOR_24DB, FilterMode::TRANSISTOR_24DB_DRIVE}) {
		// 1 is the next frequency there is. 2 % apart; with the number at fault it was more than half
		std::vector<double> const closed = filtered(mode, 0);
		CHECK_TRUE(loudest(closed) > 1000);
		CHECK_TRUE(furthestApart(closed, filtered(mode, 1)) < 0.05 * loudest(closed));
	}
}
