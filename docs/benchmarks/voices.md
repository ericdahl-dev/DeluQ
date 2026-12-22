# Voices: how many the engine keeps up with

Dex hfb41yd4, phase 1. Rough numbers on how many voices DeluQ's engine (the Deluge firmware's own, hosted) renders in
time, by scenario, as N goes up, to set beside an upstream contributor's figure for the Deluge itself: about 100 raw
synth voices with the filters off, 50 to 60 with them on.

Status: the harness is built and its seams are tested. The PC numbers below are the 8-voice smoke steps only; the PC
ramp and the board run are **pending** (the samples fix took priority, 2026-12-21). Sample streaming (d) and the
sample kit (e) are **blocked** (below).

## What is measured

The harness is `deluge/tests/unit/bench/` on the **bench host profile** (`deluge/tests/unit/firmware/CMakeLists.txt`:
the headless profile with `host_audio_null.cpp` in place of `host_audio_alsa.cpp`):

- `VoiceBench`: the ramp. `--scenario raw,filtered,fm|all --from 8 --to 160 --step 8 --seconds 3 --settle 2
  --mode realtime|offline --block 32|128 --limits asis|lifted|both --cpu N --csv FILE [--keep-going]`. Prints a
  Markdown table, writes a CSV. Not run by any suite (minutes); built by `scripts/pc-suites.sh` so CI catches a break.
- `VoiceBenchTests`: the seams, a suite in `scripts/pc-suites.sh` (about 5 s): a step of each scenario at 8 voices,
  limits lifted (8 started, none culled, the filters on for (b) and off for (a) and (c), calls timed, the codec got sound), the
  offline block budget, and the null codec's underrun count (none while the engine keeps up; some when it stalls).

One **step**: N voices of one scenario, every voice of the step before gone, all N note-ons at once; up to
`--settle` seconds for them to start (a render starts at most 4, `kMaxVoiceStartsPerRender`); then `--seconds` of
measuring. The firmware thread is pinned to one CPU (`--cpu`, default the last), real-time (SCHED_FIFO 40, ADR 0009),
memory locked. Synths are built in code as the firmware builds a new synth (`setupAsBlankSynth`), 100 notes each
(notes 14 up), more synths as N grows; every voice holds at full sustain (attack 0, sustain max, release 0).

### Scenarios

| | Scenario | What |
| --- | --- | --- |
| a | `raw` | Subtractive, osc 1 and 2 SAW, LPF mode OFF, HPF mode OFF. Not the new synth's supersaw: that renders only on ARM. |
| b | `filtered` | The same with LPF TRANSISTOR_24DB (freq 25, res 20) and HPF HPLADDER (freq 10, res 10). Proof neither is bypassed: each held voice's `filterSet.isLPFOn()` / `isHPFOn()` after its last render, counted in the row's "LPF / HPF on" (the smoke test requires 8 / 8; `Sound::render` turns a filter off when its frequency is at the end of its range, so the values are kept inside it). |
| c | `fm` | `setSynthMode(FM)` (which turns both filters off, as on the Deluge), modulators 1 and 2 at 25. |
| d | samples, time stretch off and on | **Blocked: host sample loading/streaming not built (ticket coming).** |
| e | kit, many sample rows | **Blocked: host sample loading/streaming not built (ticket coming).** |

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

- **Budget**: the time the audio a call rendered lasts at 44.1 kHz. Each audio routine call's time (the host's
  CLOCK_MONOTONIC around it, not the engine's estimate) over the samples it rendered (the change in
  `AudioEngine::audioSampleTimer`) gives "x budget": above 1, that call took longer than what it made. Offline, the
  budget is the block: 32 frames = 725.6 us, 128 frames = 2902.5 us.
- **32 vs 128**: the codec's period and the engine's ring. The null codec takes 32 frames a period; the engine's TX
  ring is 128 frames (`SSI_TX_BUFFER_NUM_SAMPLES`), so a real-time call renders up to 128 frames, usually fewer. The
  offline passes time `renderAudio()` at a fixed 32 and 128 to separate the per-call cost from the per-frame cost.
- **Underrun** (host view): the null codec takes a period whose 32 frames the engine hasn't rendered yet. It counts what
  the engine has rendered from the moves of its write position (`AudioEngine::i2sTXBufferPos`), less 32 a period. This
  is the number that means a click on real hardware. Checked by `NullCodec` in VoiceBenchTests.
- **Engine underruns** (engine view): `AudioEngine::renderHeadroom.underruns`, the engine's own count.
- **Direness** (engine view): `AudioEngine::cpuDireness`, which the engine raises when the margin (samples queued in
  the ring less `renderCost.predict()`) runs short; the row gives its highest value in the step and the seconds after
  the note-ons it first rose. It shows up even at 8 voices in the first milliseconds after 8 note-ons, from the burst
  of voice starts, so a direness onset is read as the N where it stays up, not the first non-zero.
- **Cull** (engine view): a held voice the engine let go of. "Culled" = N less the fewest voices held (envelope
  before RELEASE) at any 0.1 s slice of the step. The engine culls on direness (`cullVoices`: soft, then hard), not on a
  CPU percentage.
- **As is / lifted**: as is, the engine's culling as it ships. Lifted, the null codec sets `AudioEngine::bypassCulling`
  before every render (the engine clears it after each `routine_()`, and a routine may render twice), so no voice is
  culled and the cost of N voices shows in the timing and the underruns. Direness still moves.
- **Null sink, and why**: the bench profile's codec is `host_audio_null.cpp`, a thread at SCHED_FIFO 80 that takes 32
  frames every 32/44100 s on an absolute clock (clock_nanosleep TIMER_ABSTIME), as the EVO 4's DMA would, and
  discards them. It keeps the real-time pacing and the ring without the sound card, so the run doesn't need the EVO 4,
  doesn't touch its mixer, and is the same on a PC and the board. Its own late wake-ups are counted ("late periods").
- **Engine view caveat (audit cnrywwp5)**: every engine-view figure (direness, culls, engine underruns) rests on the
  engine's load estimate, `renderCost`, which on the host runs on the host's clock, not the Deluge's timer. Audit
  cnrywwp5 is checking that estimate; until it reports, read the engine-view columns as the engine's opinion, and the
  host-view columns (call times, codec underruns) as the measurement.

## Deluge reference

From the upstream contributor (not measured here): about 100 raw synth voices, filters off; 50 to 60 with filters.
None of these figures was measured here, and none comes with its firmware version and conditions stated. The official
figures are lower and older than the contributor's.

| Scenario | Deluge (reference) | PC (below) | UNO Q |
| --- | --- | --- | --- |
| a raw | ~100 (community [1], matches the contributor); official: "up to 64" [2], "around 64" for the simplest [3] | pending ramp | pending board run |
| b filtered | ~60 "for normal synths" (community [1]); the contributor says 50-60 | pending ramp | pending board run |
| c fm | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure | pending ramp | pending board run |
| d samples | 24 mono / 12 stereo streaming "with a good SD card" (community [1]); official: "up to 90 unaffected sample voices" [2], "measured up to 110" [3]; timestretch: not found | blocked | blocked |
| e kit | not found | blocked | blocked |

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

## PC, not the board

omarchy-black2: Intel Core i7-10700T @ 2.00 GHz, 16 CPUs, shared with other lanes (load average 6.9 / 7.3 / 6.5 at the
run, 2026-12-21 04:20 UTC). Built in the deluge-host container as CI builds it: 32-bit (`-m32`), the default
`DELUGE_HOST_OPT` (-Og), `-DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON`. Whether that container granted
real-time rights wasn't checked (`guard_given_up` 0). 8 voices, 1 s settle, 0.4 s measured (the smoke steps):

| Scenario | Mode | Block | Limits | N | Started | Culled | Direness max (first, s) | Underruns codec / engine | Mean / p99.9 / worst us | p99.9 / worst x budget | Load % | LPF / HPF on |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| raw | realtime | 32 (ring 128) | as is | 8 | 8 | 0 | 14 (0.001) | 0 / 0 | 48 / 80 / 88 | 0.56 / 0.56 | 3.3 | 0 / 0 |
| filtered | realtime | 32 (ring 128) | as is | 8 | 8 | 0 | 14 (0.002) | 0 / 0 | 81 / 159 / 191 | 0.68 / 0.68 | 5.9 | 8 / 8 |
| fm | realtime | 32 (ring 128) | as is | 8 | 8 | 0 | 14 (0.003) | 0 / 0 | 153 / 372 / 391 | 0.49 / 0.49 | 12.6 | 0 / 0 |
| raw | offline | 32 | lifted | 8 | 8 | 0 | 0 | - | 24 / 35 / 35 | 0.05 / 0.05 | 3.3 | 0 / 0 |

Seen once more, in a full `scripts/pc-suites.sh` run on the same machine (heavier load, not recorded): raw, as is, 8
note-ons at once, **7 started**, 1 culled, no underrun. The burst of voice starts raised direness and the engine
culled to its minimum (`MIN_VOICES` = 7) though the calls stayed under a third of their budget. An engine-view
result (audit cnrywwp5): the smoke tests now run with limits lifted so the suite doesn't hang on it.

The ramp (`VoiceBench --scenario all --from 8 --to 160 --step 8 --limits both`, then `--mode offline --block 32` and
`--block 128`) is **pending**: stopped for the samples fix before it ran. Its estimated time: about 5 s a step
(2 s settle at most, 3 s measured, the step's start and end), 20 steps a scenario and limits, so about 10 min for the
real-time pass (3 scenarios x 2 limits, fewer if a ramp stops two steps after trouble) and 3 min a block size offline:
**about 16 min** on a PC.

## UNO Q

**Pending board run.** From the repo root on the dev machine, with deluq-engine.service stopped, or paused by the
script for the run:

    BENCH_PAUSE_ENGINE=1 ./bench-run.sh

`bench-run.sh` cross-builds VoiceBench (-O2) on the devvm, strips it, checks `~/deluge-run` has room, copies it to
`~/deluge-run/bench/`, and runs the real-time ramp then the offline curves under the board's lock and
`BOARD_RUN_GUARD`, recording the board's uptime before each pass; it brings back the tables and CSVs to
`deluge/build-cross-bench/results-<time>/` and prints them. Without `BENCH_PAUSE_ENGINE=1` it refuses while the
engine service is active and prints the stop command. It **stops the sound for about 16 min**, longer on the A53 if
the ramps run to 160 (each step is at most about 5 s whatever the CPU). `BENCH_OFFLINE=0` halves it.
