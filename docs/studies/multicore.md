# Rendering on several cores: a study

**Verdict (2026-12-24): not worth its cores as it stands. Park it; don't merge.** On the board two lanes render DEMO 1.18 times
and a dense song 1.22 times as fast as upstream's code, not the 1.5 times modeled here before, and the helper is awake for
nothing 15 % of the time. The prototype's own bookkeeping is part of that: the lanes' way on one thread is 15 % slower than
upstream's. Most of it is probably two clock reads a voice, each a system call on the board (*guessed*; taken out since, not
measured again). Without them two lanes should come to about 1.3 times (*modeled*). That is still a second core for a gain that
work on one core may match, and one core's savings help everything else too.

Whether it helps the slow renders isn't known. The board run's 99 % and 99.9 % figures can't say, by a fault in how this
study reported them ("What the board run can't say"). Look at this again if a real song overruns one core. Eric's answer for
that day: a setting, off by default.

The prototype, its checks and its tools are on the branch `multicore-study`, in the files named here; only this page is on
master.

## The board run (measured, 2026-12-24)

`multicore/board-run.sh`: 30 s of each song at the sound card's pace with the engine stopped, 32 frames at a time, three
rounds; the means agree within 3 % from round to round. The render's time, % of real time:

| Song | Upstream's code | Lanes' way, 1 thread | 2 lanes | 3 lanes | Gain, 2 / 3 lanes |
| --- | --- | --- | --- | --- | --- |
| DEMO | 15.8 | 18.1 | 13.4 | 12.0 | 1.18x / 1.31x |
| dense | 44.2 | 51.2 | 36.3 | 31.3 | 1.22x / 1.41x |

- The sound was the same to the bit with the lanes' way on 1, 2 and 3 lanes.
- Waits for a helper: 194 us at worst, none over 300.
- One helper was awake with nothing to do for 4.6 s of dense's 30 s (2.3 s with DEMO), and rendered about 5 s of voices.

### What the board run can't say

It gives each window's time as a share of the window's own length. A song tick cuts the window before it short, usually to 4 or
5 frames, and such a window costs a good part of a whole one: so its share is huge and its time is not. On the PC's trace of the
same songs the top 0.1 % by share were all such windows (28 of 28, both songs), and 9 in 10 of the top 1 %. So dense's "99.9 %:
212 %" is most likely about 190 us for a 4-frame window, not 1.5 ms. The means aren't affected.

Marks: *measured*, *read* (from the source), *modeled*, *guessed*.

## The split

A sound's voices are rendered at the same time; everything else stays on the firmware's thread, in upstream's order.

- The seam is the linker's (`--wrap`) on `Voice::render()`: no engine source changes for it. On the call for a sound's
  first voice, `voice_lanes.cpp` renders all of its voices with `lane_crew.cpp`'s threads; the loop's later calls are
  answered with those results. A changed signature stops the build (a `static_assert`); a call that isn't the one foreseen
  is counted and turns the lanes off.
- The engine patch only makes what voices use as working memory one per thread (`DELUQ_LANE_LOCAL`): 14 files, a line or
  two in most (waves.h/.cpp, voice.cpp, voice_virtual_analog.cpp, patcher.cpp, patch_cable_set.cpp, fm_core.h, filter.h/.cpp,
  filter_set.cpp, audio_engine.h/.cpp, oscillator.cpp, wave_table.cpp). Without the
  build flag `DELUQ_LANES` each of them is upstream's code. Written as plain edits here, not yet as a numbered patch.
- Random numbers: each shared-out voice gets a sequence of its own, from one draw per sound, so the number of lanes
  changes nothing.
- On the firmware's thread as before: sampled voices, live inputs, physical models, notes with locks, and any synth mode or
  oscillator that upstream adds, until somebody has looked at it.
- A voice that ends during its render is freed at its own call, as upstream does. A DX7 voice's memory goes back to its
  pool there too, not on the helper.
- Helpers sleep, at no cost, until the voices' work passes 35 % of the time it is for, and again when it has been under 20 %
  for 2 s. The work is counted over all lanes, so helping doesn't switch itself off. At most 3 lanes of 4 cores; 2 is the plan.
- `DELUQ_LANES` in the environment: 1 (off, the default), 2, 3, or `solo` (the lanes' way on one thread).

## The bits (measured)

DEMO and dense, 1, 2 and 3 lanes: the same to the bit, on x86, as the ARM build under qemu (dense on 2) and on the board.

- Off is upstream: 40 s of DEMO in 128-frame windows has the golden hash (`scripts/song-render.sha256`, demo-40s-x86).
- Lanes against off, DEMO: signal -16.4 dBFS, difference -63.2 dBFS, largest 279 of 32768. Expected from the random
  numbers' new order (the ladder filter's noise, random phases); not yet shown to be only that.
- "dense" is DEMO with its four synths three times over and reverb and delay up (`tools/dense.py`; factory content, so the
  song isn't in the repo).

## The worst renders (measured by instruction count, so without noise)

ARM build under qemu, one thread, 20 s in 32-frame windows, the song tick and the note starts counted in
(`tools/windows.c`, `tools/wwin.py`):

| Thousand instructions | DEMO, median | DEMO, worst 20 | dense, median | dense, worst 20 |
| --- | --- | --- | --- | --- |
| whole window | 147 | 199 (mean of the 20) | 418 | 518 |
| `Voice::render()` | 123 (mean window) | 131 | 357 (mean window) | 390 |
| song tick | 0.4 | 42 | 0.5 | 56 |
| of it, starting 3.5 / 4 notes | | 21 | | 23 |

- The worst window is 1.4 times DEMO's median and 1.25 times dense's. 75 % of dense's worst windows is still voices, which
  the lanes share out; the tick is 11 %.
- The tick's note starts are mostly `Voice::noteOn()` (19 of dense's 23), of it 8 the new voices' first patching (seen in the
  worst window). Finding a voice is 1; there is no allocation to speak of. The other half of the tick is the clips' own work.
  Neither is worth moving to another core. Upstream already spreads the starts over windows (at most 4 a render).
- What this can't show is cache misses. A tick runs code and data that are cold, so on the board it costs more than its
  instructions say: there, two-render calls, a quarter of them with a tick, took 8.6 us a sample against 5.1.

## Slow windows: what is known, and how to find the rest

By instructions the slowest windows are 1.25 (dense) to 1.4 times (DEMO) the median. What they take on the board, in
microseconds, hasn't been measured. `multicore/slow-windows.sh` does it, with the core's own counters read around each
window's song tick and render: cycles, instructions, misses in the first-level caches, the second and the address
translation, and mispredicted branches. It runs asleep between windows (as live), awake between them, and with no pause, 3
rounds each: about 10 minutes, no settings changed. `slow-windows.py` then compares the slowest 0.1 % of whole windows with
the middle tenth. What each outcome would mean:

| Outcome | Meaning | Then |
| --- | --- | --- |
| asleep is slower than awake, same instructions, more second-level misses | the core loses its caches when it idles | propose a run with the deepest idle state off (a system change: ask) |
| awake is slower than no pause | the pause itself, not idling: other work in the shared cache | look at what else runs on the four cores |
| slow windows have a tick, and more instructions explain most extra cycles | it is work | the list below |
| slow windows have a tick, same instructions but far more instruction and second-level misses | the tick's code and data are cold | spread or warm the tick's path; more cores won't help |
| the slowest are the preempted ones | the kernel, not the engine | placement and priorities |

Also worth knowing: a 32-frame window spends 42 % (DEMO) and 38 % (dense) of its instructions on what doesn't depend on its length
(*measured*, from 32 against 128 frames). So the window a tick cuts to 4 frames costs nearly half a whole one, right
before the tick and a whole one.

## One core first

ARM instructions; share of the 20 dearest windows (DEMO / dense). The gains are guesses, of a whole window, until tried.

| | Where | Share | Idea | Gain, guessed |
| --- | --- | --- | --- | --- |
| 1 | `Oscillator::renderOsc()` and `Voice::renderBasicSource()`: set-up for each unison part, nearly all of it whatever the length | 11 % / 13 % | work out once per oscillator what its parts share | 4 %, and about 10 % of a cut window |
| 2 | `Voice::render()` | 15 % / 16 % | in DEMO 58 % of it is one preset's old clipping, 67 instructions a sample: take the per-sample choices out of the loop | 3 to 4 % with such a preset, else little |
| 3 | `LpLadderFilter`, about 60 instructions a sample | 15 % / 18 % | two voices at a time; upstream's own note calls it a big change | 5 %, and dear to keep |
| 4 | a new voice's first patching, only in windows with a tick | 5 % / 2.5 % | work out only what the preset uses | 1 to 2 % of those windows |
| 5 | `renderWave()` | 12 % / 14 % | NEON already | small |

Hardware division (Dex 6nwhrroe): 32-bit software division is 0.3 % of the dearest windows' instructions, so it can't give a
render more than that. An earlier build with it (`v7ve`, `docs/benchmarks/build-flags.md`) was 2 % faster on DEMO and 2 % slower
on voices alone. Not worth it for rendering; the scheduler's own divisions weren't looked at.

## The model that was wrong (`handoff.c` on the board, modeled, `tools/model2.py`)

`handoff.c` on the board, the main thread on CPU 2 and one helper on CPU 3, 13,774 periods a mode (10 s: short; rare events
would be missed). Microseconds, median / 99 % / 99.9 % / worst:

| | A sleeping helper starts | The caller then waits for it | A spinning one starts |
| --- | --- | --- | --- |
| engine stopped | 5.9 / 8.8 / 16.7 / 40.7 | 4.4 / 6.5 / 13 / 37 | 0.1 / 0.1 / 0.1 / 0.6 |
| engine playing | 9.1 / 52 / 263 / 378 | 5.6 / 34 / 264 / 526 | 0.1 / 0.2 / 3.9 / 18 |

So the long tails were the engine holding the tool's threads up. In the real thing the engine is the caller. (A first run,
`multicore/handoff-board-20261224.txt`, had the engine playing and helpers on CPU 0, which takes every device's interrupts,
and was worse.) The model with the "engine stopped" figures, microseconds of a 726 us period, mean / 99 % / worst:

| Lanes | DEMO | dense |
| --- | --- | --- |
| 1 | 115 / 135 / 136 | 337 / 388 / 397 |
| 2 | 78 / 92 / 103 | 220 / 250 / 269 |
| 3 | 67 / 75 / 91 | 181 / 198 / 212 |

The board gave 1.18 and 1.22 on two lanes. Not in the model: the prototype's own bookkeeping, song ticks, cache misses, and the two
cores' share of one second-level cache and memory.

**The wait's bound.** Choice: no copy of a voice, and no promise the design can't keep. The firmware's thread waits for at
most one voice per helper, already begun: its render (5 to 10 us, *modeled*) plus however long the kernel holds that helper up.
The second part has no bound in software. It is made small by placement (the helper on a core with no interrupts and no
real-time thread above it), and the lanes turn themselves off when waits are long. Handing out voices in another order
shortens the first part, which is the small one.

## Where a render's time goes

Measured: ARM instructions, the board's own build under qemu 10.0.2 with `tools/levels.c`, 32-frame windows, as a share of
`AudioEngine::renderAudio()`.

| | DEMO | dense | 48 DX7 Modern | 48 DX7 MkI | 48 filtered |
| --- | --- | --- | --- | --- | --- |
| `Voice::render()` | 85 % | 84 % | 96 % | 98 % | 95 % |
| reverb and delay | 0 % | 6 % | 0 % | 0 % | 0 % |
| song effects | 3 % | 1 % | 2 % | 1 % | 2 % |

What each split could give at best (*modeled*: `tools/makespan.py`, the songs' real voices, handing over costs 1 us; mean
gain on 2 / 3 / 4 cores):

| Split | DEMO | dense |
| --- | --- | --- |
| a sound's voices | 1.56 / 1.93 / 2.23 | 1.56 / 1.93 / 2.23 |
| whole outputs | 1.35 / 1.35 / 1.35 | 1.70 / 2.26 / 2.54 |
| every voice of the song in one pool | 1.66 / 2.15 / 2.57 | 1.70 / 2.21 / 2.63 |

At 10 us to hand over, the first falls to 1.29 / 1.48 / 1.65. Handing over, on the PC (*measured*, `handoff.c`): 0.1 to
0.2 us to a spinning helper, 6 to 9 us to a sleeping one, plus 1 to 3 us for the call that wakes it. So helpers spin for
50 us after a voice, then sleep.

## Upstream (709 commits in 12 months, measured)

- `Voice::render(`'s signature and its one call: no change. The existing declarations the patch marks: no change.
- The patch as it is now, but for the virtual analog file, which didn't exist yet, put on upstream of 2025-12-17
  (`tools/replay.sh`; `patch` with fuzz, since its context has DeluQ's other patches in it), then upstream's 704 later commits
  merged one by one: 0 conflicts. That tests the text, not that each step builds.
- The silent danger is real: upstream gave the voices' path new shared working memory twice, on 2026-12-05 (virtual analog)
  and 2026-12-21 (physical models). Neither would have conflicted.
- Splitting whole outputs instead would mean making the allocator, the voice pools, sample reasons and arpeggiator
  note-ons safe, in files upstream changes often (sound.cpp 45 commits, song.cpp 57, kit.cpp 24).

## Threads and cores

Two lanes are the plan. Priorities are *read* from `host_realtime.h` and ADR 0009 where they exist; CPU needs are from
`docs/benchmarks/board-tuning.md` where given, else not measured.

| Thread | Priority | Core | CPU |
| --- | --- | --- | --- |
| card player (ALSA) | FIFO 80 | any | not measured alone; copies 32 frames a period |
| device interrupts: USB, eMMC, Wi-Fi | above all threads, or FIFO 50 where threaded | CPU 0 | not measured |
| card reader | FIFO 45 | any | nearly always waiting for the card |
| firmware | FIFO 40 | any; proposed CPU 2 | 42 % of a core with DEMO |
| Ableton Link (to come) | proposed FIFO 35 | proposed CPU 0 or 1 | unknown |
| MIDI writer | FIFO 30 | any; proposed CPU 0 or 1 | wakes every 0.5 ms |
| voice helper | FIFO 25 | proposed CPU 3 | 0 while asleep; the voices it takes, and its waiting awake |
| recorder, kiosk, HDMI, LED grid (to come), Wi-Fi's software | ordinary | any; best off CPU 3 | not measured |

A helper below those can be held by each for as long as it runs; the kernel moves a waking real-time thread to a core with
less urgent work, so with a core free that should be rare (*guessed*). Keeping them off CPU 3 is a CPU mask per thread, which
`board-tuning.sh` could set and undo; not written.

## The guard: what stops an upstream sync from adding something the voices share

Three checks. Between them they found five shared things the source reading had missed, all now one per thread or put
right: the two filter buffers, the envelope stages' counter, the oscillator sync buffer, and parameter values worked out at
a voice's first read (seen while following up the list; the lanes now do it before a batch).

- **The list** (`scripts/lane-globals.py`): from the object files, every writable global `Voice::render()` can reach, against
  `multicore/lane-globals.txt`, where a person says why each is safe. Takes 4 s, needs no song, and names the way it was
  reached. It can't see shared heap objects. Its first form also missed the sync buffer, which is in a section of its own;
  fixed. 19 are on the list now.
- **The overlap check** (`DELUQ_LANES_CHECK`): the engine built so that every load and store is looked at, rendered on one
  thread. Fails if two voices touch the same byte, or if what the sound does between two calls touches what a later voice
  uses. Finds it on every run, without luck, but only in what is rendered: 18 kinds of voice (0 overlaps), DEMO (747 million
  accesses, 0) and the dense song (2.2 billion, 0). So computing the voices ahead of their calls is safe for these.
- **The bits** (`voice_lanes_tests.cpp`): each kind of voice on 2 and 3 lanes against one. Before the fix it failed on the
  sync buffer as well.
- The lanes' threads (`lane_crew_tests.cpp`) pass the thread sanitizer, built by hand; with a memory order weakened on
  purpose they fail it. The engine itself is 32-bit, which that sanitizer doesn't do.

Ways back, if a sync breaks this: build without `DELUQ_LANES` (upstream's code), or run with one lane.

## Where it gives nothing

- A song of samples: DEMO's kit four times over, its synths stopped. No voice is shared out, no gain (*measured*).
- One FM1-8P track by itself: see the next section.

## Hosted engines as jobs (FM1-8P, later others): not built

A hosted engine is one engine per track, no Deluge voices, 3 to 5 % of a core each (the FM1-8P lane's figure): about 29 us of
a 726 us period at 4 %. One engine may only be touched by one thread at a time, so its block is one job. Its sound needs
the result at once, so a job started inside `Sound::render()` only trades places with the caller. To gain, every such
track's block is started at the head of the song's render, into a buffer of the engine's own, and collected by its sound.

| | A sound's voices (the prototype) | Hosted engines' blocks |
| --- | --- | --- |
| Gain, *modeled* on 2 lanes | dense song: 337 to 220 us a render | at most what the engines cost: 4 tracks at 4 %, 116 us off the caller |
| Helps songs with | many ordinary synth voices | several such tracks; nothing with none |
| Shares | what the guard found; upstream can add more | by design nothing: no voice pool, no culling, no working memory of the Deluge's. `Sound::render()`'s static `sound_memory` stays out of it if the engine has its own buffer |
| Order | exact | notes of the window's tick are known at the head; what `Sound::render()` itself decides (arpeggiator notes, patching) is not, and would come a render (0.7 ms) late, or need to be worked out first |
| Upkeep | 14 upstream files, a line or two in most, and the guard | one call at the head of the song's render, near patch 0007's; the engine is our own code |
| Late helper | waits for one voice | the same rule: the caller takes a block nobody has begun, and waits for one begun, up to 29 us and any hold-up |

So hosted engines are the safer job and the cheaper one to keep, and the smaller gain: they can't help a heavy song of today.
The two fit one helper. `LaneCrew` runs any job; engines' blocks would be offered first and taken while the caller is busy
with what can't be shared (effects, kits, the song's own effects, about 50 us of the dense song's render), voices between.
By hand, for the dense song with 4 such tracks: 453 us on one lane, about 280 with both kinds shared out. That needs a crew
that can hold two offers at a time; today's holds one.

## Left, if it is taken up again

Measure without the clock reads; a shorter spin; peak voices by lanes; the list and the overlap check as CI jobs; a numbered
patch; the replay with builds.
