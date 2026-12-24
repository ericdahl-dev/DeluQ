// The hosted engine is built with the flags the Deluge's firmware is built with (deluge/CMakeLists.txt) that change what
// its code computes: -fsigned-char, which matters on ARM, where char is otherwise unsigned, and -ffast-math, on
// ARM only (../firmware/CMakeLists.txt says why). The host's own code keeps strict floating point.
#include "CppUTest/TestHarness.h"
#include "engine_build_flags.h"
#include <cmath>
#include <limits>

TEST_GROUP(BuildFlags){};

TEST(BuildFlags, TheEnginesCharIsSignedAsOnTheDeluge) {
	CHECK_TRUE(engine_build_flags::charIsSigned());
}

TEST(BuildFlags, TheHostsCharIsTheEnginesChar) {
	// The engine's headers are compiled into both, so a char means the same in both.
	CHECK_EQUAL(engine_build_flags::charIsSigned(), std::numeric_limits<char>::is_signed);
}

TEST(BuildFlags, TheEngineIsBuiltWithFastMathAsOnTheDeluge) {
#ifdef __arm__
	CHECK_TRUE(engine_build_flags::fastMath());
#else
	CHECK_FALSE(engine_build_flags::fastMath());
#endif
}

TEST(BuildFlags, TheHostsOwnCodeStillTellsInfinityAndNaNApart) {
	// DeluQ runs for std::numeric_limits<double>::infinity() seconds and asks std::isfinite() of its options.
	double volatile const infinity = std::numeric_limits<double>::infinity();
	double volatile const nan = std::numeric_limits<double>::quiet_NaN();
	CHECK_FALSE(std::isfinite(infinity));
	CHECK_TRUE(std::isnan(nan));
}
