// The stepped host clock (host_time.h), for the instrument profile: it moves only when a test steps it, so time stands
// still for the firmware unless a test moves it, e.g. encoder acceleration takes each turn as a slow one, and the MIDI
// output, which times what it sends, sends at the same moment each time.
#include "host_clock_adapter.h"
#include "host_time.h"

namespace {
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
uint64_t ticksSinceStart = 0;
uint64_t ticksEachRead = 0; // stepEachRead()'s
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
}

namespace host_time {
uint64_t now() {
	const uint64_t at = ticksSinceStart;
	ticksSinceStart += ticksEachRead;
	return at;
}
void step(uint64_t ticks) {
	ticksSinceStart += ticks;
	dispatchInterrupts();
}
void stepEachRead(uint64_t ticks) {
	ticksEachRead = ticks;
}
void reset() {
	ticksSinceStart = 0;
	ticksEachRead = 0;
	adapter::resetTimers();
}
} // namespace host_time
