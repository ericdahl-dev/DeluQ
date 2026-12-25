# Board tuning: the UNO Q's settings for the engine

Dex 1bh1qsw7. Measured 2026-12-22 on the board (Arduino UNO Q: 4x Cortex-A53, one cpufreq policy for all four,
300-2016 MHz; Debian 13, Arduino kernel 7.0.0, `CONFIG_PREEMPT`, not RT, HZ 250) with the start-up song, DEMO.XML (5
tracks: a TR-909 kit and four synths, with a delay), playing through the EVO 4.

Goal (Eric, 2026-12-22): DeluQ performs as well as a real Deluge or better. On the board that means, over 30 minutes
of DEMO: 0 engine late, 0 late periods, 0 culls, and the worst audio call well under the ring.

## Result

**Kept: every core's cpufreq governor at `performance`** (`board-tuning.sh`, run by `deluq-tuning.service`, which
`./hdmi-kiosk.sh kiosk-only` installs with the engine; `desktop` and `remove` revert it). With the board's own
`schedutil` the shared clock spent about 45 % of the time at 1305 MHz and changed about 900 times a second; the
engine's mean audio load was 26-28 %, it was late about once in 5 minutes, and it culled voices. At a fixed 2016 MHz the
load is 20.5 %, the firmware's thread uses 42 % of a core instead of 56 %, and the worst call falls from 1.2-2.2 ms to
1.0-1.5 ms. Over the 30-minute run at `performance` (six windows): engine late 0, late periods 1, culls 5. Under
`schedutil`, in four windows (20 minutes) of the same song: engine late 2, late periods 12, culls 8. So the governor
removes most of the lateness, but not all of it, and the target (0 of each over 30 minutes) is not met by the board's
settings alone: what is left is the engine's own (see What is left).

**Tried and not kept: the firmware's thread alone on CPU 3** (everything else, the engine's other threads, every
service, the kiosk and the kernel's movable threads and interrupts, on CPUs 0-2). It took the thread's preemptions from
about 230 in 300 s to 0-39, but changed nothing the engine counts: the two windows were as clean as the governor's
alone, with the same worst calls and gaps (a sample of two windows: too few to tell one cull in 15 minutes from none). It isn't worth a permanent cgroup layout or code in deluq.

**Not needed: kernel boot options, so no reboot.** `nohz_full` isn't built into this kernel (`CONFIG_NO_HZ_FULL` is
not set). `isolcpus` would only do what the live pinning above did, which made no difference. Every device interrupt
(the EVO 4's and the Push's xHCI among them) is already delivered to CPU 0, so `threadirqs` has nothing to move off the
engine's way. RT throttling (`sched_rt_runtime_us` 950000 of 1000000) is far above the engine's real-time threads'
share (about 45 % of one core) and was left as it is.

## Since then: the target met once, 2026-12-24

Master aede168f, `performance`, DEMO on the board, read from the engine's status lines. Two days of work on the engine
itself lie between this and the table below.

| Run | Engine late, late periods, underruns, culls | Direness max | Audio load | Worst call (us) |
|---|---|---|---|---|
| Two ordinary starts | 0 of each | 0 | - | - |
| 35 minutes on, from the second | 0 of each | 0 | 19.0 % | 1129 |

Fewest queued was 86 in the starts. Not all is clean: a start whose share sync culled 3 times (softly) while copying 41 files, and
one that copied 98 never did. That is being worked on. It is one run of one song; the status lines aren't saved here.

## A copy over the network made it late, 2026-12-25

Copying 640 MB to the board over Wi-Fi at full speed, half a minute, cost the playing engine some 300 late periods and 130 to
160 culls each time. The longest gap between two audio calls was about 4 ms, nearly all of it spent off the CPU: the
firmware's thread was ready and didn't get its core.

**Why.** The Wi-Fi driver (ath10k) takes received packets in a kernel thread, `napi/dummy#-0`. Its priority is ordinary, but
it works in stretches of 3 to 5 ms in which the kernel lets no other thread onto that core, not even a real-time one. When the
firmware's thread woke on that core, it waited. `perf record -a --switch-events` with kernel samples showed it: 199 waits
over 0.6 ms in one copy, the longest 5.5 ms, nearly all behind that thread. No page fault was in it, and writing the same
640 MB from memory to the eMMC does nothing to the engine.

**Kept: that thread on core 3, and the engine on cores 0 to 2.** The two go together. With the thread on core 3 and the
engine still free to go there, it was far worse than with neither.

Each row is one 300 s status line of the engine, playing, with one load in it; the board's normal layout otherwise, no
profiler. The engine was limited by hand (`taskset`), as its service now does.

| Load | Wi-Fi's thread | Engine | Engine late | Late periods | Culls | Longest gap (us) |
|---|---|---|---|---|---|---|
| 640 MB over Wi-Fi | any core | any core | 108 | 298 | 134 | 3775 |
| 640 MB over Wi-Fi | any core | any core | 123 | 330 | 161 | 4188 |
| 640 MB over Wi-Fi | core 3 | any core | 574 | 2798 | 175 | 4239 |
| 640 MB over Wi-Fi | core 3 | cores 0-2 | 0 | 0 | 1 | 828 |
| 640 MB over Wi-Fi | core 3 | cores 0-2 | 0 | 0 | 0 | 958 |
| 640 MB over Wi-Fi | core 3 | real-time threads on 0-2 | 0 | 0 | 0 | 796 |
| 640 MB over Wi-Fi | core 3 | real-time threads on 0-2 | 0 | 0 | 0 | 747 |
| 640 MB from memory to the eMMC | any core | any core | 0 | 0 | 0 | 942 |
| 640 MB from memory to the eMMC | any core | any core | 0 | 0 | 0 | 816 |
| 640 MB from memory to the eMMC | core 3 | cores 0-2 | 0 | 0 | 0 | 617 |
| 640 MB from memory to the eMMC | core 3 | cores 0-2 | 0 | 0 | 0 | 741 |
| Three bounces, cold cache | any core | any core | 7 | 1 | 1 | 1063 |
| Three bounces, cold cache | any core | any core | 1 | 0 | 0 | 849 |
| Three bounces, cold cache | core 3 | cores 0-2 | 1 | 0 | 0 | 667 |
| Three bounces, cold cache | core 3 | cores 0-2 | 1 | 1 | 1 | 823 |
| Nothing | any core | any core | 0 | 0 | 0 | 863 |
| Nothing | core 3 | cores 0-2 | 0 | 0 | 0 | 740 |

The mean audio load with nothing going on was 16.3 % and 16.6 %: three cores are enough for an engine that renders on one.

**How it is kept together.** `CPUAffinity=0-2` in the engine's service limits all of the engine, before it starts. That is
more than the measurements ask for, but every thread the engine makes later has it too, as when a sound card is plugged in,
so there is no moment without it. The kiosk, Samba and ssh are other processes and keep all four cores.
`deluq-wifi-core.service` (`board-tuning.sh wifi`) runs while the engine's service does. Every 10 s it looks whether any of
the engine's threads may go on core 3, and moves the Wi-Fi's thread there only if none may; if that changes, or the engine
stops, the thread goes back to every core. A thread that comes late, at boot, or anew is found at the next look. Tried on the
board as a temporary unit: moved, back when one thread of the engine was let onto core 3, moved again, back at the stop.

Core 0 wouldn't do for the Wi-Fi's thread: every device's interrupts are there, the sound card's USB among them.

**Copies are as fast.** Each figure is a run of 200 MB, or 10 logins, the engine playing:

| | Before | After |
|---|---|---|
| Onto the share (SMB), MB/s | 25.2, 23.2, 22.7, 24.2, 20.8, 21.1 | 25.3, 21.4, 18.0, 22.6, 22.2, 21.0 |
| From the share, MB/s | 24.5, 24.3 | 24.7, 25.7 |
| ssh to the board, s | 8.7, 8.6 | 8.7, 8.8 |
| ssh from the board, s | 11.5, 11.1 | 11.2, 11.1 |
| 10 ssh logins, s | 4.1, 4.0 | 3.9, 4.0 |
| 640 MB over ssh, s | 30, 27 | 28, 28 |

`scripts/beside-engine.py` measures the engine beside loads like these. The rows above were made with a shell script of the
same steps.

**The benchmarks of that day:** from 05:40 to about 12:35 UTC the board's services, the engine among them, were kept off core
3 by a voice benchmark that was cut off.

## The table

From here on, the page is of 2026-12-22.


Each row is one 300 s status line of the engine (`journalctl -u deluq-engine`) and the snapshots taken a few seconds
after it (the firmware thread's CPU time and preemptions from `/proc`, the clock's time at 2016 MHz from cpufreq's
stats). Engine late, late periods and culls are the window's new ones; direness max is the window's. Generated from
the saved logs with `python3 board-tuning/windows.py board-tuning/snaps-1.txt board-tuning/snaps-2.txt`; the status
lines themselves are in `board-tuning/status-lines.txt`.

| Window to (UTC) | Setting | Engine late | Late periods | Culls | Direness max | Worst call (us) | Longest gap (us, on CPU) | Audio load | Firmware thread | Preempted | At 2016 MHz |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 13:20 | schedutil | 2 | 10 | 3 | 14 | 1959 | not logged | 26.9 % | 56 % of a core | 11984 | 53 % |
| 13:25 | schedutil | 0 | 0 | 0 | 14 | 1563 | not logged | 27.8 % | 57 % of a core | 13245 | 53 % |
| 14:13 | performance | 0 | 0 | 0 | 11 | 1184 | 981 (849) | 20.5 % | 42 % of a core | 222 | 100 % |
| 14:18 | performance | 0 | 0 | 0 | 11 | 1278 | 991 (871) | 20.5 % | 42 % of a core | 244 | 100 % |
| 14:23 | schedutil (unit stopped 14:18:35) | 0 | 2 | 3 | 14 | 1793 | 1038 (746) | 26.2 % | 55 % of a core | 297 | 53 % |
| 14:28 | schedutil (unit stopped 14:18:35) | 0 | 0 | 2 | 14 | 1165 | 1160 (215) | 26.5 % | 55 % of a core | 233 | 52 % |
| 14:33 | performance + firmware thread alone on CPU 3 | 0 | 0 | 0 | 6 | 1477 | 806 (556) | 20.8 % | 43 % of a core | 39 | 99 % |
| 14:38 | performance + firmware thread alone on CPU 3 | 0 | 0 | 0 | 14 | 1012 | 884 (802) | 20.4 % | 42 % of a core | 0 | 100 % |
| 14:48 | performance (30-minute run) | 0 | 0 | 0 | 0 | 1368 | 765 (692) | 20.5 % | 42 % of a core | 216 | 100 % |
| 14:53 | performance (30-minute run) | 0 | 0 | 2 | 14 | 1142 | 905 (806) | 20.6 % | 42 % of a core | 268 | 100 % |
| 14:58 | performance (30-minute run) | 0 | 1 | 2 | 14 | 1085 | 735 (506) | 20.5 % | 42 % of a core | 241 | 100 % |
| 15:03 | performance (30-minute run) | 0 | 0 | 1 | 14 | 1100 | 1056 (689) | 20.5 % | 42 % of a core | 228 | 100 % |
| 15:08 | performance (30-minute run) | 0 | 0 | 0 | 14 | 1131 | 939 (828) | 20.6 % | 42 % of a core | 222 | 100 % |
| 15:13 | performance (30-minute run) | 0 | 0 | 0 | 0 | 1205 | 923 (173) | 20.5 % | 42 % of a core | 249 | 100 % |

Left out: 13:30 (song stopped), 13:35 (song stopped), 13:40 (song stopped), 13:45 (song stopped), 13:50 (song stopped), 13:55 (song stopped), 14:00 (song stopped), 14:43 (song playing)

Two windows before the snapshots began, from the same run as the first two rows (`status-lines.txt`): 13:10, 1 late
period, 1 cull, worst call 1188 us; 13:15, 2 late periods, 3 culls, worst call 2187 us; both direness 14 and audio
load 26.8-26.9 %. From 12:05 to 13:00 the same song under `schedutil`, before the engine-late counters, had worst
calls of 1186-1627 us at 26-27 % load.

Fewest queued (32-36) and near misses (0) count from the engine's start, so a change made while it runs can't move
them; they are left out of the table. Both were the same in each run.

## How it was run

- 13:00:04: the engine started (master b4a842c), `schedutil`, DEMO playing. Snapshots from 13:15.
- 13:25:31: governor set to `performance` by hand. In the same second the song was stopped on the Push and saved as
  DEMO 3 (by Eric, not by the tuning), so the windows after it measure a stopped song and are left out. With the song
  stopped the engine was still late once, with no audio call over 220 us: a gap between calls, which is why the status
  line now has the longest gap.
- 14:03:14: this branch deployed (deluq with the gap figure, `deluq-tuning.service` installed and applied), the engine
  restarted with DEMO playing. The first window (start-up: the song loading, the share sync) is left out.
- 14:18:35: `sudo systemctl stop deluq-tuning` (revert: `schedutil` again), two windows.
- 14:28:32: the unit started again, and the firmware's thread pinned by hand alone to CPU 3, the rest to CPUs 0-2
  (`taskset`, `systemctl set-property --runtime ... AllowedCPUs=0-2`, `/proc/irq/*/smp_affinity_list`), two windows.
- 14:38:57: the pins undone; `performance` only from then on, for the 30-minute run.

## What is left

The tuning took the operating system out of the engine's way; what remains is the engine's own:

- **Worst calls of 1.0-1.5 ms at 2016 MHz.** Nearly all on the CPU (the thread was preempted 0-250 times in 300 s), so
  they are render cost: a song tick that starts the kit's and synths' notes, then a render that catches up. With the
  ring at 2.9 ms and the player holding 32 frames of it, that leaves about 1 ms.
- **Gaps of 0.8-1.0 ms between audio calls, almost all on the CPU.** Another task on the firmware's thread (the UI's
  rendering for the Push and HDMI screens is the likeliest; not yet measured per task) runs that long between two
  audio calls. A gap plus a worst call is about 2.2 ms of the 2.9 ms ring: the margin is thin, and the one late
  period and five culls of the 30-minute run are where it ran out. A per-task maximum on the status line (an engine patch: the scheduler keeps each task's longest run
  but only prints it in a debug build) would name it.
- **Direness max 6-14 with nothing late.** The engine still predicts it is short of time often enough to make voices
  cheaper for a while. Its queue figure reads about 32 samples high (Dex 3cvz1lmx), which would make it less dire,
  not more, so the cause is the render-cost prediction or the 32-sample ring steps; worth reading before calling the
  sound equal to a Deluge's.
- The build drops the firmware's `-fsigned-char` and `-ffast-math` (its own ticket); nothing here measured their
  effect.

## The worst audio call, diagnosed

Measured 15:50-16:00 UTC on the board, DEMO.XML playing, governor `performance`, with a throwaway build of this
branch (branch `1bh1qsw7-diag`, not for merge) that logged every audio routine call over 726 us: its wall and CPU
time, the samples and renders it made, the voices before and after, its context switches and page faults
(`getrusage(RUSAGE_THREAD)`), the gap before it, and whether a song tick was actioned in it. It also kept, for every
call, CPU time by the number of renders in the call. Then `perf record` on the firmware's thread (`linux-perf`,
installed from Debian for this) for 30 s. About 3,200 audio calls a second; 7 minutes, 497,000 calls that rendered.

| Calls | Count | CPU per call | CPU per sample | Samples per call | With a song tick |
|---|---|---|---|---|---|
| no render | most | 3 us | - | 0 | - |
| one render | 492,242 | 163 us | 5.1 us | 31.8 | 0.07 % |
| two renders | 4,361 | 398 us | 8.6 us | 46.4 | 25 % |

The 295 calls over 726 us: 289 made two renders (56-72 samples), 6 made one. None had a page fault; 11 had an
involuntary context switch, all while `perf` ran. CPU time was the wall time to within a few percent in all but those.
The gap before each was 200-880 us (median 280 us).

What a worst call is, ranked by evidence:

1. **A catch-up, by design: two renders in one call.** The 726 us budget is for 32 samples; a call of two renders
   has 64 samples' worth, 1,451 us. At 8.6 us a sample the worst calls use about 40 % of the time their samples
   last, so they are not over budget. The status line's "worst audio call" compares a two-render call with a
   one-render budget, which makes it look 1.5-2x over when it isn't. Fix (small, its own PR): report the worst call
   per sample, or against the samples it rendered. Gain: the figure stops misleading; the sound doesn't change.
2. **A two-render call costs more per sample than a one-render call (8.6 us against 5.1 us).** A quarter of them
   carry a song tick (against 0.07 % of one-render calls), so note starts land in them: voices made, envelopes and
   oscillators set up, and the kit's samples opened. That's the render cost of the song, not a fault; the way down is
   cheaper DSP (4 and 5 below).
3. **The firmware's clock costs about a quarter of the firmware thread's CPU.** `perf`: 18 % of the thread's
   samples in the kernel, nearly all `clock_gettime` (`el0_svc_compat`, `__arm64_sys_clock_gettime`, `ktime_get_ts64`),
   8 % in `__udivmoddi4` (a 64-bit division in software) and 2-3 % more in libc's `clock_gettime` and
   `host_time::now()`. The engine is a 32-bit program on a 64-bit kernel built without the 32-bit vDSO
   (`CONFIG_COMPAT_VDSO` unset), so every clock read is a real system call, and `host_time::now()` divides a
   64-bit count on every read. The scheduler reads it many times a loop (`TaskManager::chooseBestTask` alone is 7 %).
   Fix (its own PR): read the ARM counter in user space (`CNTVCT`, `mrrc p15, 1`) with a multiply-and-shift in place
   of the division, and keep the routine timing on the same clock. Gain, estimated: the thread from about 42 % of a
   core to about 30 %, shorter scheduler loops between audio calls, so fewer late calls that make two renders. A kernel
   with the 32-bit vDSO would do the same for every clock read without a code change, but needs a kernel build
   (ask first).
4. **The DSP itself:** `Voice::render` 8 %, `LpLadderFilter` 6 %, `renderWave` 6 %, `renderOsc` 3 % of the thread.
   The hosted build is `-O2` for a Cortex-A9 without `-ffast-math` and `-fsigned-char` (its own ticket), and the NEON
   FM kernel is stubbed. Fix: the build-flags ticket first (an A/B on the board with this probe), then the NEON
   kernels. Gain: not measured; every percent comes off each render, so off the worst call too.
5. **Ruled out:** page faults (none in any slow call, so `mlockall` and prefaulting would not change the worst call)
   and preemption (no context switches in slow calls without `perf`; the governor and the scheduler already keep
   the thread on the CPU). Card I/O isn't on the render path: no slow call blocked.

The gaps between audio calls (0.7-1.0 ms on the status line) are the other half of the margin. The scheduler loop
in 3 is part of them; which task makes the longest is still not measured per task.

One window of this run was spoiled by the probe: `perf record` with call graphs (`--call-graph dwarf`) stalled the
thread for 10 ms off the CPU, and that 300 s window had 13 engine late events, 95 late periods and 20 culls. It is
left out of everything above. The engine is back on this branch's build since 16:00 UTC. `linux-perf` stays installed on the
board for later profiling; sampling the firmware's thread at `-F 4999` without call graphs did not stall it, but
anything heavier on the live engine needs asking first.
