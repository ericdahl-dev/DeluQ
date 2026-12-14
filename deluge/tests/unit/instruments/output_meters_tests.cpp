// Each output's level in the song's mix as another thread reads it (output_meters.h), from what the output added to
// the mix as it rendered. Built into InstrumentTests; the meters fed by the engine's own render (engine patch 0007) are
// in HeadlessTests (headless/output_meters_song_tests.cpp), whose profile has the audio engine.
#include "CppUTest/TestHarness.h"
#include "output_meters.h"
#include <vector>

namespace {
using Block = std::vector<StereoSample>;

/// A block that adds a constant left and right to a silent mix.
Block constant(size_t frames, q31_t left, q31_t right) {
	return Block(frames, StereoSample{left, right});
}
} // namespace

TEST_GROUP(OutputMeters){};

// An output's peak is the largest magnitude it added to either channel of the mix, wherever the mix already was; a
// take() gives it and starts again from silence.
TEST(OutputMeters, ThePeakIsTheLargestMagnitudeAnOutputAddedToTheMix) {
	output_meters::Meters meters;
	Block before = constant(4, 1000, -1000);
	Block after = before;
	after[1].l += 500;
	after[2].r -= 7000;
	meters.rendered(0, before, after);
	CHECK_EQUAL(7000, meters.take(0).peak);
	CHECK_EQUAL(0, meters.take(0).peak);
}

// The level follows the mean magnitude an output adds, over about 300 ms: a steady 1,000,000 for a second reads within
// 5% of that, and a second of silence after it brings it under 5%.
TEST(OutputMeters, TheLevelFollowsTheMeanMagnitudeOverAboutAThirdOfASecond) {
	output_meters::Meters meters;
	Block const silent = constant(128, 0, 0);
	Block const steady = constant(128, 1'000'000, -1'000'000);
	for (int block = 0; block < 345; block++) { // 1 s
		meters.rendered(0, silent, steady);
	}
	DOUBLES_EQUAL(1'000'000, meters.take(0).level, 50'000);
	for (int block = 0; block < 345; block++) {
		meters.rendered(0, silent, silent);
	}
	CHECK(meters.take(0).level < 50'000);
}

// An output that rendered nothing this block (an empty before) added silence: its level falls as if it had.
TEST(OutputMeters, AnOutputThatRenderedNothingAddedSilence) {
	output_meters::Meters meters;
	Block const silent = constant(128, 0, 0);
	Block const steady = constant(128, 1'000'000, 1'000'000);
	for (int block = 0; block < 345; block++) {
		meters.rendered(0, silent, steady);
	}
	meters.take(0);
	for (int block = 0; block < 345; block++) {
		meters.rendered(0, {}, silent);
	}
	auto const level = meters.take(0);
	CHECK_EQUAL(0, level.peak);
	CHECK(level.level < 50'000);
}

// Output 0 starts each block: outputs() is how many the last whole block had, and an output past them (deleted since)
// reads silence.
TEST(OutputMeters, AnOutputPastTheLastBlocksCountReadsSilence) {
	output_meters::Meters meters;
	Block const silent = constant(8, 0, 0);
	Block const loud = constant(8, 9000, 9000);
	for (int32_t output = 0; output < 3; output++) {
		meters.rendered(output, silent, loud);
	}
	meters.rendered(0, silent, loud); // the next block: its first output
	CHECK_EQUAL(3, meters.outputs());
	meters.rendered(1, silent, loud);
	meters.rendered(0, silent, loud); // the next: this time two outputs
	CHECK_EQUAL(2, meters.outputs());
	CHECK_EQUAL(0, meters.take(2).peak);
	CHECK_EQUAL(0, meters.take(2).level);
	CHECK_EQUAL(9000, meters.take(1).peak);
}

// An index past what the meters hold is ignored, and reads silence.
TEST(OutputMeters, AnIndexPastTheMetersIsIgnored) {
	output_meters::Meters meters;
	Block const silent = constant(8, 0, 0);
	Block const loud = constant(8, 9000, 9000);
	meters.rendered(output_meters::kMaxOutputs, silent, loud);
	CHECK_EQUAL(0, meters.take(output_meters::kMaxOutputs).peak);
	CHECK_EQUAL(0, meters.take(-1).peak);
}
