// The host's time (host_time.cpp): one host clock, which every counter the firmware can see comes from, and interrupt
// dispatch, which calls the firmware's interrupt handlers when their timers are due. The firmware reaches it through
// its own interfaces (the MTU2 timers' registers, RZA1/intc's R_INTC_*, setupRunningClock(),
// setupTimerWithInterruptHandler(), the OS timer); this is the host's side.
#pragma once
#include <cstdint>

namespace host_time {
// The host clock: how far it has run since the program started, in ticks of the Deluge's peripheral clock (P0,
// DELUGE_CLOCKS_PER a second), which its timers count. Each executable links one adapter: the real host clock
// (host_clock_real.cpp, the host's monotonic clock) or the stepped host clock (host_clock_stepped.cpp, which moves only
// when a test steps it).
uint64_t now();

// Interrupt dispatch: brings each interrupt timer the firmware has started up to the host clock, and calls the handler
// of each interrupt that is then due and enabled, on the calling thread, as the Deluge's interrupt controller would.
// A handler's own call (e.g. through a clock read) dispatches nothing: interrupts don't nest.
void dispatchInterrupts();

// The stepped host clock's (host_clock_stepped.cpp; an executable on the real one doesn't link):
// moves the clock on by this many P0 ticks, then dispatches interrupts.
void step(uint64_t ticks);
// From now on, each read of the clock (now()) also moves it on by this many P0 ticks, dispatching nothing: time passing
// while the firmware busy-waits, a big step being its thread held off between two looks. 0, as at the start: none.
void stepEachRead(uint64_t ticks);
// Back to 0, with every timer and interrupt as before start-up set any up: what a test leaves behind for the next.
void reset();
} // namespace host_time
