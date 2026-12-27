# HAZE: where it comes from, and how it is built

HAZE's grains, its delay, its diffuser, pitch shifter and reverb are Emilie Gillet's open source for a Eurorack module, Mutable
Instruments Clouds, under the MIT license. They are **changed** for DeluQ, and everything around them (the sends, the return,
the freeze's loop, the settings, the song's file, the commands) is DeluQ's own. HAZE is not made, approved or supported by
Mutable Instruments or by Emilie Gillet, whose names, and the module's, are used only to say truthfully where the code is
from: here, in the notices at the top of the files, in comments that say what follows what, and in the manual's line of
credit. No screen, menu, preset or file name has them.

| Source | Commit | License |
|---|---|---|
| github.com/pichenettes/eurorack, folder `clouds` | f4cfa7697095a28d292bff758beb51deb49b5a86 | MIT, Copyright 2014 Emilie Gillet, in each file's header |
| its submodule github.com/pichenettes/stmlib | e3bd7c9cc00e4364166f9905c0509b6ffd0535ec | MIT; M24's copy is used (`../m24/models/stmlib`: `dsp.h`, `units.*`, `cosine_oscillator.h`) |

Fetched and studied on 2026-12-26, changed on 2026-12-26. Each file in `grains/` keeps its header with the copyright and the
license, and says under it what is changed. DeluQ's own files here, `grains/tables.h` among them, are GPL-3.0-or-later; the
MIT license allows both together.

## What was changed

| File in `grains/` | From `clouds/dsp/` | Changed |
|---|---|---|
| `audio_buffer.h` | the same | 16 bits only, left and right side by side, one length. The crossfade as recording goes on again read one sample past its memory, and what was never kept if a freeze was short |
| `grain.h` | the same | Stereo only. A grain can be let go of in 5 ms. The window's table is read between two values at its end, where the source's read one past it |
| `granular_sample_player.h` | the same | Its once-a-block work is `Prepare()`, each millisecond, and `Play()` takes any number of samples. The steady seeding is left out. Fewer grains when told to. Random numbers of its own. A plain square root for the source's trick |
| `looping_sample_player.h` | the same | The echo's time in samples, reached exactly. A loop as long as it is asked to be over any number of rounds, read without interpolation. Crossfades at a freeze's start and end. The tap tempo is left out |
| `diffuser.h`, `reverb.h` | `fx/` | The delays' lengths times 44.1 / 32; a new amount is reached without a step |
| `pitch_shifter.h` | `fx/` | One window's length, the listening clip's. With no shift only one tap is heard, where the source stops wherever it is and combs |
| `fx_engine.h` | `fx/` | Its memory is its own; what is far below hearing is written as nothing |

`haze_texture.cpp` follows the order and the numbers of the source's `granular_processor.cc`, and its filter the `Svf` of stmlib's
`filter.h`. Both say so.

**Not used:** the stretch and spectral modes, 8-bit memory and its mu-law table, the correlator, the source's sample rate converter,
its lookup tables. So neither `shy_fft.h` (its license doesn't cover all it comes from) nor `fast_rsqrt_carmack` (no source given) is
here, and the two faults found in the study (`window.h`, `correlator.cc`) are in files that aren't. The mode list
(`haze_values.h`) has room for STRETCH as number 2.

"Laurent de Soras's Hermite interpolator" in `audio_buffer.h` is a published formula, credited as the source credits it.

## The rate: 44.1 kHz, without conversion

The source runs at 32 kHz. HAZE runs at the engine's 44.1, with every number that counts in samples or fractions of the rate
changed, rather than converting there and back. Measured on 2026-12-26:

| | The source at 32 kHz, converted | HAZE at 44.1 kHz |
|---|---|---|
| GRANULAR at its defaults, million instructions a second | 42.6, and 5.9 (32 taps, NEON) to 21 (plain) for the conversion | 42.2 |
| GRANULAR, DENSITY 100 % | 74.0, and the conversion | 103.5 |
| DELAY | 29.4, and the conversion | 44.2 |
| Late by itself | the filters, about 1 ms, and up to a block | 0 |
| A block's work | a block of 32 at 32 kHz is there or isn't in 32 at 44.1: twice the work in one than in another | the same for each sample |

**How near it is**, the same song through both at the settings of three listening clips, the source between two near perfect converters,
in third octaves from 50 Hz to 12.5 kHz, apart from the level, which is the same (the source gives half of what
goes in, on both its dry and its wet side, and HAZE doesn't): the granular clips within 0.25 and 0.6 dB on average (at worst 0.5 and
2.2); the delay within 0.8 dB up to 6 kHz, and brighter above, 1.8 dB at 8 kHz, 2.7 at 10 and 4 at 12.5, since its echo falls on
whole samples where the source interpolates. Above 15 kHz the source has nothing and HAZE has what was sent.

## What is DeluQ's

- **The sends and the return** (`haze.h`, engine patch 0082). A track sends what it adds to the mix, so after its volume, pan and
  sidechain. The return joins the tracks' mix, ahead of the song's volume, effects and compressor. The reverb's joins after
  the song's volume, which is on its sends; HAZE's has to have it on the return, or a frozen second wouldn't follow the Master knob.
- **A kit** whose drums all send the whole sends what it sounds like, with its effects. Once a drum's share isn't 100 % the kit's send is the sum
  of its drums' parts at the kit's volume and pan, without the kit's own effects, which can't be taken apart by drum.
- **In time:** the echo is its note value behind to the sample, and each repeat as far behind the last. The shifter's 15.9 ms, the
  interpolation's 2 samples and the feedback's step of 44 are taken off TIME. A turn of TIME, or of the tempo, glides as the
  source's does, in about a second.
- **Freeze** holds the memory from the next sample on. DELAY's loop starts then. The source gives a frozen sound more reverb by
  FEEDBACK; HAZE doesn't (`Sound::frozenFeedbackIsReverb` is there for a clip to compare).
- **Any cut:** what is rendered doesn't depend on how long the engine's renders are, to the bit.
- **Fewer grains** when the engine's direness rises, which it does 30 samples of time before it drops a voice: 20 of 32 at 1, 4 from 5 on.
- **A change of mode** goes through silence: 5 ms each way, and 32 between into DELAY. Another song's HAZE fades in 40 ms.

A change that moves the pinned hash (`haze_tests.cpp`, the same on x86 and armhf) changes songs that are saved: say so in the
pull request.

## What it costs

Instructions for each block of 32 frames, armhf (`-O3 -mtune=cortex-a53`), counted under qemu-user one at a time by `armhf.sh count`,
60 blocks after a second of noise, 2026-12-26:

| | Mean | Most | Most over mean | Million a second |
|---|---|---|---|---|
| GRANULAR, DENSITY 50 % (a new song) | 30,645 | 32,318 | 1.05 | 42.2 |
| GRANULAR, 100 % | 75,071 | 83,501 | 1.11 | 103.5 |
| GRANULAR, 100 %, frozen | 74,032 | 82,286 | 1.11 | 102.0 |
| DELAY | 32,100 | 32,350 | 1.01 | 44.2 |
| DELAY, frozen | 27,835 | 29,608 | 1.06 | 38.4 |

An eight-voice chord of M24's dearest model is 256 million a second and took about 22 % of one core on the board, so the
most HAZE takes, all its grains, should be near 9 % of a core, and at its defaults 4 %. **That is an estimate: HAZE hasn't been timed on the board.**

On a PC, blocks of 32, the best of seven passes for each: GRANULAR at 50 % takes 5.0 µs (longest
6.5), at 100 % 8.3 (9.5), DELAY 3.5 (3.6) and frozen 3.1 (3.3), of a period's 726; half a minute after the last sound it is the same.

**Memory:** 0.28 MB, 180 KB of it the second. It is made when the first track sends with the return up, on the firmware's thread, and
freed when nothing is heard any more. A song that sends nothing has none, and its cost is a function call a render and a
test for each track.

## The files

- `haze_values.*`: the settings, their ranges, what they sound as. `haze_texture.*`: the sound. `haze.*`: what the song and
  the audio routine see. `haze_song.h`: the song's file. `grains/`: above.
- `haze_tests.cpp`, `run.sh`: the tests with plain g++, some seconds; `FLAGS="-fsanitize=address,undefined"` for the sanitizers. ParameterTests runs
  them in CI. `armhf.sh`, `haze_count.cpp`: the same for the board's CPU, and the counts.
- The commands are in `deluge/tests/unit/firmware/haze_command_engine.*`.
