# The RXL voice: where it comes from

RXL's voices come from the LXR-02 firmware published by Erica Synths, **modified**: rewritten in C++ for DeluQ on
2026-12-25. RXL is not Erica Synths' firmware, and it is not made, approved or supported by Erica Synths.

| Source | Commit | License |
|---|---|---|
| github.com/erica-synths/lxr-desktop-app, `Core/Src` and `Core/Inc`, `Soundengine/DSPAudio` | a6350a25436d5a443e2f059d0c6a81e6fd77fdce (2026-12-14) | GPL-3.0-only, Copyright (C) 2012-2026 Erica Synths, with the additional terms in `NOTICE.md` |

`LICENSE` and `NOTICE.md` in this folder are theirs, unchanged. **Every file of RXL's is GPL-3.0-only**, so a DeluQ
build with it is GPL-3.0-only as a whole, as it already is with the 303 (`../bass303/PIN.md`).

What NOTICE.md asks of a modified version, and how it is met:

- *The names "Erica Synths", "LXR" and "LXR-02" are trademarks.* They are in this file, `NOTICE.md`, the notices at the
  top of the code, `../CMakeLists.txt` and the manual's word on where RXL comes from, to say truthfully what it was
  made from. No screen, menu, preset, kit or song has them. The engine's own name is RXL.
- *Modified versions must be marked as different from the original.* By the name, this file, the notices at the top of
  the code, and the manual.
- *"At a minimum, the start-up screen of the device must show that the firmware is modified (for example a different
  name or version text), and a modified version must not be presented as official Erica Synths firmware."* The start
  screen (`deluge/tests/unit/surface/start_screen.h`), on the Push 2's display and the HDMI screen from the engine's
  start until its song is up, at least 3 seconds, or until a press: DELUQ, the build, THE DELUGE FIRMWARE, MODIFIED, and
  RXL: MODIFIED DRUM VOICES, SEE THE MANUAL. It names nobody else, and `start_screen_tests.cpp` checks that. A
  monitor of another size than 1920 x 1080 shows the Push's picture, which at power-up may be past it by then.

## What was taken, and what was changed

The voices of `DrumVoice.c`, `Snare.c`, `CymbalVoice.c` and `HiHat.c`, with `Oscillator.c`, `ResonantFilter.c`,
`SlopeEg2.c`, `Decay.c`, `snapEg.c`, `transientGenerator.c`, `distortion.c` and the ranges in `MidiParser.c` were read
and rewritten. Changed:

- One class behind `hosted::Engine`, with all its state inside; the firmware has a global for each voice. Any row can be
  any of the four types.
- Floats, where the firmware has 16-bit samples between its stages. 44100 Hz, where it assumes 44140. Times and pitches
  are pots with ranges of RXL's own, and the key moves all the oscillators together (not the snare's noise).
- The level is ramped over each block of 64 frames in every type; the firmware steps it in all but its drum voice. A hit
  starts its own block.
- **FM pushes the phase by the modulator's positive half only, on purpose.** The firmware gets that from the ARM's
  conversion of a negative float to an unsigned number, which gives 0; another processor gives something else. (That is
  read from the code and the ARM's rules. It was not compared with the hardware.)
- **The filter cannot run away.** At a high cutoff with much resonance the firmware's goes to a value that is no number,
  and is reset. Here the limited integrator is used throughout, which holds with any setting (`rxl_tests.cpp` plays
  4000 random sounds). The ten sounds of the clip stay within the tolerance below.
- The filter starts empty at every hit in every type.
- The open and the closed hat are two sounds, joined by the kit's choke, not one voice with two decays.
- No LFO, no velocity or other modulation but the level, no sample rate reduction, no effects bus, no dither, no pan.

**None of its samples are used.** `transientTables.c` has twelve short samples whose comments name outside sources that
NOTICE.md does not list, and `Samples.c` a crash; neither is here. The three click sounds (TICK, KNOCK, STICK) and the
triangle, saw and square tables are computed in `rxl_hosted.cpp`. The wave tables follow the firmware's in their
harmonics (its taper was measured) but not to the sample. No kit, sound pack or manual of Erica Synths' was used or
downloaded: all presets are DeluQ's. No code of ST's or ARM's libraries is here.

## The files

- `rxl_hosted.h`, `rxl_hosted.cpp`: the engine behind `hosted::Engine`.
- `rxl_tests.cpp`, `run.sh`: the voice's tests with plain g++, under half a minute. `armhf.sh`: the same for the board's
  CPU, and `rxl_count.cpp`, the cost counter.
- `scripts/rxl-presets.py` writes the card's files from the preset table.

## The clip's sounds are the reference

Eric heard the listening clip on 2026-12-25 ("Drums sound good"). The first ten presets (KICK to ZAP) are its ten
sounds, set by pots. The clip was made by a plain program before the engine was written, with the firmware's own wave
tables; `rxl_tests.cpp` holds what each of its sounds measured, at a loud and a medium hit, and holds the presets to it:
**peak within 0.5 dB (the snare's within 1.5, since it is one sample of noise), the first 100 ms within 0.5 dB, the
length (to 1 % of the peak) within 6 %, and every band of eight (20, 60, 120, 400, 1000, 2500, 6000, 12000 Hz and up)
that holds more than -25 dB of the strongest within 1 dB.** Measured: peak within 0.22 dB (snare 1.15), the first 100 ms
within 0.32 dB, length within 2.7 %, bands within 0.58 dB.

The other five (SUB KICK, HARD SNARE, BELL, ROLL, GROWL) were made by their figures; Eric heard them the same day ("They
are fine for now"), so they may still change. There is no crash: Eric heard one made with this voice in a song on 2026-12-25 and turned it down.

Do not retune the ten. A change that moves the pinned hash (`rxl_tests.cpp`, and
`deluge/tests/unit/parameters/rxl_hosted_tests.cpp`, which x86 and armhf CI both run) is a change of the sound: say so
in the pull request and raise `kSoundRevision`.

## What it costs

Instructions for a second of one sounding voice, armhf (`-O3 -mtune=cortex-a53`), counted under qemu-user one
instruction at a time (`-one-insn-per-tb -d exec,nochain`), `rxl_count <preset> 1` less `rxl_count 0 0`, on 2026-12-25:

| Sound | Million instructions a voice-second |
|---|---|
| WOOD | 4.6 |
| SUB KICK, BELL, KICK | 5.5 to 5.7 |
| COWBELL, HARD SNARE, SNARE, ZAP, GROWL | 6.3 to 6.9 |
| RIM, FM TOM | 7.2 |
| ROLL, OPEN HAT, CLOSED HAT, RIDE | 8.1 to 8.4 |

DRUM is 3.6 to 10.4 million and MINI 11.5. The voice has two to four divisions a sample, which take a Cortex-A53 longer
than other instructions, so its time is not measured by this; nothing was timed on the board. A drum that has rung out
costs nothing. The first RXL made computes the wave tables, 4.6 million instructions once, outside the audio routine.

## What folds back

FM on a square makes partials far past 22 kHz, and they fold back down. In the metal sounds that is part of the sound,
as it is in the firmware's. Each preset, without its filter, click and drive, against the same voice at four times the
rate (2026-12-25): how much of the whole differs, and what it does to the level above 12 kHz.

| Sound | Differs by | Level above 12 kHz |
|---|---|---|
| CLOSED HAT, OPEN HAT | -7 and -6 dB | +2.9 dB |
| RIDE | -15 dB | +1.3 dB |
| GROWL | -33 dB | +1.5 dB |
| COWBELL (two squares, no FM) | -38 dB | +0.2 dB |
| ZAP | -42 dB | 0.0 dB |
| FM TOM | -63 dB | +2.2 dB |

A song's compressor takes the top down by about 2 dB from 6 to 12 kHz and 8 dB above that, as for every sound
(`../drum/PIN.md`).
