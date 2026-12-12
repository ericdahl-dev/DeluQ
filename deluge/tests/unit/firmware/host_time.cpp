// The host's time (host_time.h), in every profile (the common host library): the Deluge's timers and interrupts on the
// host clock. The MTU2 timers' registers are in the host's memory (host/RZA1/mtu/mtu.h): the running clocks main.c
// sets up count from the host clock.
#include "host_time.h"
#include "host_clock_adapter.h"
#include "timers_interrupts/timers_interrupts.h"
#include <array>
#include <cstdint>
extern "C" {
#include "RZA1/mtu/mtu.h"
}

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
extern "C" {
// The timers' registers.
struct st_mtu2 host_mtu2 = {};
}

namespace {
constexpr int kTimers = 5;
// A running clock: its prescaler, and the host clock when it started; 0 while it isn't running.
struct RunningClock {
	uint64_t prescale;
	uint64_t startedAt;
};
std::array<RunningClock, kTimers> runningClocks{};
} // namespace
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

namespace host_time::adapter {
void publishRunningClocks() {
	const uint64_t at = now();
	for (int t = 0; t < kTimers; t++) {
		if (runningClocks[t].prescale != 0) {
			*TCNT[t] = (uint16_t)((at - runningClocks[t].startedAt) / runningClocks[t].prescale);
		}
	}
}
void resetTimers() {
	runningClocks = {};
	host_mtu2 = {};
}
} // namespace host_time::adapter

// The firmware's names (OSLikeStuff/timers_interrupts).
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// A timer counting from now, at the host clock's rate over preScale, wrapping at 16 bits.
void setupRunningClock(int timer, int preScale) {
	runningClocks[timer] = {.prescale = (uint64_t)preScale, .startedAt = host_time::now()};
	enableTimer(timer);
	host_time::adapter::runningClocksStarted();
}
}
// NOLINTEND(readability-identifier-naming)
