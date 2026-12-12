// The OS timers (RZA1/ostm), which the firmware's task scheduler keeps its clock on, on a Linux host: timer 0 free-runs
// at the Deluge's 33.33 MHz (DELUGE_CLOCKS_PER), wrapping at 32 bits, from the host's monotonic clock. The scheduler
// reads it through getTimerValue() (task_scheduler.cpp), so its getSystemTime() and getSystemTicks() are real time.
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include <cstdint>
#include <ctime>
extern "C" {
#include "RZA1/ostm/ostm.h"
}

namespace {
constexpr int kTimers = 2;
uint64_t ticksNow() {
	timespec now{};
	clock_gettime(CLOCK_MONOTONIC, &now);
	uint64_t ns = (uint64_t)now.tv_sec * 1000000000ULL + (uint64_t)now.tv_nsec;
	return ns / 1000 * (DELUGE_CLOCKS_PER / 1000) / 1000; // microseconds times ticks per microsecond
}
// What each timer read when it was last set, and the host's ticks then; a stopped timer holds its value.
uint32_t setTo[kTimers] = {};
uint64_t setAt[kTimers] = {};
bool enabled[kTimers] = {};
} // namespace

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void enableTimer(int timerNo) {
	if (!enabled[timerNo]) {
		setAt[timerNo] = ticksNow();
		enabled[timerNo] = true;
	}
}
void disableTimer(int timerNo) {
	setTo[timerNo] = getTimerValue(timerNo);
	enabled[timerNo] = false;
}
bool isTimerEnabled(int timerNo) {
	return enabled[timerNo];
}
void setOperatingMode(int /*timerNo*/, enum OSTimerOperatingMode /*mode*/, bool /*enable_interrupt*/) {
}
void setTimerValue(int timerNo, uint32_t timerValue) {
	setTo[timerNo] = timerValue;
	setAt[timerNo] = ticksNow();
}
uint32_t getTimerValue(int timerNo) {
	if (!enabled[timerNo]) {
		return setTo[timerNo];
	}
	return setTo[timerNo] + (uint32_t)(ticksNow() - setAt[timerNo]);
}
}
// NOLINTEND(readability-identifier-naming)
