# 0003: The running clocks' publisher runs at SCHED_FIFO 1 and catches up in steps delayMS() can't skip, sleeping
# between them

**Superseded by ADR 0010 (2026-12-24): there is no publisher any more.**

Date: 2026-12-12 (revised the same day: sleeping between catch-up steps). Changes part of ADR 0002 (its "ordinary
thread" and its ~240 us consequence).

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

- The publisher sets itself to **SCHED_FIFO priority 1**, the lowest real-time priority: below the audio thread (80)
  and, where the kernel threads an interrupt, its thread (50), above every ordinary thread. (The UNO Q's kernel,
  7.0.0 `SMP PREEMPT`, not PREEMPT_RT, has no `threadirqs` on its command line: only the drivers that ask for threaded
  handlers have interrupt threads at 50; every other interrupt runs as a hard interrupt, above any thread.) Without
  the right to it (no rtprio limit) it stays ordinary and says so once on stderr. Measured at FIFO 1: moves of 8 or
  more counts down from ~1,500 to 18-80 in 10 s, gaps over 1 ms from ~900 to 1-5, the counter behind by more than 8
  counts 0.00-0.06% of the time.
- After a hold-off the publisher **catches up in steps** of at most 7 counts of the slowest running clock
  (`host_time::adapter::largestPublishingStep()`, the steps from `nextPublished()`, which first skips whole wraps of the
  slow counter after a stall of seconds), **sleeping about 30 us after each** (`clock_nanosleep`). No single publish
  moves the slow counter 8 counts or more, so a poller that reads it at least once per step never sees it skip
  `delayMS()`'s window. A step lasts the real sleep, ~55-105 us measured on the UNO Q, under the ~215 us it publishes,
  so the counter gains on the host clock: a 6 ms hold-off takes ~2-6 ms to catch up. A sleep of half a step or
  more (~107 us) would catch up too slowly; the rest of that catch-up then spins about 10 us a step instead.
  `publishRunningClocks()` takes the host clock time to publish. `host_time::publisherStats()` says whether the
  publisher got real-time priority (the headless tests print it, and a plain "counter publisher NOT real-time" if not),
  its catch-ups, its longest step and the catch-ups that fell back to spinning.
- Sleeping, not spinning, matters when the poller shares the publisher's core: the publisher preempts it there, so a
  spinning catch-up holds it off throughout and it sees one big move, the skip the steps were for. With a SCHED_FIFO 2
  thread holding both off 2 ms every 20 ms on one core, the poller's first read after a hold-off was 8+ counts on
  after ~45% of 150 hold-offs with a 10 us spin, ~27% with a 10 us sleep, 0-6% with 30 us, 1-5% with 20 or 50 us,
  1-2% with 80 us (whose steps then often exceeded half a step). The rest are other ordinary threads on that core
  holding the poller off past a step, which the publisher can't prevent.

Rejected: bounded steps alone (the counter still lags at the start, so waits still end early, and an ordinary
publisher catches up often); FIFO 1 alone (still 18-80 skips in 10 s, each a ~0.1% chance of a 2 s wait); a higher
real-time priority (above any interrupt threads, for little left to gain); a spinning publisher (a whole core); a spin
between catch-up steps (see above); pinning the publisher away from the firmware's thread (the firmware's thread
would lose a core it may need, and other ordinary threads hold the poller off anyway).

## Consequences

- What the code guarantees: no single publish moves the slow counter 8 counts or more. Whether a `delayMS()` sees every
  step depends on its thread running between them. A wait still runs on for a wrap (~2 s) if the firmware's thread is
  held off across the window: by anything above the publisher, or, on the publisher's core, by the publisher's steps
  together with other ordinary threads (measured above: up to ~6% of hold-offs on a shared core), as on the Deluge an
  interrupt longer than ~240 us would. On separate cores, 0 skips of the window in 3 s polls (~2.4 million reads).
- A wait can still end early if a rare hold-off of the FIFO 1 publisher (up to ~2-4 ms measured) falls at its start:
  1 of 25 `delayMS(10)` waits measured under load took 8.51 ms, the rest 10.04-10.23 ms. The board test allows two
  early waits in five; at ~4% a wait, three or more in five is ~0.06% a run (assuming independent waits), the
  expected rate of that test failing under such load (allowing one, it failed ~1.5% of runs).
- The publisher wakes 10,000 times a second at a real-time priority: 4.5-4.9% of one core measured on the UNO Q
  (its scheduler statistics over 3 s polls), 4.6% earlier during a scheduler run with audio (0 underruns). It takes no
  lock and preempts only ordinary threads: a few us for each publish, and, during a catch-up, a few us for each step
  every ~55-105 us; catching up after a 2 ms hold-off is about 10-15 steps, estimated at ~0.1 ms of CPU (~5% of the
  hold-off), not measured apart.
