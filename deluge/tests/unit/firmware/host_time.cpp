// The host's time (host_time.h), in every profile (the common host library): the Deluge's timers and interrupts on the
// host clock. The MTU2 timers' registers are in the host's memory (host/RZA1/mtu/mtu.h): the running clocks main.c
// sets up count from the host clock, each time the firmware reads one; an interrupt timer (main.c's MIDI and gate
// output timer) counts, while the firmware has it started, each time interrupts are dispatched, and its compare match
// calls the handler registered for it (RZA1/intc), on the dispatching thread.
#include "host_time.h"
#include "host_clock_adapter.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "timers_interrupts/timers_interrupts.h"
#include "util/cfunctions.h"
#include <array>
#include <cstdint>
extern "C" {
#include "RZA1/intc/devdrv_intc.h"
#include "deluge/drivers/mtu/mtu.h"
}
// Here, the registers' own table: the firmware's TCNT (host/RZA1/mtu/mtu.h) comes back to this file.
#undef TCNT

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
extern "C" {
// The timers' registers.
struct st_mtu2 host_mtu2 = {};
// Interrupt nesting (RZA1/intc): non-zero while a handler runs.
volatile uint32_t intc_func_active = 0;
}

namespace {
constexpr int kTimers = 5;
// A running clock: the host clock when it started, and its prescaler, 0 while it isn't running.
struct RunningClock {
	uint64_t startedAt;
	uint32_t prescale;
};
std::array<RunningClock, kTimers> runningClocks{};

// An interrupt timer (setupTimerWithInterruptHandler()): its prescaler (0 if it isn't one), the host clock when
// interrupts were last dispatched, and the P0 ticks since then short of a count.
struct InterruptTimer {
	uint64_t prescale;
	uint64_t countedTo;
	uint64_t remainder;
};
std::array<InterruptTimer, kTimers> interruptTimers{};

// The interrupt controller: each interrupt's handler, and whether it's enabled.
std::array<void (*)(uint32_t), INTC_ID_TOTAL> handlers{};
std::array<bool, INTC_ID_TOTAL> enabled{};

constexpr uint8_t kTGFA = 0x01; // TSR: compare match A
constexpr uint8_t kTGIEA = 0x01; // TIER: compare match A's interrupt

// Counts a started interrupt timer on to the host clock. As main.c sets each one up, it clears at its compare match:
// it reads TGRA for one count, then 0, and counts on, a period of TGRA + 1 counts. The MTU2's compare match comes at
// the last state in which TCNT and TGRA match, so TGFA is flagged as the count after TGRA clears TCNT to 0, not as
// TCNT reaches TGRA.
void count(int t, uint64_t at) {
	InterruptTimer& timer = interruptTimers[t];
	const uint64_t ticks = timer.remainder + (at - timer.countedTo);
	timer.countedTo = at;
	if ((MTU2.TSTR & timerCST[t]) == 0) {
		return;
	}
	timer.remainder = ticks % timer.prescale;
	uint64_t counts = ticks / timer.prescale;
	if (counts == 0) {
		return;
	}
	const uint16_t from = *TCNT[t];
	const uint16_t match = *TGRA[t];
	const uint64_t toMatch = (uint16_t)(match - from); // counts until it reads TGRA, through 16 bits' wrap
	if (counts <= toMatch) {
		*TCNT[t] = (uint16_t)(from + counts);
		return;
	}
	// The count after TGRA is the compare match: it clears TCNT to 0 and flags it; then 1, 2, ... TGRA, 0, ...
	*TSR[t] |= kTGFA;
	*TCNT[t] = (uint16_t)((counts - toMatch - 1) % (match + 1ULL));
}
} // namespace
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

namespace host_time::adapter {
void resetTimers() {
	runningClocks = {};
	interruptTimers = {};
	handlers = {};
	enabled = {};
	host_mtu2 = {};
}
} // namespace host_time::adapter

namespace host_time {
void dispatchInterrupts() {
	if (intc_func_active != 0) {
		return;
	}
	const uint64_t at = now();
	for (int t = 0; t < kTimers; t++) {
		if (interruptTimers[t].prescale == 0) {
			continue;
		}
		count(t, at);
		const uint16_t id = INTC_ID_TGIA[t];
		if ((*TSR[t] & kTGFA) != 0 && (*TIER[t] & kTGIEA) != 0 && enabled[id] && handlers[id] != nullptr) {
			intc_func_active++;
			handlers[id](INTC_EDGE_TRIGGER);
			intc_func_active--;
		}
	}
}
} // namespace host_time

// The firmware's names (OSLikeStuff/timers_interrupts, RZA1/intc).
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// A timer counting from now, at the host clock's rate over preScale, wrapping at 16 bits. Once set up it counts
// whatever TSTR says: main.c never stops a running clock, so only the interrupt timers heed it.
void setupRunningClock(int timer, int preScale) {
	runningClocks[timer] = {.startedAt = host_time::now(), .prescale = (uint32_t)preScale};
	enableTimer(timer);
}
// Every running clock's counter as the host clock has it now, then the counters' table. The clocks stay in step with
// each other, as one read brings them all up to the same moment.
volatile uint16_t* const* host_timer_counters(void) {
	const uint64_t at = host_time::now();
	for (int t = 0; t < kTimers; t++) {
		const RunningClock& clock = runningClocks[t];
		if (clock.prescale != 0) {
			*TCNT[t] = (uint16_t)((at - clock.startedAt) / clock.prescale);
		}
	}
	return TCNT;
}
// In place of upstream's own (util/cfunctions.c), which ends only if it looks while the slow counter is within 8 counts
// (about 245 us) past its end: a thread held off as it should end waits another 2 s, and a Linux host's can be (ADR 0010).
void delayMS(uint32_t ms) {
	const uint64_t until = host_time::now() + (uint64_t)ms * DELUGE_CLOCKS_PER / 1000;
	while (host_time::now() < until) {}
}
// An interrupt timer, stopped, which clears at its compare match A and interrupts with the handler then.
void setupTimerWithInterruptHandler(int timerNo, int scale, void (*handler)(uint32_t intSense), uint8_t priority) {
	disableTimer(timerNo);
	*TCNT[timerNo] = 0;
	timerClearCompareMatchTGRA(timerNo);
	timerEnableInterruptsTGRA(timerNo);
	interruptTimers[timerNo] = {.prescale = (uint64_t)scale, .countedTo = host_time::now(), .remainder = 0};
	R_INTC_RegistIntFunc(INTC_ID_TGIA[timerNo], handler);
	R_INTC_SetPriority(INTC_ID_TGIA[timerNo], priority);
}

int32_t R_INTC_RegistIntFunc(uint16_t int_id, void (*func)(uint32_t int_sense)) {
	handlers[int_id] = func;
	return 0;
}
int32_t R_INTC_Enable(uint16_t int_id) {
	enabled[int_id] = true;
	return 0;
}
int32_t R_INTC_Disable(uint16_t int_id) {
	enabled[int_id] = false;
	return 0;
}
// One interrupt at a time: priorities order nothing.
int32_t R_INTC_SetPriority(uint16_t /*int_id*/, uint8_t /*priority*/) {
	return 0;
}
}
// NOLINTEND(readability-identifier-naming)
