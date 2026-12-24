# 0009: The firmware's thread runs at SCHED_FIFO 40 while the main loop runs, and a guard makes it ordinary if it spins

Date: 2026-12-17.

## Context

Since engine patch 0006 the firmware's main loop sleeps when nothing is due, instead of keeping a core of the UNO Q
busy. As an ordinary (SCHED_OTHER) thread it then shares its core with whatever else wakes there, and the kernel
preempts it halfway through the audio routine: the routine's worst call went from 0.25-0.9 ms to 0.8-4.4 ms. The
Deluge has nothing that could: there, only interrupts come before the audio routine.

Not all of the firmware sleeps. `TaskManager::yield()`'s idle loop (while a song loads, on the recorder's screen, with
a pad held) still polls without the idle hook, `delayMS()` spins, and the engine isn't ours to patch for this (ADR
0006). A real-time thread that polls keeps every ordinary thread off its core for as long as it polls.

## Decision

- `host_main::run()` makes its thread **SCHED_FIFO priority 40** while it runs, and puts its earlier policy back when it
  returns (`host_realtime.h`). The order of all threads, highest first:

  | Thread | Policy |
  | --- | --- |
  | the sound card's (`codec_ring.cpp`), which stands for the DMA | FIFO 80 |
  | the kernel's threaded interrupts (the card reader's, the USB PHY's) | FIFO 50 |
  | the firmware's | FIFO 40 |
  | PipeWire's | RR 20 |
  | the counter publisher (ADR 0003; removed 2026-12-24, ADR 0010) | FIFO 1 |
  | the surface runner, the Push 2's display, the HDMI mirror, everything else | ordinary |

  40, not 70: the firmware waits for what the interrupt threads do, so it must never starve them.
- It is set with **SCHED_RESET_ON_FORK**, so a thread started from a task is ordinary unless it asks for more.
- **The spin guard.** The kernel counts the CPU time a real-time thread uses without blocking. Past the soft
  RLIMIT_RTTIME, set to **100 ms** (the hard limit is left alone), it sends SIGXCPU, whose handler makes the thread it
  runs on ordinary. The signal comes from the tick that interrupted the spinning thread, which the kernel picks first
  to take it, so that thread is the spinner. When the firmware's thread next sleeps in the idle hook, it is made
  real-time again just before: the kernel sets its count back to zero when a thread wakes from a sleep as a real-time
  one. With nothing given up, that costs one read of a flag per idle.
- **Not permitted** (EPERM: no rtprio limit, as on a PC), or no guard (the handler or the limit can't be set, or a hard
  limit under 200 ms, past which the kernel kills the process): the thread stays ordinary, said once on stderr.
  `HEADLESS_REALTIME=0` leaves it ordinary too, to compare on the board.

Kernel facts this rests on, each tried in a small program (kernel 7.0.0, HZ 1000, an ordinary user with an
rtprio limit):

- A spin at a 100 ms limit gets SIGXCPU after 114-117 ms, on the spinning thread. `sched_yield()` doesn't reset the count;
  sleeps do (10 spins of 60 ms with a sleep between each: no signal).
- After each SIGXCPU the kernel **raises the soft limit by 1 s** (the next spin ran 1.27 s), so the handler sets it back.
- Without CAP_SYS_NICE a thread **can't clear SCHED_RESET_ON_FORK** once it has it: `sched_setscheduler(SCHED_OTHER)`
  fails with EPERM and the thread stays real-time. The handler therefore keeps the flag, and so does the thread after
  `run()` where the kernel insists. On an ordinary thread of normal priority the flag changes nothing.
- Made real-time again without a sleep after it, the thread gets the signal at the next tick: its old count stands.

Rejected: priority 70 (above the interrupt threads the firmware waits for); real-time with no guard (a song load would
hold off the display, the surface and ssh on that core); relying on the kernel's own fallback (since about 6.12 the
fair deadline server, which gives ordinary threads a starved core for about 50 ms of each second, not the older
real-time throttling; the board's kernel has no CONFIG_RT_GROUP_SCHED, HZ 250): ordinary threads would get 5% of that
core, and everything real-time on it would stop meanwhile, the sound card's thread too; patching `yield()` (ADR 0006).

## Consequences

- While the firmware polls for longer than 100 ms without blocking, it is as it was before this decision: ordinary,
  and preempted. The kernel's count restarts at every real block, so a song load that blocks on the card can stay
  real-time throughout.
- It comes back only once the loop idles, so it stays ordinary while it catches up on what the spin held up. The guard
  can't tell a spin from work: more than 100 ms of overload without one idle gives real-time up too, when the audio
  routine needs it most.
- The kernel lets an ordinary thread's sleep run up to 50 us over (its timer slack), a real-time one's not at all, so
  the idle loop woke about twice as often (9-10 % of a core at rest became 15-18 % on the devvm, HeadlessIdle). The
  idle hook adds the 50 us to a real-time thread's sleep, so it wakes about as often as it did as an ordinary one.
- The limit is the whole process's. Another real-time thread of ours that spins 100 ms (the sound card's, the counter
  publisher) is made ordinary too, and **stays so**: nothing knows when it has recovered, and one that spins is broken
  already. `host_realtime::stats()` counts these apart, and the headless run prints them. The sound card's thread blocks
  on the card every period. The publisher sleeps every step; in its spinning fallback (ADR 0003), where a whole wrap of
  the counter takes 94 ms or more, it sleeps once every 1000 steps (~10 ms), so it stays far from the limit.
- On one CPU, `delayMS()` on the firmware's thread would hold off the counter publisher (FIFO 1) it waits for, until
  the guard steps in. On the UNO Q's four the kernel moves the publisher to another core. (No longer: ADR 0010.)
- The SIGXCPU handler stays installed after `run()`, so a signal still on its way can't end the process. It would also
  swallow a SIGXCPU from a CPU time limit (RLIMIT_CPU), which nothing here sets.

## Measured on the UNO Q

300 s of the same song each, 2026-12-17, one binary (commit df554b0), with the Push 2's display and MIDI and the HDMI
mirror. CPU over 240 s in mid-run. The second pair ran later the same day on 52ab0d6, without the CPU measurement. This does
not yet show how much the worst call varies from run to run (as an ordinary thread: 824, 1739 and 4361 us in three
runs when engine patch 0006 came in).

| Firmware's thread | Underruns | Worst audio routine call | AUDIO LOAD | Board CPU | Engine process (of a core) |
| --- | --- | --- | --- | --- | --- |
| ordinary (`HEADLESS_REALTIME=0`) | 0 | 702 us | 5.7 % | 18.5 % | 49.0 % |
| SCHED_FIFO 40 | 0 | 586 us | 5.7 % | 18.6 % | 49.9 % |
| ordinary, second pair (52ab0d6) | 0 | 602 us | 5.5 % | not measured | not measured |
| SCHED_FIFO 40, second pair (52ab0d6) | 0 | 536 us | 5.6 % | not measured | not measured |

The guard stepped in 0 times while the song played. HeadlessRealtime's spinning task on the board (commit 7c5304e) was
made ordinary after 103 and 107 ms, and was real-time again 5 ms after it stopped.

## Update, 2026-12-21 (Dex exz8vwb8)

USB MIDI out's writer joins the order at **FIFO 30**, between the firmware's 40 and PipeWire's 20
(`host_realtime::becomeMidiWriter()`, asked on its own thread at its start and about every second after, with
SCHED_RESET_ON_FORK). It wakes every half millisecond on absolute deadlines and copies the engine's MIDI out to the USB
MIDI ports, so a busy board doesn't hold the MIDI clock up; with no port it sleeps until one is handed to it. It does
nothing that waits: listing and opening the ports (ALSA calls that can take milliseconds), closing them, and the log
are a separate ordinary thread's, the port finder's.

It is real-time only while the firmware's thread is real-time and guarded (a `FirmwareThread`: while the main loop
runs, with the guard set up), and only where the sound card's 80 is allowed too (asked of the kernel, then come down
from), so it never outranks a thread meant to rank above it: a limit between 30 and 79, a guard that couldn't be set
up, `HEADLESS_REALTIME=0`, or the main loop not (yet, or any more) running leave it ordinary. It is checked again about
every second, so it follows the firmware's thread within a second. A spin is caught by the guard above (the writer's
passes are bounded: each writes only what its rings held when it came to them, but a port's write is the driver's),
which makes it ordinary; it says so in the log, counts it in the stop report, and is real-time again at the next check.
zlsz5mer's `become(Role)` is to take it over.
