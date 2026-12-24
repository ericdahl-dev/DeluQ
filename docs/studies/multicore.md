# Rendering on several cores: a study

**Where this is (2026-12-24): in progress, never to be merged from here.** The prototype renders DEMO and a dense song on
2 and 3 threads (DEMO on 4 too), the same to the bit as one thread doing the lanes' work. With the lanes off, the same
binary gives master's golden render of DEMO. All on a PC (omarchy-black2, x86, a busy machine); nothing has run on ARM or
on the board yet. The list under "Left to do" is what comes next.

Marks: *measured*, *read* (from the source), *modeled*, *guessed*.

## The split

A sound's voices are rendered at the same time; everything else stays on the firmware's thread, in upstream's order.

- The seam is the linker's (`--wrap`) on `Voice::render()`: no engine source changes for it. On the call for a sound's
  first voice, `voice_lanes.cpp` renders all of its voices with `lane_crew.cpp`'s threads; the loop's later calls are
  answered with those results. A changed signature stops the build (a `static_assert`); a call that isn't the one foreseen
  is counted and turns the lanes off.
- The engine patch only makes what voices use as working memory one per thread (`DELUQ_LANE_LOCAL`): 7 files, about 30
  lines (waves.h/.cpp, voice.cpp, voice_virtual_analog.cpp, patcher.cpp, patch_cable_set.cpp, fm_core.h). Without the
  build flag `DELUQ_LANES` each of them is upstream's code. Written as plain edits here, not yet as a numbered patch.
- Random numbers: each shared-out voice gets a sequence of its own, from one draw per sound, so the number of lanes
  changes nothing.
- On the firmware's thread as before: sampled voices, live inputs, physical models, notes with locks, and any synth mode or
  oscillator that upstream adds, until somebody has looked at it.
- A voice that ends during its render is freed at its own call, as upstream does. A DX7 voice's memory goes back to its
  pool there too, not on the helper.
- `DELUQ_LANES` in the environment: 1 (off, the default), 2 to 4, or `solo` (the lanes' way on one thread).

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

The worst windows barely improve, and they are what matters most. They hold a song tick (*guessed*: note starts, which stay
on one thread, and new voices); one run on a busy PC says little either way. A window is its render over its own length.

- Off is upstream: 40 s of DEMO in 128-frame windows has the golden hash (`scripts/song-render.sha256`, demo-40s-x86).
- Lanes against off, DEMO: signal -16.4 dBFS, difference -63.2 dBFS, largest 279 of 32768. Expected from the random
  numbers' new order (the ladder filter's noise, random phases); not yet shown to be only that.
- "dense" is DEMO with its four synths three times over and reverb and delay up (`tools/dense.py`; factory content, so the
  song isn't in the repo).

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
- An earlier form of the patch (5 files; the virtual analog file didn't exist, and patch_cable_set.cpp wasn't in it yet)
  put on upstream of 2025-12-17, then upstream's 704 later commits merged one by one: 0 conflicts. That tests the text
  only, not a build.
- The silent danger is real: upstream gave the voices' path new shared working memory twice, on 2026-12-05 (virtual analog)
  and 2026-12-21 (physical models). Neither would have conflicted.
- Splitting whole outputs instead would mean making the allocator, the voice pools, sample reasons and arpeggiator
  note-ons safe, in files upstream changes often (sound.cpp 45 commits, song.cpp 57, kit.cpp 24).

## Written, not yet run

- The overlap check (`voice_lanes_check.cpp`, `DELUQ_LANES_CHECK`): every load and store of a serial render, failing if two
  voices touch the same byte, or if what the sound does between two calls touches what a later voice uses. It is meant to
  answer whether computing ahead is safe.
- `voice_lanes_tests.cpp`: 19 kinds of voice (20 on ARM), 1 to 4 lanes, to the bit. `lane_crew_tests.cpp`, for the thread
  sanitizer. `scripts/lane-globals.py`: the list of writable globals a voice reaches; its list doesn't exist yet.

## Left to do

1. Run those four, fix what they find, and check that each fails when a `DELUQ_LANE_LOCAL` is taken away.
2. Worst calls and 99.9 % over several quiet runs, for off, 1, 2 and 3 lanes, and what is in the worst windows.
3. Peak voices (DX7 Modern, MkI, filtered, wavetable) with VoiceBench, by lanes.
4. A song that is mostly samples, where this gives little.
5. The armhf build: the bits, and the helpers' FPSCR (copied from the firmware's thread; untested).
6. The late helper: today the firmware's thread takes every voice not begun, but waits without a bound for one a helper has
   begun, and the lanes turn off after 20 waits over 300 us. Taking a begun voice back needs a copy of it, and a `Voice`
   holds references into itself. Decide, and state the bound.
7. Replay the present patch with builds, and the numbered patch.
8. On the board: `handoff.c` (built: omarchy-black2, `~/deluq-blitz/multicore-img/handoff-armhf`), then DEMO by lanes.
9. The full map with file and line, the other threads on the board, and the five hot functions on one core.
