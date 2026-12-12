// The scheduler's clock for the profiles that don't build the firmware's scheduler (instrument, engine): the
// free-running system timer (DELUGE_CLOCKS_PER ticks a second, wrapping), from the host clock (host_time.h): stepped in
// the instrument profile, where time stands still unless a test moves it, and real in the engine profile. The
// headless profile's is the firmware's scheduler's own, on host_clock.cpp's timer.
#include "OSLikeStuff/scheduler_api.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "host_time.h"
#include <cstdint>

extern "C" {
uint32_t getSystemTicks() {
	return (uint32_t)host_time::now();
}
double getSystemTime() {
	return (double)host_time::now() / DELUGE_CLOCKS_PER;
}
// The scheduler's statistics, which it keeps of the tasks it runs: none run here.
void ignoreForStats() {
}
}
