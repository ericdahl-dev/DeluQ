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
// moves the clock on by this many P0 ticks, brings the running clocks' counters up to it, then dispatches interrupts.
void step(uint64_t ticks);
// Back to 0, with every timer and interrupt as before start-up set any up: what a test leaves behind for the next.
void reset();

// The real host clock's (host_clock_real.cpp; an executable on the stepped one doesn't link): what the thread that
// publishes the running clocks' counters (ADR 0003) has done.
struct PublisherStats {
	bool started = false;  // start-up started the running clocks, and the publisher has set its priority
	bool realtime = false; // it got SCHED_FIFO 1; else it's an ordinary thread
	uint64_t catchUps = 0; // times it found the host clock more than a step on from what it last published
	int thread = 0;        // its Linux thread ID (gettid()), e.g. to pin it to a core
	double longestStepMicroseconds = 0; // the longest a catch-up step's sleep took
	uint64_t spunCatchUps = 0; // catch-ups that spun their remaining steps, a sleep having taken half a step or more
};
PublisherStats publisherStats();
} // namespace host_time
