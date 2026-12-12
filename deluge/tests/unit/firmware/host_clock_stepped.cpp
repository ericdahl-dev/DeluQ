// The stepped host clock (host_time.h), for the instrument profile: it moves only when a test steps it, so time stands
// still for the firmware unless a test moves it, e.g. encoder acceleration takes each turn as a slow one, and the MIDI
// output, which times what it sends, sends at the same moment each time.
#include "host_clock_adapter.h"
#include "host_time.h"

namespace {
uint64_t clock = 0; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
}

namespace host_time {
uint64_t now() {
	return clock;
}
void step(uint64_t ticks) {
	clock += ticks;
	adapter::publishRunningClocks();
	dispatchInterrupts();
}
void reset() {
	clock = 0;
	adapter::resetTimers();
}
} // namespace host_time

namespace host_time::adapter {
// The running clocks' counters move only when the clock does (step()).
void runningClocksStarted() {
}
} // namespace host_time::adapter
