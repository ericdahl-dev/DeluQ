# The DRUM voice: where it comes from

Everything in this folder is DeluQ's own, GPL-3.0-or-later. **No code was copied or ported, and nothing is vendored
here.** The voice was written on 2026-12-25: a tone and a filtered noise, each with its own decay, mixed and driven,
which is how drum synths have been laid out for a long time. One open project was read to see that layout before
writing, and none of its code is used:

| Source | License | What was taken |
|---|---|---|
| dfilaretti/WeirdDrums | MIT | The layout only (a pitched oscillator with a pitch envelope, noise through a filter, a mix and a distortion). No code, no parameter ranges, no presets. |

The names are plain on purpose: the engine is DRUM in files, menus and presets, the presets are named for what they
are, and no maker, product or recording is named or imitated.

## The files

- `drum_hosted.h`, `drum_hosted.cpp`: the engine behind `hosted::Engine`.
- `drum_reference.h`, `drum_beat.cpp`: the plain program that made the listening clip Eric approved on 2026-12-25
  ("Sounds great"). It is the reference for the first eight presets and is not built into the engine.
- `drum_tests.cpp`, `run.sh`: the voice's tests with plain g++, a few seconds. `armhf.sh`: the same for the board's
  CPU, and `drum_count.cpp`, the cost counter.

## The clip's sounds are the reference

The first eight presets (KICK, SNARE, CLOSED HAT, OPEN HAT, CLAP, TOM, ZAP, METAL) are the clip's eight drums, set
by pots of 128 steps. `drum_tests.cpp` plays each beside the clip's program, at the clip's loud and medium hit, and
holds it to this tolerance: **peak within 0.5 dB, the level of the first 100 ms within 0.5 dB, the length (to 1 % of
the peak) within 6 %, and every band of eight (20, 60, 120, 400, 1000, 2500, 6000, 12000 Hz and up) that holds more
than -25 dB of the sound within 1 dB.** Measured: peak within 0.11 dB, level within 0.17 dB, length within 2.2 %,
bands within 0.57 dB. The difference is the pots' steps (a decay step is 5.9 %) and the engine's own sine, power of
two and tangent in place of the C library's, which is what lets every build give the same samples.

Do not retune those eight. A change to the voice that moves the pinned hash (`drum_tests.cpp`, and
`deluge/tests/unit/parameters/drum_hosted_tests.cpp`, which x86 and armhf CI both run) is a change of the sound:
say so in the pull request and raise `kSoundRevision`.

## CLICK

Asked for by Eric after the clip, for kicks: a burst of its own at the hit (`kClick`), beside the tone and the noise and
after the drive, whose limit a driven kick fills. A sine that falls from 2.5 kHz (6 kHz with the pot all the way up) to
1.2 kHz while it dies away, over in 4.9 ms, nine tenths of it in the first 1.9 ms and at least 93 % of it between 1 and 6 kHz
(`drum_tests.cpp`, `clickTests()`). At 0 none of it runs: the first sixteen presets have none and their pinned hash did not
move. A sound without it is saved as version 1 of the record, the same bytes as before; one with it as version 2, a byte
longer, which a build from before it doesn't read: it plays its first preset for that sound and keeps the record it was
given.

## SLOPE, the EQ peak and WIDTH

Three more, asked for while SNAP SNARE was made and added on 2026-12-31; DeluQ's own code, from the usual textbook forms.
A sound that uses none of them runs the same loops as before, gives the same samples (the pinned hashes did not move) and
is saved as the same bytes. One that uses any is saved as version 3 of the record, which has every param; a build from
before it plays its first preset for that sound and keeps the record it was given.

- **N SLOPE** (`kNoiseSlope`) bends the noise's decay towards a straight line. The line ends at nothing after twice
  N DECAY's time, which gives it the area under the exponential's curve, and so nearly its loudness (`setSlope()`).
- **EQ FREQ and EQ GAIN** (`kEqFreq`, `kEqGain`): a bell with a Q of 1, 15 dB up or down, over the whole sound, after the
  drive and the click. A low peak rings on for some hundredths of a second; the voice waits for it.
- **N WIDTH** (`kNoiseWidth`): a second noise through a second filter is added on the left and taken off on the right.
  The two parts have a power of 1 together, so each side is as loud as the mono noise. The drive works on each side.

None is tuned by ear yet: the ranges, the Q and what the middle of SLOPE sounds like are by arithmetic.

## The presets after the kit's sixteen

CLICK KICK and SNAP SNARE are presets alone, not rows of the card's kit, and both have some CLICK. Eric picked SNAP SNARE
by ear on 2026-12-25, as the snare of a song in A minor bounced on a PC; it is tuned as it was there, onto A3. Its LEVEL is
the one thing changed since: set by arithmetic so that it is as loud as SNARE. They are pinned by a hash of their own, in both
tests.

## What it costs

Instructions for a second of one sounding voice, armhf (`-O3 -mtune=cortex-a53`), counted under qemu-user with a
block-counting plugin, `drum_count <preset> 10` less `drum_count <preset> 0`, on 2026-12-25:

| Sound | Million instructions a voice-second |
|---|---|
| CLOSED HAT, OPEN HAT, CLAP, SHAKER (noise alone) | 3.6 |
| BLIP (tone alone) | 4.5 |
| ZAP, RIM | 6.3 to 6.4 |
| KICK, DEEP KICK, HARD KICK, SNARE, TIGHT SNARE, TOM, LOW TOM | 6.6 to 6.9 |
| METAL, COWBELL (vibrato: the pitch is worked out every frame) | 10.3 to 10.4 |

MINI is 11.5 million. A drum that has rung out costs nothing.

What the settings of 2026-12-31 add, counted that day the same way but with qemu's log of single instructions, over a
second of a sound played again and again (`drum_count 2 1 100` and so on; the plain sounds gave the numbers above):

| Setting | CLOSED HAT, 3.7 plain | SNARE, 6.7 plain | Instructions a frame more |
|---|---|---|---|
| N SLOPE | 4.0 | 7.7 | 7 to 22 |
| EQ GAIN | 4.9 | 8.2 | 29 to 33 |
| N WIDTH | 6.3 | 9.8 | 61 to 71 |
| All of them | 7.8 | 11.5 | 94 to 109 |

A sound with none of them costs what it did.

## What folds back

The saw and the square have two-point polyBLEP edges and the triangle polyBLAMP corners. A drum's tone is rarely
high, so that is where the work stopped. Measured by `drum_tests.cpp`, the strongest partial that is no harmonic,
under the fundamental: triangle 63 dB at C6 and 50 dB at C7; saw 35 and 30 dB; square 36 and 30 dB. Of that, what
lies under 12 kHz: triangle 75 and 76 dB, saw 49 and 46 dB, square 49 and 51 dB. At the hit the soft limit adds its
own (saw 44 and 40 dB under 12 kHz). MINI's oscillators are cleaner up there (four-point edges); a drum tone held at
C7 with a saw would show the difference.

## In a song the top is lower, as for every sound

The card's DRUMBEAT song, bounced (deluq-bounce, a PC build, 2026-12-25), against the listening clip: a 16th step's
level differs by 0.0 dB at the median and 90 % of steps are within 1.3 dB; the bands up to 6 kHz are within 0.5 dB,
6 to 12 kHz is 2.0 dB down and above 12 kHz 8.0 dB down. That is not the voice. The song's compressor always runs,
and its output saturation works on the mean of each sample and the one before
(`deluge/src/deluge/dsp/compressor/rms_feedback.cpp`, `getTanHAntialiased()` from `util/functions.h`): a lowpass of
cos(pi f / 44100), 3 dB down at 11 kHz. With the clip put through that same two-sample mean the two agree: every band
within 0.3 dB, 90 % of steps within 0.4 dB. Every sound in a song has it, the Deluge's own included. The engine's
presets were not pushed up to make up for it.
