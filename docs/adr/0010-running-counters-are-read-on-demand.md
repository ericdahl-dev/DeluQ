# 0010: The running clocks' counters are worked out as the firmware reads them; no thread publishes them

Date: 2026-12-24. Dex c8q0e5fy and r9n03gd8. Supersedes ADR 0003, and the second half of ADR 0002's decision (its
first half, interrupt dispatch on the firmware's thread, stands).

## Context

ADR 0002 took the firmware's reads of the MTU2 timers' counters (`*TCNT[timer]`) for plain memory reads that the host
can't intercept, so a real-time thread woke 10,000 times a second to keep that memory current: 4.5 to 4.9% of a core on
the UNO Q, with rules for catching up after a hold-off (ADR 0003).

The reads can be intercepted. The firmware reads the counters only through `TCNT`, a name from `RZA1/mtu/mtu.h`, and the
hosted build already has a header of its own in front of that one. And few reads are left. Everything in `deluq` that
reads a running clock's counter:

| Reader | When |
| --- | --- |
| `PIC::read(timeout)` (`drivers/pic/pic.h`), from `host_main::boot()` | once, at start-up; the answer already waits |
| `seedRandom()` (`util/functions.cpp`) | a new song, and a save that adds a number to its name |
| `OLED::freezeWithError()` (`hid/display/oled.cpp`) | linked, never called: the host has its own freeze screen |

`delayMS()` and `delayUS()`, which the thread was for, aren't linked into `deluq` at all. The scheduler, the engine's
render costs and the MIDI output are timed by the OS timer, which has always read the host clock when asked.

## Decision

- **`TCNT`, in the hosted build, is a call** (`host/RZA1/mtu/mtu.h`): it writes each running clock's counter as the host
  clock has it at that moment, then gives the counters' table. A busy-wait sees time pass because it looks. No engine
  file changes, and the thread, its catch-up rules and their tests are gone. The stepped host clock works the same way.
- **`delayMS()` is the host's own** (`host_time.cpp`; upstream's is moved aside at compile time, as
  `delugeDealloc()` is): it waits until the host clock has passed its end. Upstream's ends only if it looks while the slow
  counter is within 8 counts (about 245 us) past the end, so a thread held off just then waited another 2 s.

## Consequences

- One real-time thread fewer, and no wake-ups when nothing reads a counter.
- `TCNT` is for the firmware's thread only, as it already was for the firmware: two threads reading at once could each see
  the other's slightly older count.
- A read of a counter's register by its own name (`MTU2.TCNT_0`) isn't brought up to date. Upstream has those only in
  timings that are commented or compiled out. An upstream change that reads one in earnest would see a counter that
  stands still, or jumps when something else reads `TCNT`.
- `PIC::read()`'s and the freeze screen's waits compare elapsed counts, so a hold-off makes them late by about its own
  length. `delayUS()` compares signed, and is safe up to 63 ms; nothing calls it.
