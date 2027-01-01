# Voices: how many the engine keeps up with

Dex hfb41yd4. How many voices DeluQ's engine (the Deluge firmware's own, hosted) renders in time, by scenario, as N
goes up, set beside the figures for the Deluge itself. Synths, the Deluge's own FM, the DX7 and wavetables for now: sample streaming (d) and the sample
kit (e) are not in the bench yet (below).

Every measured number in this page is in the generated tables under "Results", which `scripts/bench-summary.py` writes
from the raw results committed in `docs/benchmarks/data/`; CI's `Benchmark tables match their results` step fails if
they differ. The prose around them is hand-written and quotes no measurement. Source constants (the engine's margins)
are quoted from the code.

## What is measured

The harness is `deluge/tests/unit/bench/` on the **bench host profile** (`deluge/tests/unit/firmware/CMakeLists.txt`:
the headless profile, its Codec ring played to the null card, `null_card.h`, in place of the EVO 4):

- `VoiceBench`: the ramp and the offline cost curve. Its options are listed at the top of `voice_bench_main.cpp`; `--estimate` prints how
  long a run takes at most and runs nothing. Each scenario and limits setting runs in a fresh process, so no setup
  leaks into the next. Built by `scripts/pc-suites.sh` so CI catches a break; run by `scripts/bench-protocol.sh`.
- `VoiceBenchTests`: the seams, a suite in `scripts/pc-suites.sh`: the ramp's plan (coarse, halving, confirm runs,
  2 of 3), the cost fit, the pass rule, the time estimate, a step of each scenario (limits lifted, and as is with the
  warm-up's culls counted apart), the offline block budget, a step whose card gets ahead of the engine (late periods
  counted, and the step failed), the culling off at every render with the limits lifted, and the null card's pace.

One **step**: N voices of one scenario, every voice of the step before gone. The note-ons go in 4 at a time, a render
apart (a render starts at most 4, `kMaxVoiceStartsPerRender`), then a **warm-up** to 2.5 s from the first note-on; then
the engine's direness and its `renderHeadroom` are reset, the ring's counts are taken, and the step is measured. Culls in the
warm-up are counted apart ("culled at start") from culls while measuring. Every synth plays the same 48 pitches,
MIDI 36-83, one voice each, and synths are added as N grows, so a voice's pitch doesn't depend on N. Synths are built
in code as the firmware builds a new synth (`setupAsBlankSynth`); every voice holds at full sustain.

The firmware thread runs at SCHED_FIFO 40 (ADR 0009) on one CPU (`--cpu`, default the last); the Codec ring's
player, which the null card paces, at SCHED_FIFO 80 on another (`--pacer-cpu`, default the one before); memory locked.
VoiceBench checks both got real-time priority and stops (exit 3) if not, unless `--allow-ordinary`. A step is **invalid** (rerun, up to 3 times) if the
host's spin guard gave the firmware thread's CPU up or the null card woke a period late.

The **ramp**: coarse steps of 8 from 8 up, 10 s each, until a step fails twice (a first fail is retried: 2 of 3) or a
time cap (which waits for that second run); then halving between the last good N and the first bad one down to 2
voices; then the edge confirmed by 3 runs of 60 s, 2 of which must pass (a failed confirm moves down by 2, then 4, 8
and so on). Optionally the edge held for 5 minutes (`--hold-seconds`), for heat. Short mode skips the halving and the
confirm runs.

A ramp ends in one of two ways, and VoiceBench's `EDGE` line and the "How each ramp ended" table say which: at a
**limit** (some N failed) or only at a **floor** (nothing failed before the time cap or the ramp's top, so the real
limit is higher). The short and full modes play `raw`, `filtered` and `fm` under a time cap, so theirs can be floors.
The `dx7` mode plays `dx7-modern`, `dx7-mki` and `wavetable` with no time cap and a top of 160 voices, nearly three
times the target of 56, then halves the gap and confirms the edge with long runs. The `filters` mode takes the offline
curve of `raw` and of each filter by itself. At 16 voices it times renders of 1 to 5, 15 to 17, 31 to 33 and 125 to 128
frames (a tick cuts a render short) and the first render after a change of filter in held notes (`--mode switch`). Then it
times the start of chords of 4, 8 and 16 notes, and ramps `filtered` and `lp24-res` from 64 up by 16, lifted.

The **offline** curve: each scenario rendered at a fixed 32- and 128-frame block, no codec, limits lifted; the mean
render time against N, fitted with a least-squares line, gives the N at which a block's render takes its whole budget.

### Scenarios

| | Scenario | What |
| --- | --- | --- |
| a | `raw` | Subtractive, osc 1 and 2 SAW, LPF mode OFF, HPF mode OFF. Not the new synth's supersaw: that renders only on ARM. |
| b | `filtered` | The same with LPF TRANSISTOR_24DB and HPF HPLADDER, their frequencies inside their ranges so neither is bypassed: each held voice's `filterSet.isLPFOn()` / `isHPFOn()` after its last render is counted in the CSV's `lpf_on` / `hpf_on`. |
| c | `fm` | `setSynthMode(FM)` (which turns both filters off, as on the Deluge), modulators 1 and 2 up. |
| f | `dx7-modern` | The firmware's new DX7 synth (`setupAsBlankSynth(..., true)`: oscillator 2 down) with the patch below, engine mode set to Modern, LPF and HPF OFF. |
| g | `dx7-mki` | The same patch and synth, engine mode set to MkI. |
| h | `wavetable` | Oscillator 1 WAVETABLE, oscillator 2 down, LPF and HPF OFF. The table is made in code (4 waves of 2048 samples, from a sine to a saw of 200 harmonics) and set up by the firmware's own `WaveTable::setup()`; its position is fixed between the second and third waves, so a voice reads both and crossfades. |
| i | `lp12`, `lp24`, `lp24-res`, `lpdrive`, `lpdrive-res`, `svf`, `hp`, `hp-res` | `raw` with one filter running, so its cost is the row less `raw`'s: the 12 dB, 24 dB and drive low-passes, the state variable filter (band) and the high-pass ladder, `-res` with a lot of resonance, where a ladder saturates and the drive one runs at twice the rate. `--scenario filters` runs `raw` and all of these; `all` leaves them out. |
| d | samples, time stretch off and on | **Not yet in the bench** (below). |
| e | kit, many sample rows | **Not yet in the bench.** |

The CSV's `on_engine` counts the held voices sounding from what their scenario is about: for the DX7, a voice with a DX7
voice of its own whose patch renders on that scenario's engine; for the wavetable, a voice on the bench's table. A step
where any held voice isn't is invalid. CSVs from before the DX7 scenarios lack the column.

**The DX7 patch** (`dx7Patch()` in `voice_bench.cpp`; made for the bench, not a factory voice): algorithm 5, three pairs
of a modulator on a carrier. Carriers (operators 1, 3, 5) at level 90 and 1, 2 and 3 times the note; modulators (2, 4,
6) at level 78 and the same ratios; feedback 6 on operator 6; every envelope at full rate and level until the note
ends; no LFO, velocity, key scaling or detune. `VoiceBenchTests` checks that switching off any operator, or the
feedback, changes the sound by over a tenth in both engines, and that it holds its level. The engine mode is set
because Auto changes to MkI by itself for algorithms 4 and 6 with feedback.

On ARM the Modern engine renders five of these six operators with the Deluge's own NEON kernel; the one with feedback
goes through plain C, as on the Deluge, so a patch without feedback would be cheaper. The MkI engine is plain C
throughout. A PC has no NEON: both are C there, one more reason its figures say nothing about the board's.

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

Since 2026-12-25 VoiceBench renders in whole periods, as DeluQ does ([render lengths](render-lengths.md)). Runs before that
rendered upstream's lengths, which `DELUQ_WHOLE_PERIODS=0` puts back. That is for the ramps; the offline curves' blocks are fixed.

## Definitions

- **Sustained N** (limits as is, the engine's culling as it ships): the largest N whose steps pass with every voice
  started, none culled in the warm-up or while measuring, and no late period; below the smallest N that doesn't. If
  any N held its confirm runs, the largest of those, here and for the lifted ceiling.
- **Lifted ceiling** (limits lifted: the bench sets `AudioEngine::bypassCulling` before every render, so no voice
  is culled): the largest N whose steps pass with every voice started and no late period. Near misses are reported
  (the CSVs' `engine_near_misses`) and don't decide a step: before the idle fix (below) they
  happened with the engine idle.
- An N **holds** if its passing steps outnumber its failing ones (pass, or fail-pass-pass), counting its confirm runs
  only if it has any. Invalid steps don't count. "†": the edge had no confirm runs (short mode). "≥": nothing failed
  before the ramp stopped (time cap).
- **Offline predicted N_max**: from the fit of mean render time against N, the N at which a block's render takes its
  budget (32 frames = 725.6 us, 128 frames = 2902.5 us), rounded down.
- **Late period**: a period the card takes before the engine has rendered all its 32 frames (GLOSSARY.md), counted by the
  Codec ring exactly as in deluq. ALSA's -EPIPE count can't see it. The CSVs' `codec_underruns`.
- **Late wake-up**: the null card itself woke after a period's time, so the engine had less than real time to render in:
  the machine's lateness, which makes the step invalid. The CSVs' `late_periods`, a name from before the Codec ring.
- **Engine view**: `AudioEngine::cpuDireness`, `renderHeadroom` (underruns, near misses, fewest queued), culls. The
  engine's own opinion, from its own clock and its own reading of the ring position.

### What the engine sees of the ring

The Deluge's DMA moves one sample at a time. The bench runs deluq's own Codec ring (`codec_ring.cpp`) and its player, with
the null card where deluq has the EVO 4. So the engine sees the ring as in deluq: a period leaves it once the card has room
for it, the position moves on at once, up to 32 samples pessimistic, and periods taken close together are shown apart. Late
periods are counted in one place, by the ring. Results on the null card are kinder than on the EVO 4: there is no USB
scheduling, and no bunched periods but the machine's own. A claim about deluq with the EVO 4 needs the engine-late counters
in deluq itself (`engine_late.h`). Each step's CSV row carries the engine's culls by path (`culls_hard`, `culls_soft`,
`culls_under_min`, `culls_skipped`) and its direness rises, from engine patch 0009. Runs from before #81 lack those columns.

**Every result below is from the old setup** (`codec_position` is `alsa` or `edge` in its CSVs, and `ring` from now on).
The bench then had a codec and a ring of its own. It showed the engine the position as deluq's player did before #122,
with the period being taken still counted as queued, up to 32 samples optimistic; and it counted late periods
from the engine's write position. The old figures are kept, but don't compare them with deluq as it is now, or with new ones.
The board hasn't been measured on the Codec ring yet.

### History: hold-ups between the main loop's slices, up to 2026-12-25

The bench runs the main loop in slices of 0.1 s and looks at the voices between them. The firmware's thread was real-time
only inside a slice (`host_main::run()`), so ten times a second it was an ordinary thread for a moment, and any other
ordinary thread on its CPU could take it, for a tick (4 ms on the board) or so. deluq's thread is real-time for as long as it plays,
so this was the bench's alone. It shows in the results as a single event at any N, however light the load: direness 14 with 32
to 64 frames queued, often a cull, or 4 to 5 late periods with 96 queued (a hold-up longer than the ring, which the engine can't see).

The evidence is in the CSVs' `direness_first_s`: of the hold-ups in the first 12 s of steps under 40 % load in the board's runs, 23 of 24 came 2 to 13 ms
after a multiple of 0.1 s (each slice takes about 0.14 ms more than 0.1 s, so the excess grows along a step).

Now the thread is real-time from the warm-up to the end of the measuring, and a step is invalid if it is ever found ordinary between two
slices. **Every run from before that is a floor**: a ramp could stop, or a long run fail, on one of these events with the
engine at a fraction of its time. The board's worst cases are `fm` (lifted, 104) in uno-q-20261222-short and `wavetable` (lifted,
80) in uno-q-20261223-dx7. The offline curves are not touched by it.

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
| black2-20261223-dx7 | omarchy-black2: bare metal, rootless podman deluge-host, -m32 -O2 | Intel(R) Core(TM) i7-10700T CPU @ 2.00GHz, 16 CPUs | -O2 x86_64 GNU 14.2.0 | eb61e3f | 2026-12-24T00:23:50Z | dx7 | 0.98 0.63 1.00 | 32.3 / 42.5 |
| uno-q-20261222-short | UNO Q (4 x Cortex-A53), board | CPU part 0x801, 4 CPUs | -O2 armv7l GNU 14.2.0 | 68cc912 | 2026-12-22T15:22:43Z | short | 0.74 0.64 0.64 | 15.4 / 14.6 |
| uno-q-20261223-dx7 | UNO Q (4 x Cortex-A53), board | CPU part 0x801, 4 CPUs | -O2 armv7l GNU 14.2.0 | 83b17d0 | 2026-12-24T01:30:17Z | dx7 | 0.77 0.50 0.47 | 32.3 / 66.7 |

#### Headline

| Run | Governor | Scenario | Sustained N (as is) | Lifted ceiling | Offline predicted N_max (32 / 128) | Deluge reference |
| --- | --- | --- | --- | --- | --- | --- |
| black2-20261222-full | powersave | raw | ≥120 | ≥120 | 1359 / 1946 | ~100 (community [1]); official: "up to 64" [2], "around 64" for the simplest [3] |
| black2-20261222-full | powersave | filtered | ≥136 | ≥152 | 479 / 552 | ~60 "for normal synths" (community [1]); the upstream contributor says 50-60 |
| black2-20261222-full | powersave | fm | 132 | ≥120 | 604 / 793 | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure |
| black2-20261222-short-late2 | powersave | raw | ≥128 | ≥80 | 1398 / 2044 | ~100 (community [1]); official: "up to 64" [2], "around 64" for the simplest [3] |
| black2-20261222-short-late2 | powersave | filtered | ≥128 | ≥128 | 493 / 549 | ~60 "for normal synths" (community [1]); the upstream contributor says 50-60 |
| black2-20261222-short-late2 | powersave | fm | ≥128 | ≥128 | 713 / 795 | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure |
| black2-20261223-dx7 | powersave | dx7-modern | ≥160 | 158 | 427 / 650 | "~48-56 ish voices is reasonable" (its author [4]); "about 50 voices" (a second tester [4]); informal, no patch or version given |
| black2-20261223-dx7 | powersave | dx7-mki | ≥160 | ≥160 | 304 / 629 | not found: [4] says only that the "modern" engine is the one with high polyphony |
| black2-20261223-dx7 | powersave | wavetable | ≥160 | 146 | 362 / 398 | not found |
| uno-q-20261222-short | performance | raw | ≥128 | ≥112 | 497 / 1051 | ~100 (community [1]); official: "up to 64" [2], "around 64" for the simplest [3] |
| uno-q-20261222-short | performance | filtered | 96 † | 104 † | 192 / 253 | ~60 "for normal synths" (community [1]); the upstream contributor says 50-60 |
| uno-q-20261222-short | performance | fm | ≥112 | 96 † | 485 / 788 | ~100 without filters (community [1]); filters "double the cpu load per voice" in FM [1]; no official figure |
| uno-q-20261223-dx7 | performance | dx7-modern | 100 | 102 | 192 / 351 | "~48-56 ish voices is reasonable" (its author [4]); "about 50 voices" (a second tester [4]); informal, no patch or version given |
| uno-q-20261223-dx7 | performance | dx7-mki | 68 | 56 | 130 / 177 | not found: [4] says only that the "modern" engine is the one with high polyphony |
| uno-q-20261223-dx7 | performance | wavetable | 140 | 78 | 278 / 415 | not found |

† not confirmed by long runs. ≥: no step failed before the ramp stopped.

#### How each ramp ended

A limit (voices failed at some N) or only a floor (nothing failed before the ramp stopped, so the real limit is higher).

| Run | Governor | Scenario | As is | Lifted |
| --- | --- | --- | --- | --- |
| black2-20261222-full | powersave | raw | floor: nothing failed up to 120 | floor: nothing failed up to 120 |
| black2-20261222-full | powersave | filtered | floor: nothing failed up to 136 | floor: nothing failed up to 152 |
| black2-20261222-full | powersave | fm | limit: 134 failed (late audio) | floor: nothing failed up to 120 |
| black2-20261222-short-late2 | powersave | raw | floor: nothing failed up to 128 | floor: nothing failed up to 80 |
| black2-20261222-short-late2 | powersave | filtered | floor: nothing failed up to 128 | floor: nothing failed up to 128 |
| black2-20261222-short-late2 | powersave | fm | floor: nothing failed up to 128 | floor: nothing failed up to 128 |
| black2-20261223-dx7 | powersave | dx7-modern | floor: nothing failed up to 160 | limit: 160 failed (late audio) |
| black2-20261223-dx7 | powersave | dx7-mki | floor: nothing failed up to 160 | floor: nothing failed up to 160 |
| black2-20261223-dx7 | powersave | wavetable | floor: nothing failed up to 160 | limit: 154 failed (late audio) |
| uno-q-20261222-short | performance | raw | floor: nothing failed up to 128 | floor: nothing failed up to 112 |
| uno-q-20261222-short | performance | filtered | limit: 104 failed (late audio) | limit: 112 failed (late audio) |
| uno-q-20261222-short | performance | fm | floor: nothing failed up to 112 | limit: 104 failed (late audio) |
| uno-q-20261223-dx7 | performance | dx7-modern | limit: 116 failed (voices culled) | limit: 104 failed (late audio) |
| uno-q-20261223-dx7 | performance | dx7-mki | limit: 72 failed (late audio, voices culled) | limit: 88 failed (late audio) |
| uno-q-20261223-dx7 | performance | wavetable | limit: 148 failed (late audio) | limit: 80 failed (late audio) |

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
| dx7-modern | "~48-56 ish voices is reasonable" (its author [4]); "about 50 voices" (a second tester [4]); informal, no patch or version given | ≥160 / 158 (black2-20261223-dx7, powersave) | 100 / 102 (uno-q-20261223-dx7, performance) |
| dx7-mki | not found: [4] says only that the "modern" engine is the one with high polyphony | ≥160 / ≥160 (black2-20261223-dx7, powersave) | 68 / 56 (uno-q-20261223-dx7, performance) |
| wavetable | not found | ≥160 / 146 (black2-20261223-dx7, powersave) | 140 / 78 (uno-q-20261223-dx7, performance) |
| kit | not found | not in the bench yet | not in the bench yet |
| samples | 24 mono / 12 stereo streaming "with a good SD card" (community [1]); official: "up to 90 unaffected sample voices" [2], "measured up to 110" [3]; time stretch: not found | not in the bench yet | not in the bench yet |

#### Targets

Only the UNO Q's runs answer a target; a PC's say nothing about the board.

| Scenario | Target (voices, as is) | UNO Q |
| --- | --- | --- |
| dx7-modern | 56 | reached (100) (uno-q-20261223-dx7, performance) |
<!-- bench-summary:end -->

Reading uno-q-20261223-dx7: its lifted figures for dx7-mki (56) and wavetable (78) are lower than the as-is ones, though
lifting limits costs nothing. One underrun fails a step, and each failed long run moves the edge down by twice as much as
the one before: dx7-mki went from 88 straight to 56, trying nothing between, and wavetable stopped at 80 on late audio
with an average render well inside its budget. Read them as floors. The build was -O2; the deployed one is now -O3.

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

4. The pull request that added the DX7, https://github.com/SynthstromAudible/DelugeFirmware/pull/1114: its author,
   2024-01-29: "polyphony is quite high, at least with the "modern" style engine which has a SIMD implementation.
   (~48-56 ish voices is reasonable)"; a second developer trying it, 2024-03-17: "Seems to get about 50 voices".

**The DX7 reference is an informal developer figure, not a measured spec**: neither says the patch, the filters, the
firmware build, or what counted as too many. The target for `dx7-modern` is the top of that range, 56, sustained (limits
as is). No figure for the MkI engine was found; the same comment implies only that it is lower.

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
    BENCH_PAUSE_ENGINE=1 BENCH_MODE=dx7 ./bench-run.sh     # the DX7 and wavetable scenarios
    BENCH_PAUSE_ENGINE=1 BENCH_MODE=filters ./bench-run.sh # each filter by itself

`bench-run.sh` cross-builds VoiceBench (the deployed build's optimization, `cross/board-build.cmake`) on the devvm, copies it with `scripts/bench-board.sh` and
`scripts/bench-protocol.sh` to `~/deluge-run/bench/`, and runs them under the board's lock and `BOARD_RUN_GUARD`.
`bench-board.sh` prints the time estimate as it starts. By default it tunes the board for the run only: every cpufreq
policy to performance, every IRQ that can move and `system.slice` / `init.scope` (`systemctl set-property --runtime`)
off the engine's CPU. Every value is saved first and put back when the run ends, however it ends (exit, failure,
Ctrl-C, a dropped ssh), each printed and kept in the results' `tune.log`. Nothing outlasts a reboot. `BENCH_TUNE=0`
runs on the board as it is. The EVO 4 is never opened. Without `BENCH_PAUSE_ENGINE=1` it refuses while the engine
service is active and prints the stop command. The results come back to `docs/benchmarks/data/uno-q-<date>-<mode>/`;
then run `python3 -I scripts/bench-summary.py` and commit both.
