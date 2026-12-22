# Voices: how many the engine keeps up with

Dex hfb41yd4. How many voices DeluQ's engine (the Deluge firmware's own, hosted) renders in time, by scenario, as N
goes up, set beside the figures for the Deluge itself. Synth and FM only for now: sample streaming (d) and the sample
kit (e) wait for j3j0pspo (below).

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
| d | samples, time stretch off and on | **Blocked: j3j0pspo** (host sample loading and streaming). |
| e | kit, many sample rows | **Blocked: j3j0pspo.** |

### Blocked: (d) and (e)

Loading any sample aborts the hosted engine, and streaming would never run:

- `GeneralMemoryAllocator::putStealableInQueue` / `putStealableInAppropriateQueue` are `unbuiltFirmware()` stubs in
  `deluge/tests/unit/firmware/unbuilt_memory.cpp`. Reached through `Song::loadAllSamples` / `Sound::loadAllAudioFiles`
  -> `AudioFileHolder::loadFile` -> `SampleHolder::setAudioFile` -> `claimClusterReasons` -> `SampleCluster::getCluster`
  (`deluge/src/deluge/model/sample/sample_cluster.cpp`); the first cluster freed aborts.
- `sd_async_init` / `sd_async_kick` / `sd_async_check_timeout` in `deluge/tests/unit/firmware/host_card.cpp` are
  no-ops. Upstream now reads clusters through these (SDHI interrupt DMA): `AudioFileManager::loadAnyEnqueuedClusters`
  kicks them and its `nextClusterRead` / `clusterReadDone` callbacks expect to be called back. On the host they must be
  called back on the firmware thread (the host's `CriticalSectionGuard` / `ISRCriticalSectionGuard` are empty).
- Also: the parameter tests' allocator (`deluge/tests/unit/parameters/mocks/memory.cpp`), which the hosted engine uses,
  answers `getRegion()` with `MEMORY_REGION_EXTERNAL` for everything; `SampleCluster::getCluster` freezes ("invalid")
  on a cluster it already has unless its region is `MEMORY_REGION_STEALABLE`. Seen in this lane's first try.

A first try at the loader (a reader thread pumped from `sd_async_kick`, a byte-budgeted stealable queue) was dropped
when this was ticketed; the follow-up should wire it in, then add the two scenarios back: a multisampled synth, one
range a note, each its own WAV written to the card image through FatFs at run time (no factory files), time stretch by
`pitchAndSpeedAreIndependent` plus a transpose; and a kit of `SoundDrum`s from `setupAsSample`, a row each, triggered
with `beginAuditioningforDrum`. A FAT image for it must be FAT16 under 2 GB (`mkfs.fat -F 16 -s 64`): FatFs takes a
FAT with fewer than 65525 clusters for FAT16 whatever mkfs.fat calls it. Drop the page cache before each streaming
step (`posix_fadvise DONTNEED`, and `echo 3 > /proc/sys/vm/drop_caches` on the board): the board's card is an image on
eMMC, so without that the reads come from RAM.

## Definitions

- **Sustained N** (limits as is, the engine's culling as it ships): the largest N whose steps pass with every voice
  started, none culled in the warm-up or while measuring, and no host underrun; below the smallest N that doesn't.
- **Lifted ceiling** (limits lifted: the null codec sets `AudioEngine::bypassCulling` before every render, so no voice
  is culled): the largest N whose steps pass with every voice started and no host underrun. The method review asked
  for no near miss as well; near misses happen with the engine idle on the host (below), so they are reported (the
  CSVs' `host_near_misses`, `engine_near_misses`) and don't decide a step.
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
engine-late counter in deluq itself (M1) first.

### Finding: the hosted engine culls at the first step

With limits as is, the engine culls to `MIN_VOICES` (7) at the smallest N, with the calls far under their budget, on
the PC and with a real-time thread. The cause is the hosted scheduler, not the load: engine patch 0006's idle hook
sleeps until the audio routine's ideal time (`addRepeatingTask(..., 8 / 44100., 64 / 44100., ...)`, a 64-sample
target), where the Deluge loops straight back into the routine. So each render on the host finds about the target's
64 samples of space, sometimes more; the engine's direness level is roughly space plus render cost against a threshold of 50
(`numSamplesLimit` 80 + `kCullMargin` 48 less what is queued), so direness sits at its top and `cullVoices` takes the
voices down to 7. The same cadence gives the host near misses with the engine idle. Production deluq runs the same
scheduler and patch, so it likely culls the same way (inferred, not run there). The sustained-N column therefore shows
the hosted engine's behavior, not its cost; the lifted ceiling and the offline curve show the cost. A fix (patch 0006
letting the audio routine run as soon as it may, as the Deluge does) is a separate ticket.

## Results

Generated: don't edit between the markers. `python3 -I scripts/bench-summary.py` rewrites them from
`docs/benchmarks/data/`; each run's folder holds its `env.txt` (machine, CPU, kernel, build, commit, date, mode, load),
a CSV of every step, VoiceBench's log, and the machine's state before and after each pass (`state-*.txt`: governor,
clock, time in each frequency, thermal zones, `sched_rt_runtime_us`, load, deluq-engine and the HDMI kiosk).

<!-- bench-summary:begin (generated by scripts/bench-summary.py from the results in data/: don't edit) -->
#### Runs

| Run | Machine | CPU | Build | Commit | Date | Mode | Load at start |
| --- | --- | --- | --- | --- | --- | --- | --- |

#### Headline

| Run | Governor | Scenario | Sustained N (as is) | Lifted ceiling | Offline predicted N_max (32 / 128) | Deluge reference |
| --- | --- | --- | --- | --- | --- | --- |

† not confirmed by long runs. ≥: no step failed before the ramp stopped.

#### Against the Deluge

| Scenario | Deluge reference | PC: sustained / lifted | UNO Q: sustained / lifted |
| --- | --- | --- | --- |
| raw | ~100 (community [1]); official: "up to 64" [2], "around 64" for the simplest [3] | - | pending board run |
| filtered | ~60 "for normal synths" (community [1]); the upstream contributor says 50-60 | - | pending board run |
| fm | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure | - | pending board run |
| kit | not found | blocked (j3j0pspo) | blocked (j3j0pspo) |
| samples | 24 mono / 12 stereo streaming "with a good SD card" (community [1]); official: "up to 90 unaffected sample voices" [2], "measured up to 110" [3]; time stretch: not found | blocked (j3j0pspo) | blocked (j3j0pspo) |
<!-- bench-summary:end -->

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

- **Build flags**: the hosted build drops the firmware's `-fsigned-char` and `-ffast-math` (audit item 8). Render cost
  may differ from the firmware's on the same CPU.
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
counts and durations, and runs nothing. Short mode is about a quarter of an hour; full mode a little under an hour,
plus retries.

On the UNO Q, from the repo root on the dev machine, with deluq-engine.service stopped or paused by the script:

    BENCH_PAUSE_ENGINE=1 ./bench-run.sh                    # short
    BENCH_PAUSE_ENGINE=1 BENCH_MODE=full ./bench-run.sh    # full

`bench-run.sh` cross-builds VoiceBench (-O2) on the devvm, copies it with `scripts/bench-board.sh` and
`scripts/bench-protocol.sh` to `~/deluge-run/bench/`, and runs them under the board's lock and `BOARD_RUN_GUARD`.
`bench-board.sh` prints the time estimate as it starts. By default it tunes the board for the run only: every cpufreq
policy to performance, every IRQ that can move and `system.slice` / `init.scope` (`systemctl set-property --runtime`)
off the engine's CPU. Every value is saved first and put back when the run ends, however it ends (exit, failure,
Ctrl-C, a dropped ssh), each printed and kept in the results' `tune.log`. Nothing outlasts a reboot. `BENCH_TUNE=0`
runs on the board as it is. The EVO 4 is never opened. Without `BENCH_PAUSE_ENGINE=1` it refuses while the engine
service is active and prints the stop command. The results come back to `docs/benchmarks/data/uno-q-<date>-<mode>/`;
then run `python3 -I scripts/bench-summary.py` and commit both.
