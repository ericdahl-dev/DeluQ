// The Codec ring's counts read by other threads while the player adds to them, as the engine's status line, the HDMI
// mirror's publisher and the tests do. Under ThreadSanitizer, any data race between them stops the run.
#include "CppUTest/TestHarness.h"
#include "drivers/ssi/ssi.h"
#include "host_audio.h"
#include <atomic>
#include <cerrno>
#include <thread>
#include <unistd.h>

TEST_GROUP(CodecRingThreads){};

TEST(CodecRingThreads, TheStatsAreReadWhileThePlayerPlays) {
	CHECK(host_audio::start("null"));
	size_t last = 0;
	for (int i = 0; i < 200; i++) {
		host_audio::Stats const stats = host_audio::getStats();
		CHECK(stats.periods >= last); // never back
		last = stats.periods;
		CHECK_EQUAL(0u, stats.underruns);
		usleep(500);
	}
	host_audio::stop();
	CHECK(last > 0);
}
