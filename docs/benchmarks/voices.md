# Voices: how many the engine keeps up with

Dex hfb41yd4. How many voices DeluQ's engine (the Deluge firmware's own, hosted) renders in time, by scenario, as N
goes up, set beside the figures for the Deluge itself. Synth and FM only for now: sample streaming (d) and the sample
kit (e) are not in the bench yet (below).

Every measured number in this page is in the generated tables under "Results", which `scripts/bench-summary.py` writes
from the raw results committed in `docs/benchmarks/data/`; CI's `Benchmark tables match their results` step fails if
they differ. The prose around them is hand-written and quotes no measurement. Source constants (the engine's margins)
are quoted from the code.

## What is measured

The harness is `deluge/tests/unit/bench/` on the **bench host profile** (`deluge/tests/unit/firmware/CMakeLists.txt`:
the headless profile with `host_audio_null.cpp` in place of `host_audio_alsa.cpp`):

- `VoiceBench`: the ramp and the offline cost curve. Its options are listed at the top of `voice_bench_main.cpp`; `--estimate` prints how
  long a run takes at most and runs nothing. Each scenario and limits setting runs in a fresh process, so no setup
  leaks into the next. Built by `scripts/pc-suites.sh` so CI catches a break; run by `scripts/bench-protocol.sh`.
- `VoiceBenchTests`: the seams, a suite in `scripts/pc-suites.sh`: the ramp's plan (coarse, halving, confirm runs,
  2 of 3), the cost fit, the pass rule, the time estimate, a step of each scenario (limits lifted, and as is with the
  warm-up's culls counted apart), the offline block budget, and the null codec's counts (an idle engine keeps every
  period filled; a stalled one doesn't).

One **step**: N voices of one scenario, every voice of the step before gone. The note-ons go in 4 at a time, a render
apart (a render starts at most 4, `kMaxVoiceStartsPerRender`), then a **warm-up** to 2.5 s from the first note-on; then
the engine's direness, its `renderHeadroom` and the codec's counts are reset and the step is measured. Culls in the
warm-up are counted apart ("culled at start") from culls while measuring. Every synth plays the same 48 pitches,
MIDI 36-83, one voice each, and synths are added as N grows, so a voice's pitch doesn't depend on N. Synths are built
in code as the firmware builds a new synth (`setupAsBlankSynth`); every voice holds at full sustain.

The firmware thread runs at SCHED_FIFO 40 (ADR 0009) on one CPU (`--cpu`, default the last); the codec's pacer at
SCHED_FIFO 80 on another (`--pacer-cpu`, default the one before); memory locked. VoiceBench checks both got real-time
priority and stops (exit 3) if not, unless `--allow-ordinary`. A step is **invalid** (rerun, up to 3 times) if the
host's spin guard gave the firmware thread's CPU up or the pacer woke a period late.

The **ramp**: coarse steps of 8 from 8 up, 10 s each, until a step fails twice (a first fail is retried: 2 of 3) or a
time cap; then halving between the last good N and the first bad one down to 2 voices; then the edge confirmed by
3 runs of 60 s, 2 of which must pass (a failed confirm moves down by 2). Optionally the edge held for 5 minutes
(`--hold-seconds`), for heat. Short mode skips the halving and the confirm runs.

The **offline** curve: each scenario rendered at a fixed 32- and 128-frame block, no codec, limits lifted; the mean
render time against N, fitted with a least-squares line, gives the N at which a block's render takes its whole budget.

### Scenarios

| | Scenario | What |
| --- | --- | --- |
| a | `raw` | Subtractive, osc 1 and 2 SAW, LPF mode OFF, HPF mode OFF. Not the new synth's supersaw: that renders only on ARM. |
| b | `filtered` | The same with LPF TRANSISTOR_24DB and HPF HPLADDER, their frequencies inside their ranges so neither is bypassed: each held voice's `filterSet.isLPFOn()` / `isHPFOn()` after its last render is counted in the CSV's `lpf_on` / `hpf_on`. |
| c | `fm` | `setSynthMode(FM)` (which turns both filters off, as on the Deluge), modulators 1 and 2 up. |
| d | samples, time stretch off and on | **Not yet in the bench** (below). |
| e | kit, many sample rows | **Not yet in the bench.** |

### Not yet: (d) and (e)

Until j3j0pspo (#86) a loaded sample ended the hosted engine and streaming never ran. Now the hosted engine has the
firmware's own allocator and a card reader thread, and HeadlessTests' `SampleStreaming` group proves a long sample
streams from a FAT image as it plays. The bench doesn't use them yet, because adding them is more than a scenario:

- VoiceBench runs with no card; the scenarios need a FAT16 image made at run time (`mkfs.fat -F 16 -s 64`, under
  2 GB: FatFs takes fewer than 65525 clusters for FAT16) with generated WAVs written through FatFs, no factory files.
- The card helpers (`putASineOnTheCard`, `KitPlayingFromTheCard`) live in `sample_streaming_tests.cpp`, a test file;
  they move to shared code first.
- Each step must prove its clusters came from the card (the card reader's count of cluster reads), and the page cache
  must be dropped before each streaming step (`posix_fadvise DONTNEED` on a PC; `echo 3 > /proc/sys/vm/drop_caches`
  on the board, whose card is an image on eMMC, so otherwise the reads come from RAM).
- Then a multisampled synth, one range a note, time stretch by `pitchAndSpeedAreIndependent` plus a transpose; and a
  kit of `SoundDrum`s from `setupAsSample`, a row each, triggered with `beginAuditioningforDrum`.

A follow-up ticket, after this one.

## Definitions

- **Sustained N** (limits as is, the engine's culling as it ships): the largest N whose steps pass with every voice
  started, none culled in the warm-up or while measuring, and no host underrun; below the smallest N that doesn't.
- **Lifted ceiling** (limits lifted: the null codec sets `AudioEngine::bypassCulling` before every render, so no voice
  is culled): the largest N whose steps pass with every voice started and no host underrun. Near misses are reported
  (the CSVs' `host_near_misses`, `engine_near_misses`) and don't decide a step: before the idle fix (below) they
  happened with the engine idle.
- An N **holds** if its passing steps outnumber its failing ones (pass, or fail-pass-pass), counting its confirm runs
  only if it has any. Invalid steps don't count. "†": the edge had no confirm runs (short mode). "≥": nothing failed
  before the ramp stopped (time cap).
- **Offline predicted N_max**: from the fit of mean render time against N, the N at which a block's render takes its
  budget (32 frames = 725.6 us, 128 frames = 2902.5 us), rounded down.
- **Host underrun**: the null codec takes a period whose 32 frames the engine hasn't rendered. This is the count the
  audit's M1 asks for (a period the player takes before the engine rendered it), which ALSA's -EPIPE count can't see.
- **Host near miss**: a period taken with fewer than 16 frames to spare (`kNearMissFrames`); **fewest queued**: the
  fewest frames rendered ahead when a period was taken.
- **Engine view**: `AudioEngine::cpuDireness`, `renderHeadroom` (underruns, near misses, fewest queued), culls. The
  engine's own opinion, from its own clock and its own reading of the ring position.

### What the engine sees of the ring

The Deluge's DMA moves one sample at a time. The null codec, like ALSA's player in deluq (`host_audio_alsa.cpp`),
takes 32 frames at a time. By default (`--codec-position alsa`) it shows the engine the position as deluq does: the
period being taken still counts as queued until the next is taken, so the engine's figure is up to 32 samples
optimistic, as in production (audit cnrywwp5, item 6). `--codec-position edge` moves the position past the period at
once, which is up to 32 samples pessimistic instead. The host-view counts (underruns, near misses, fewest queued) are
the codec's own and don't depend on it. Results on the null codec are kinder than on the EVO 4: there is no USB
scheduling and no ALSA buffer between the ring and the "DMA". A claim about deluq with the EVO 4 needs the
engine-late counters in deluq itself (M1, #81, `engine_late.h`) first. The bench records the same counters per step:
the null codec's late periods are counted as deluq's player counts its own, and each step's CSV row carries the engine's
culls by path (`culls_hard`, `culls_soft`, `culls_under_min`, `culls_skipped`) and its direness rises, from engine
patch 0009. Runs from before #81 lack those columns.

### History: the hosted engine culled at the first step (fixed by #83)

Until the idle fix (469ya8a6, #83), the engine with limits as is culled to `MIN_VOICES` (7) at the smallest N, with
the calls far under their budget. Engine patch 0006's idle hook slept until the audio routine's ideal time (a
64-sample target, `addRepeatingTask(..., 8 / 44100., 64 / 44100., ...)`), where the Deluge loops straight back into
the routine, so each render found that much space or more; with direness roughly space plus render cost against a
threshold of 50 (`numSamplesLimit` 80 + `kCullMargin` 48 less what is queued), direness sat at its top and
`cullVoices` took the voices down to 7. The as-is smoke test now requires all 8 voices held. Results from before the
fix were not kept.

## Results

Generated: don't edit between the markers. `python3 -I scripts/bench-summary.py` rewrites them from
`docs/benchmarks/data/`; each run's folder holds its `env.txt` (machine, CPU, kernel, build, commit, date, mode, load),
a CSV of every step, VoiceBench's log, and the machine's state before and after each pass (`state-*.txt`: governor,
clock, time in each frequency, thermal zones, `sched_rt_runtime_us`, load, deluq-engine and the HDMI kiosk).

<!-- bench-summary:begin (generated by scripts/bench-summary.py from the results in data/: don't edit) -->
#### Runs

| Run | Machine | CPU | Build | Commit | Date | Mode | Load at start | At most / took (min) |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| black2-20261222-full | omarchy-black2: bare metal, rootless podman deluge-host, -m32 -O2 | Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs | -O2 x86_64 GNU 14.2.0 | e1009c5 | 2026-12-22T12:25:34Z | full | 2.23 2.10 1.73 | 53.1 / 55.6 |
| black2-20261222-short-late2 | omarchy-black2: bare metal, rootless podman deluge-host, -m32 -O2 | Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs | -O2 x86_64 GNU 14.2.0 | 775b126 | 2026-12-22T13:47:18Z | short | 1.14 1.29 1.77 | 15.4 / 14.8 |
| uno-q-20261222-short | UNO Q (4 x Cortex-A53), board | CPU part 0x801, 4 CPUs | -O2 armv7l GNU 14.2.0 | 68cc912 | 2026-12-22T15:22:43Z | short | 0.74 0.64 0.64 | 15.4 / 14.6 |

#### Headline

| Run | Governor | Scenario | Sustained N (as is) | Lifted ceiling | Offline predicted N_max (32 / 128) | Deluge reference |
| --- | --- | --- | --- | --- | --- | --- |
| black2-20261222-full | powersave | raw | ≥120 | ≥120 | 1359 / 1946 | ~100 (community [1]); official: "up to 64" [2], "around 64" for the simplest [3] |
| black2-20261222-full | powersave | filtered | ≥136 | ≥152 | 479 / 552 | ~60 "for normal synths" (community [1]); the upstream contributor says 50-60 |
| black2-20261222-full | powersave | fm | 132 | ≥120 | 604 / 793 | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure |
| black2-20261222-short-late2 | powersave | raw | ≥128 | ≥80 | 1398 / 2044 | ~100 (community [1]); official: "up to 64" [2], "around 64" for the simplest [3] |
| black2-20261222-short-late2 | powersave | filtered | ≥128 | ≥128 | 493 / 549 | ~60 "for normal synths" (community [1]); the upstream contributor says 50-60 |
| black2-20261222-short-late2 | powersave | fm | ≥128 | ≥128 | 713 / 795 | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure |
| uno-q-20261222-short | performance | raw | ≥128 | ≥112 | 497 / 1051 | ~100 (community [1]); official: "up to 64" [2], "around 64" for the simplest [3] |
| uno-q-20261222-short | performance | filtered | 96 † | 104 † | 192 / 253 | ~60 "for normal synths" (community [1]); the upstream contributor says 50-60 |
| uno-q-20261222-short | performance | fm | ≥112 | 96 † | 485 / 788 | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure |

† not confirmed by long runs. ≥: no step failed before the ramp stopped.

#### Excluded runs

| Run | Why |
| --- | --- |
| black2-20261222-short-late | Disturbed: filtered, limits as is, failed at its first step (host underruns, no late pacer wake: the pacer kept time, the engine thread was held off). Another lane's HeadlessTests (SongRender, SCHED_OTHER, in its own container) was taking a full core on black2. It ran during the clean runs too, so it is a suspect, not a proven cause. Rerun clean as black2-20261222-short-late2. |

#### Against the Deluge

| Scenario | Deluge reference | PC: sustained / lifted | UNO Q: sustained / lifted |
| --- | --- | --- | --- |
| raw | ~100 (community [1]); official: "up to 64" [2], "around 64" for the simplest [3] | ≥120 / ≥120 (black2-20261222-full, powersave); ≥128 / ≥80 (black2-20261222-short-late2, powersave) | ≥128 / ≥112 (uno-q-20261222-short, performance) |
| filtered | ~60 "for normal synths" (community [1]); the upstream contributor says 50-60 | ≥136 / ≥152 (black2-20261222-full, powersave); ≥128 / ≥128 (black2-20261222-short-late2, powersave) | 96 † / 104 † (uno-q-20261222-short, performance) |
| fm | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure | 132 / ≥120 (black2-20261222-full, powersave); ≥128 / ≥128 (black2-20261222-short-late2, powersave) | ≥112 / 96 † (uno-q-20261222-short, performance) |
| kit | not found | not in the bench yet | not in the bench yet |
| samples | 24 mono / 12 stereo streaming "with a good SD card" (community [1]); official: "up to 90 unaffected sample voices" [2], "measured up to 110" [3]; time stretch: not found | not in the bench yet | not in the bench yet |
<!-- bench-summary:end -->

Reading the runs: black2 is shared with other lanes, and the bench isolates neither its CPUs nor their IRQs on a
PC. A run disturbed that way is moved to `docs/benchmarks/data/excluded/` with a `REASON.txt`, and the "Excluded runs"
table lists it; every run's `env.txt` names the busiest processes at its start. A quiet, isolated machine (or the
board, tuned) is the measurement that counts.

## Deluge reference

Not measured here; quoted in `docs/benchmarks/deluge-refs.csv`, which the tables read. None comes with its firmware
version and conditions stated; the official figures are lower and older than the community's.

Sources:
1. Community docs, unattributed and undated:
   https://seangoodvibes.github.io/DelugeDocs/documentation/getting-started/device-overview/performance
2. Synthstrom's product page, official and undated: https://synthstrom.com/product/deluge/
3. Deluge manual for firmware 3.0.0, official, about 2020:
   https://docs.google.com/document/d/1FAeJ5f1sl3kKJgvbKmGRe3PIMjkaYrh3eAXF05PAV6k/mobilebasic

Firmware 2.0.0 claimed "30 - 50% or more" better CPU efficiency (https://forums.synthstrom.com/discussion/comment/4668),
so older counts don't carry over to today's firmware. The engine's culling constants are margins in samples of time,
not CPU percentages:
- `kCullMargin` 48, `numSamplesLimit` 80, `direnessThreshold` 50 and `kRenderSafetyMargin` 20, in
  `deluge/src/deluge/processing/engines/audio_engine.cpp` at lines 132-136 and 238.
- `MIN_VOICES` 7 (line 250) and `kMaxVoiceStartsPerRender` 4 (line 936), in the same file.
- `SSI_TX_BUFFER_NUM_SAMPLES` 128, in `src/definitions.h`.
- `kNumClustersLoadedAhead` 2 and `kMaxNumClustersLoadedAhead` 8, in `definitions_cxx.hpp`.

## Caveats (audit cnrywwp5, `docs/audits/hardware-timing.md`)

- **Build flags**: the runs above were built without the firmware's `-fsigned-char` and `-ffast-math` (audit item 8).
  The engine is built with both since 3lvylvm2, so new runs are not like for like with these until both are rerun.
- **Clock speed**: the board runs schedutil (audit item 7); a render at a low clock costs more, and the engine reads it
  as load. The board's full run measures under performance and under schedutil, and records the clock before and after
  each pass. The PC runs record the governor they ran under (a VM has none).
- **Ring position**: above. Null-codec results are kinder than deluq with the EVO 4.
- **Machine**: a PC run is not the board. The devvm is a KVM guest; its timing includes the host's scheduling.

## Running it

On a PC (no root, the deluge-host image with `--cap-add SYS_NICE --ulimit rtprio=95 --ulimit memlock=-1`):

    cmake -S deluge/tests -B deluge/build-bench-pc -G Ninja -DDELUGE_HOST_OPT=-O2 \
      -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON && ninja -C deluge/build-bench-pc VoiceBench
    VOICEBENCH=deluge/build-bench-pc/unit/bench/VoiceBench MODE=short OUT=docs/benchmarks/data/<host>-<date>-short \
      COMMIT=$(git rev-parse --short HEAD) sh scripts/bench-protocol.sh
    python3 -I scripts/bench-summary.py

`BENCH_ESTIMATE=1` in front of the second command prints how long the mode takes at most, from VoiceBench's own step
counts and durations, and runs nothing. The Runs table gives each run's bound and the time it took; the bound depends
only on the mode, so a board run of the same mode has the same one.

On the UNO Q, from the repo root on the dev machine, with deluq-engine.service stopped or paused by the script:

    BENCH_PAUSE_ENGINE=1 ./bench-run.sh                    # short
    BENCH_PAUSE_ENGINE=1 BENCH_MODE=full ./bench-run.sh    # full

`bench-run.sh` cross-builds VoiceBench (the deployed build's optimization, `cross/board-build.cmake`) on the devvm, copies it with `scripts/bench-board.sh` and
`scripts/bench-protocol.sh` to `~/deluge-run/bench/`, and runs them under the board's lock and `BOARD_RUN_GUARD`.
`bench-board.sh` prints the time estimate as it starts. By default it tunes the board for the run only: every cpufreq
policy to performance, every IRQ that can move and `system.slice` / `init.scope` (`systemctl set-property --runtime`)
off the engine's CPU. Every value is saved first and put back when the run ends, however it ends (exit, failure,
Ctrl-C, a dropped ssh), each printed and kept in the results' `tune.log`. Nothing outlasts a reboot. `BENCH_TUNE=0`
runs on the board as it is. The EVO 4 is never opened. Without `BENCH_PAUSE_ENGINE=1` it refuses while the engine
service is active and prints the stop command. The results come back to `docs/benchmarks/data/uno-q-<date>-<mode>/`;
then run `python3 -I scripts/bench-summary.py` and commit both.
