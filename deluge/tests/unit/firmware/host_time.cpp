// The host's time (host_time.h), in every profile (the common host library): the Deluge's timers and interrupts on the
// host clock. The MTU2 timers' registers are in the host's memory (host/RZA1/mtu/mtu.h): the running clocks main.c
// sets up count from the host clock, published by the clock's adapter; an interrupt timer (main.c's MIDI and gate
// output timer) counts, while the firmware has it started, each time interrupts are dispatched, and its compare match
// calls the handler registered for it (RZA1/intc), on the dispatching thread.
#include "host_time.h"
#include "host_clock_adapter.h"
#include "timers_interrupts/timers_interrupts.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
extern "C" {
#include "RZA1/intc/devdrv_intc.h"
#include "deluge/drivers/mtu/mtu.h"
}

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
extern "C" {
// The timers' registers.
struct st_mtu2 host_mtu2 = {};
// Interrupt nesting (RZA1/intc): non-zero while a handler runs.
volatile uint32_t intc_func_active = 0;
}

namespace {
constexpr int kTimers = 5;
// A running clock: the host clock when it started, and its prescaler, 0 while it isn't running. The adapter may publish
// from another thread: the prescaler is stored last and loaded first, so a clock it sees running has its start, and
// the host clock it reads after that is no earlier than the start.
struct RunningClock {
	std::atomic<uint64_t> startedAt;
	std::atomic<uint32_t> prescale;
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
void publishRunningClocks(uint64_t at) {
	for (int t = 0; t < kTimers; t++) {
		const RunningClock& clock = runningClocks[t];
		const uint32_t prescale = clock.prescale.load(std::memory_order_acquire);
		if (prescale == 0) {
			continue;
		}
		const uint64_t startedAt = clock.startedAt.load(std::memory_order_relaxed);
		const uint64_t counted = at > startedAt ? (at - startedAt) / prescale : 0; // 0 if it started after at
		// One aligned halfword store, which the firmware's plain reads see whole (ADR 0002).
		__atomic_store_n(TCNT[t], (uint16_t)counted, __ATOMIC_RELAXED);
	}
}
uint64_t largestPublishingStep() {
	uint64_t slowest = 0;
	for (const RunningClock& clock : runningClocks) {
		slowest = std::max<uint64_t>(slowest, clock.prescale.load(std::memory_order_acquire));
	}
	return 7 * slowest;
}
uint64_t nextPublished(uint64_t published, uint64_t to, uint64_t step) {
	if (step == 0) {
		return to;
	}
	// A step is 7 slow counts: whole wraps of the slow counter (65,536 counts) leave every running counter as it reads,
	// as every running clock's prescaler divides the slow one's, so a stall of seconds isn't stepped through.
	const uint64_t wrap = step / 7 * 65536;
	published += (to - published) / wrap * wrap;
	return to - published > step ? published + step : to;
}
void resetTimers() {
	for (RunningClock& clock : runningClocks) {
		clock.prescale.store(0, std::memory_order_relaxed);
		clock.startedAt.store(0, std::memory_order_relaxed);
	}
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
	runningClocks[timer].startedAt.store(host_time::now(), std::memory_order_relaxed);
	runningClocks[timer].prescale.store((uint32_t)preScale, std::memory_order_release);
	enableTimer(timer);
	host_time::adapter::runningClocksStarted();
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
