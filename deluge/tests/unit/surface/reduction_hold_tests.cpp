// The most a compressor has taken off in the last 1.5 s (reduction_hold.h).
#include "CppUTest/TestHarness.h"
#include "reduction_hold.h"

using surface::ReductionHold;

TEST_GROUP(ReductionHold){};

// The largest of the last 1.5 s at each moment: once it is that old, the largest of what came after it, not what is now.
TEST(ReductionHold, ItIsTheMostOfTheLastWhile) {
	ReductionHold hold;
	CHECK_EQUAL(10, hold.update(10, 0));
	CHECK_EQUAL(34, hold.update(34, 0.1));
	CHECK_EQUAL(34, hold.update(20, 0.8));
	CHECK_EQUAL(34, hold.update(5, 1.55));
	CHECK_EQUAL(20, hold.update(5, 1.65));
	CHECK_EQUAL(5, hold.update(0, 2.4));
	CHECK_EQUAL(0, hold.update(0, 4));
	CHECK_EQUAL(7, hold.update(7, 100));
}

// Said in whole dB: nothing below half a dB.
TEST(ReductionHold, ItIsSaidInWholeDecibels) {
	CHECK_EQUAL(0, ReductionHold::decibels(4));
	CHECK_EQUAL(1, ReductionHold::decibels(5));
	CHECK_EQUAL(3, ReductionHold::decibels(34));
	CHECK_EQUAL(69, ReductionHold::decibels(689));
}
