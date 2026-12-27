// HAZE's own tests (deluge/hosted/haze/haze_tests.cpp), where CI runs them: on x86, and as armhf the few that say the sound is
// the same there.
#include "CppUTest/TestHarness.h"

int hazeTests(bool few);

TEST_GROUP(HazeTexture){};

TEST(HazeTexture, ItsOwnTests) {
#if defined(__arm__)
	CHECK_EQUAL(0, hazeTests(true));
#else
	CHECK_EQUAL(0, hazeTests(false));
#endif
}
