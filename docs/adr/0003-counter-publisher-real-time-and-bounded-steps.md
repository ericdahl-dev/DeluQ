# 0003: The running clocks' publisher runs at SCHED_FIFO 1 and catches up in steps delayMS() can't skip

Date: 2026-12-12. Changes part of ADR 0002 (its "ordinary thread" and its ~240 us consequence).

## Context

ADR 0002 has the real host clock's adapter publish the running clocks' counters from an ordinary (SCHED_OTHER) thread
every 100 us. `delayMS()` (`util/cfunctions.c`) reads the slow counter once at its start, then spins until
`(uint16_t)(TCNT - stop) < 8`: it ends only while the counter reads one of the 8 counts (~240 us) from its end. A
counter left behind at the start makes the wait return early by that much; a counter that moves 8 or more counts at
once past the window makes it run on for one more 16-bit wrap (65,536 counts, ~2.01 s).

With Eric's desktop on the UNO Q (an xfce4-terminal and btop, ~60-75% of a core, Xorg too) the ordinary publisher was
held off for milliseconds about 100 times a second. Measured over 10 s by a poller reading the slow counter as
`delayMS()` does: ~1,500 moves of 8 or more counts while the poller itself kept running, ~900 gaps over 1 ms, the
longest 6-15 ms; the counter more than 8 counts behind 13.8% of the time. `delayMS(10)` took 8.22-9.79 ms, and
2023 ms (one wrap). The poller's own hold-offs were rare (3-26 over 240 us in 10 s): the publisher was the cause.

## Decision

- The publisher sets itself to **SCHED_FIFO priority 1**, the lowest real-time priority: below the kernel's interrupt
  threads (50) and the audio thread (80), above every ordinary thread. Without the right to it (no rtprio limit) it
  stays ordinary and says so once on stderr. Measured at FIFO 1: moves of 8 or more counts down from ~1,500 to 18-80
  in 10 s, gaps over 1 ms from ~900 to 1-5, the counter behind by more than 8 counts 0.00-0.06% of the time.
- After a hold-off the publisher **catches up in steps** of at most 7 counts of the slowest running clock
  (`host_time::adapter::largestPublishingStep()`), leaving each for 10 us (a spin), so a poller that keeps running
  reads every step and the counter never skips `delayMS()`'s window, however long the hold-off. Catching up after a
  6 ms hold-off takes ~0.3 ms. `publishRunningClocks()` takes the host clock time to publish.

Rejected: bounded steps alone (the counter still lags at the start, so waits still end early, and an ordinary
publisher catches up often); FIFO 1 alone (still 18-80 skips in 10 s, each a ~0.1% chance of a 2 s wait); a higher
real-time priority (above the kernel's interrupt threads, for little left to gain); a spinning publisher (a whole
core).

## Consequences

- No `delayMS()` runs on for a wrap because of the publisher. It still can if the firmware's own thread is held off
  across the window (an ordinary thread, as on the Deluge an interrupt longer than ~240 us would).
- A wait can still end early if a rare hold-off of the FIFO 1 publisher (up to ~2-4 ms measured) falls at its start:
  1 of 25 `delayMS(10)` waits measured under load took 8.51 ms, the rest 10.04-10.23 ms. The board test allows one
  early wait in five.
- The publisher wakes 10,000 times a second at a real-time priority: 4.6% of one core measured on the UNO Q during a
  scheduler run with audio (0 underruns). It takes no lock and preempts only ordinary threads, for a few us at a time.
