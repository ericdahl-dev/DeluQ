# Rendering on several cores: a study

**Where this is (2026-12-24, evening): ready to be measured on the board; never to be merged from here.** So far it says go
on, with 2 lanes. The worst renders are mostly voices, which the lanes share out, and the board hands work over in 6 us (41
at worst). The prototype renders DEMO and a dense song the same to the bit on 1, 2 and 3 lanes, on x86 and as the ARM build
under qemu, and 18 kinds of voice on a PC (19 on ARM); a check of every load and store finds nothing they share. With the
lanes off, DEMO has master's golden hash on both. What it gains on the board is a model until `multicore/board-run.sh` has
run there: 1.5 times, mean and worst, for the dense song.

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

## Results so far (measured, x86, 32-frame windows, 20 s, one run each)

| Song | Lanes | Render, % of real time | Gain | 99.9 % window | Worst window | Longest wait for a helper | Same as solo |
| --- | --- | --- | --- | --- | --- | --- | --- |
| DEMO | off | 7.99 | | 21.9 % | 49.9 % | | differs, as expected |
| DEMO | solo | 8.07 | 1 | 24.0 % | 39.6 % | | |
| DEMO | 2 | 5.18 | 1.56x | 18.6 % | 28.0 % | 22 us | to the bit |
| DEMO | 3 | 4.46 | 1.81x | 18.1 % | 31.3 % | 22 us | to the bit |
| DEMO | 4 | 4.67 | 1.73x | 19.1 % | 31.2 % | 41 us | to the bit |
| dense | solo | 24.82 | 1 | 59.3 % | 88.7 % | | |
| dense | 2 | 17.26 | 1.44x | 49.6 % | 88.0 % | 26 us | to the bit |
| dense | 3 | 15.09 | 1.64x | 47.2 % | 83.8 % | 38 us | to the bit |

The gains above are from before helpers slept when a song is light. The worst and 99.9 % windows are the busy PC's noise, not the songs': see the next section. A window is its render
over its own length.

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

## With the board's hand-over (modeled, `tools/model2.py`)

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

Two lanes: 1.5 times the mean and the worst render of the dense song. A third takes a further fifth off, for a core that has
other uses. Not in the model: song ticks, cache misses, and the two cores' share of one L2 cache and memory.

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

## Left to do

1. On the board, engine stopped: `multicore/board-run.sh`, DEMO and dense. The build is any board build with
   `-DDELUQ_LANES=ON`, target HeadlessTests. Then live: `deluq` from that build with `DELUQ_LANES=2` and
   `DELUQ_LANES_CPUS=2,3`; each status line is followed by the lanes' own, with the longest wait for a helper and how long
   helpers waited awake.
2. Peak voices by lanes (DX7 Modern, MkI, filtered, wavetable), on the board: `VoiceBench` obeys `DELUQ_LANES` too. On the PC
   the figures were too noisy to use.
3. How much CPU waiting awake costs live. On the PC at the sound card's pace, dense song, one helper: 2.4 s in 20 (12 % of a
   core), next to about 2 s of voices rendered by it. That is a lot; a shorter spin than 50 us is the first thing to try.
4. The list and the overlap check as CI jobs, and the patch as a numbered one, if Eric wants to go on.
5. The replay with builds. The full map with file and line. The five hot functions on one core, with what each could give:
   they come first in any comparison, since they free CPU for everything.
