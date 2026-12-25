# The MINI voice: where it comes from

`mini_hosted.*`, `mini_tests.cpp` and `mini_render.cpp` are DeluQ's own, GPL-3.0-or-later. **No code was copied or
ported, and nothing is vendored here.** The voice was written on 2026-12-25 from what is published about the classic
three-oscillator monosynth's circuit: three oscillators with six waves and six ranges, a noise source, a mixer that
overloads, a 24 dB an octave transistor-ladder lowpass that oscillates at full emphasis, two contours without a
release knob (the decay time is the release, by a switch), glide, and keyboard tracking of the filter.

It is a small model, not a calibrated one. What differs from the instrument, as far as is known without one to
measure:

- The ladder is four one-pole stages at twice the sample rate with one soft limit where the input and the feedback
  meet. The instrument's has a limit at every stage, which this leaves out for the cost. The singing pitch follows
  the cutoff (439 Hz and 892 Hz for two keys an octave apart, `mini_tests.cpp`), but the dial is not calibrated to
  the instrument's, and neither are the emphasis dial or the contour's range.
- The mixer's overload is a smooth limit with a DRIVE param in front; the instrument's comes from the levels alone.
- The waves are ideal shapes with polyBLEP edges (two points under 459 Hz, blending to four points from 919 Hz up,
  where the triangle's corners are rounded too; `mini_tests.cpp` holds the aliasing figures): triangle, shark
  (triangle and saw in equal parts), saw, square (50 %), wide pulse (25 %), narrow pulse (12.5 %). The third
  oscillator has the same waves as the others; the instrument's has a reversed saw in place of the shark.
- No oscillator drift, no modulation section (the third oscillator or noise to pitch and filter, the mod wheel), no
  external input, no A-440, and the third oscillator always follows the keys.
- The last note has priority, not the lowest (`mini_hosted.h` says why). Velocity does nothing, as on the
  instrument.

The names are plain on purpose: the engine is MINI in files, menus and presets, and names no maker or product.

## What was looked at, and its licenses

Read on 2026-12-25, for the license check and to see how the candidate is built:

| Source | Commit | License | Fits DeluQ (GPL-3.0)? |
|---|---|---|---|
| ruppert/fmini-1 `firmware/src/eng_fmini.c`, `eng_fmini_filter.h` (the candidate of Dex ukhr4z1i) | 193f47f39cccb9e6f3b45ba98399faa5031bc9a3 | `SPDX-License-Identifier: GPL-3.0-only` in both; the repo's `LICENSE` is the GPL, version 3; its `CREDITS.md` says the ladder's calibration was read from the circuit notes of idlefoundry/ca-72 (GPL-3.0-or-later) | Yes, as GPL-3.0-only, which a DeluQ build already is as a whole since `bass303/open303/` |
| hugelton/Felucca-Engines (the engine interface and shared DSP that firmware builds on, a git submodule there) | c46e0086f69bdc26df1cd144dca9e683cc4531dd | MIT, by fmini-1's `LICENSING.md`; not read at its source here | Yes, with its notice kept |

The license fits. The code does not fit as it is, which is why it is not vendored yet:

- `eng_fmini.c` is not an engine that stands alone. It is one part of that firmware's single translation unit:
  static functions over the firmware's own `track_t`, `voice_t`, `vmod_t`, `preset_t` and `engine_t`, its parameter
  table (`P_E0` to `P_E7`, `P_ATK`, `P_GLIDE`, ...), its block size and its patch bank (`fmini_bank.c`,
  `eng_fmini_presets.h`).
- Half of the voice is not in the file: the loudness contour, the glide, the LFO and the note handling are the host
  firmware's (`voice.c` and others there).
- So "vendored unchanged with a pin", as `bass303/open303/` and `fm1-8p/` are, would mean vendoring a large part of
  that firmware, or writing a stand-in for its host types and voice code and keeping that in step with it. Either is
  more than an hour's work, and the stand-in would decide much of the sound.

What was read of it: the header comment of `eng_fmini.c` (its signal path and patch layout), its list of functions
and of the host fields it uses, and the first tables of `eng_fmini_filter.h`. Its render code was not read, and none
of its tables, constants or presets are used here. If its ladder (integer, calibrated from circuit notes) is wanted
later, it can go behind the same seam as a second voice, as Open303 went in beside DeluQ's own first 303 voice.

## Floating point

Single-precision float, no double, and no libm call in the render: powers of two, the soft limit and the one-pole
coefficients are `mini_hosted.cpp`'s own, from multiplies, adds and one divide, so a C library cannot make two
builds differ. Built with `-ffp-contract=off` so a compiler does not fuse multiplies and adds. The samples are the
same for any block size (tested), and no call the audio routine makes allocates (tested, by counting `operator new`).

`armhf.sh` builds the tests and the renderer for armhf with the board's flags and runs them under qemu-user;
`mini_render --hash` prints a hash of the 16-bar phrase to compare with a PC's. The result of that comparison is in
the pull request that added this file. Not run on the board itself.
