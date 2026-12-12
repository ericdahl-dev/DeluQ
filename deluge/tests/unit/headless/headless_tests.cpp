// The firmware run headless on a Linux host (DELUGE_HOST_MAIN_LOOP): its start-up, its task scheduler, its card and
// its songs, through the firmware's own interfaces.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "host_main.h"
#include "leak_checks.h"
#include "model/song/song.h"
#include <cstdio>

extern Song* currentSong;

TEST_GROUP(HeadlessBoot){};

// Start-up completes with no hardware, and leaves the firmware a song to work on.
TEST(HeadlessBoot, LeavesACurrentSong) {
	host_main::boot();
	CHECK(currentSong != nullptr);
}

int main(int argc, char** argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash must not swallow what was printed
	firmware_host::exitWithoutDestroyingTheFirmware(CommandLineTestRunner::RunAllTests(argc, argv));
}
