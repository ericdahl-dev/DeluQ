// The host clock (../unit/firmware/host_time.h) for ThreadTests: the monotonic clock in the Deluge's timer ticks. Not the
// real one (host_clock_real.cpp), which picks its counter at start-up and says which.
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "host_time.h"
#include <chrono>

uint64_t host_time::now() {
	auto const elapsed = std::chrono::steady_clock::now().time_since_epoch();
	return (uint64_t)(std::chrono::duration<double>(elapsed).count() * DELUGE_CLOCKS_PER);
}
