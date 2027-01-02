#include "CppUTest/TestHarness.h"
#include <cstdint>
#include <limits>

// The engine counts on signed integers wrapping around, as they do on the Deluge's processor: phases, wavetable
// positions and Q31 sums overflow on purpose. Unless the compiler is told so (-fwrapv, deluge/tests/CMakeLists.txt), it
// may assume that they never do and drop the range checks that follow, so that a wavetable lookup at a very high pitch
// reads far outside its table. These tests fail in any build of the engine that lacks the flag: optimized, the
// comparison is folded to false; under UBSan, the addition stops the run.
namespace {
[[gnu::noinline]] bool onePastIsLess(int32_t x) {
	return x + 1 < x;
}

[[gnu::noinline]] int32_t phaseAfter(int32_t phase, int32_t increment, int32_t steps) {
	for (int32_t i = 0; i < steps; i++) {
		phase += increment;
	}
	return phase;
}
} // namespace

TEST_GROUP(SignedWrapTests){};

TEST(SignedWrapTests, onePastTheLargestIsTheSmallest) {
	volatile int32_t largest = std::numeric_limits<int32_t>::max();
	CHECK_TRUE(onePastIsLess(largest));
}

TEST(SignedWrapTests, aPhaseWrapsAroundLikeAnUnsignedOne) {
	volatile int32_t increment = 0x60000000;
	volatile int32_t steps = 5;
	uint32_t expected = 0x60000000u * 5u; // 0xE0000000
	CHECK_EQUAL(static_cast<int32_t>(expected), phaseAfter(0, increment, steps));
}
