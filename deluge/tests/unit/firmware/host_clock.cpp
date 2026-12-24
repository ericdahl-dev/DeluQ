// The OS timers (RZA1/ostm), which the firmware's task scheduler keeps its clock on, on a Linux host: timer 0 free-runs
// at the Deluge's 33.33 MHz (DELUGE_CLOCKS_PER), wrapping at 32 bits, on the host clock (host_time.h). The scheduler
// reads it through getTimerValue() (task_scheduler.cpp), so its getSystemTime() and getSystemTicks() are real time.
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "host_time.h"
#include "simulated_time.h"
#include <cstdint>
extern "C" {
#include "RZA1/ostm/ostm.h"
}

namespace {
constexpr int kTimers = 2;
uint64_t (*simulated)() = nullptr; // host_os_timers::setClock()'s; null: the host clock
uint64_t ticksNow() {
	return simulated != nullptr ? simulated() : host_time::now();
}
// What each timer read when it was last set, and the host's ticks then; a stopped timer holds its value.
uint32_t setTo[kTimers] = {};
uint64_t setAt[kTimers] = {};
bool enabled[kTimers] = {};
} // namespace

namespace host_os_timers {
void setClock(uint64_t (*ticks)()) {
	for (int t = 0; t < kTimers; t++) {
		setTo[t] = getTimerValue(t);
	}
	simulated = ticks;
	for (uint64_t& at : setAt) {
		at = ticksNow();
	}
}
} // namespace host_os_timers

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
