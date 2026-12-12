// The real host clock (host_time.h), for the engine and headless profiles: the host's monotonic clock, from when the
// program started, as the Deluge's timers count from boot.
#include "host_clock_adapter.h"
#include "host_time.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include <ctime>

namespace {
uint64_t nanoseconds() {
	timespec at{};
	clock_gettime(CLOCK_MONOTONIC, &at);
	return (uint64_t)at.tv_sec * 1000000000ULL + (uint64_t)at.tv_nsec;
}
const uint64_t startedAt = nanoseconds(); // NOLINT(cert-err58-cpp)
} // namespace

namespace host_time {
uint64_t now() {
	// DELUGE_CLOCKS_PER is 33,330,000: 3,333 ticks every 100 microseconds, exactly.
	return (nanoseconds() - startedAt) * (DELUGE_CLOCKS_PER / 10000) / 100000;
}
} // namespace host_time

namespace host_time::adapter {
void runningClocksStarted() {
}
} // namespace host_time::adapter
