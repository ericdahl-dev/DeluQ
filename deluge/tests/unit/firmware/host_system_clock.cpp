// The scheduler's clock for the engine profile, which runs the audio engine without the firmware's scheduler: the
// free-running system timer (DELUGE_CLOCKS_PER ticks a second, wrapping), from the host's monotonic clock. The
// headless profile's is the firmware's scheduler's own, on host_clock.cpp's timer.
#include "OSLikeStuff/scheduler_api.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include <cstdint>
#include <ctime>

namespace {
timespec startTime{};
}

extern "C" {
uint32_t getSystemTicks() {
	timespec now{};
	clock_gettime(CLOCK_MONOTONIC, &now);
	double seconds = (double)(now.tv_sec - startTime.tv_sec) + 1e-9 * (double)(now.tv_nsec - startTime.tv_nsec);
	return (uint32_t)(uint64_t)(seconds * DELUGE_CLOCKS_PER);
}
double getSystemTime() {
	timespec now{};
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)(now.tv_sec - startTime.tv_sec) + 1e-9 * (double)(now.tv_nsec - startTime.tv_nsec);
}
// The scheduler's statistics, which it keeps of the tasks it runs: none run here.
void ignoreForStats() {
}
}

// Started with the program, so the timer counts from (about) zero as the Deluge's does from boot.
[[gnu::constructor]] static void startClock() {
	clock_gettime(CLOCK_MONOTONIC, &startTime);
}
