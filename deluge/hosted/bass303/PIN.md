# The 303 voice: where it comes from

`bass303_hosted.*`, `bass303_tests.cpp` and `bass303_render.cpp` are DeluQ's own, GPL-3.0-or-later. **No code was
copied or ported.** The voice was written on 2026-12-24 from what is published about the TB-303's circuit: a saw or
square oscillator, a resonant lowpass with one decay envelope, an accent that makes a note louder and brighter with
a short decay, and a slide that glides the pitch of an overlapping note without a new envelope.

It is therefore not Open303 and will not sound like it note for note. Open303 itself is beside it now (`open303/`, below), and
`bass303_tests.cpp` runs the same tests over both. The differences that matter to the ear:

- The filter is four one-pole lowpasses with bounded feedback (24 dB an octave, no oversampling). Open303's
  TeeBeeFilter models the 303's own ladder (nearer 18 dB) with a highpass in the feedback path, at 4 times the rate.
- The accent is a fixed boost of level and cutoff. The 303's accent circuit also couples with the resonance knob and
  builds up over repeated accents.
- The square is a plain 50 % pulse; the 303's is a shaped saw.
- No drive and no Devilfish controls.

## What was looked at, and its licenses

Read on 2026-12-24, for the license check only:

| Source | Commit | License | Fits DeluQ (GPL-3.0)? |
|---|---|---|---|
| charlesvestal/fm1-x0x `firmware/src/dsp/bass303.c`, `bass303.h` | ce13c53c5c6d0effcdc4b87c4f4c41eed73d713b | `SPDX-License-Identifier: GPL-3.0-only` in both files; "Portions Copyright (C) 2026 Kerem Kilic (Ellic Studio)"; speed-ups after Optimist (w0ts/optimist, GPL-3.0-only) | Yes, as GPL-3.0-only: the files would keep that notice, and a DeluQ build with them is GPL-3.0-only as a whole, not "or later" |
| Open303 (Robin Schmidt), which those files port | as named in fm1-x0x's `LICENSING.md` | MIT, by `LICENSING.md`; not read at its source here | Yes, with its notice kept |
| schwung-303's Devilfish ranges (after jc303) and RAT drive (after dm-Rat) | as named in `LICENSING.md` | GPL-3.0, by `LICENSING.md`; not read at their sources here | Yes |

## open303/: fm1-x0x's port of Open303, vendored

`open303/` holds four files of charlesvestal/fm1-x0x at commit `ce13c53c5c6d0effcdc4b87c4f4c41eed73d713b`, byte
for byte as they are there, with its `LICENSE` (the GPL, version 3):

| File here | File there | Notice in the file |
|---|---|---|
| `open303/bass303.c` | `firmware/src/dsp/bass303.c` | GPL-3.0-only; portions (C) 2026 Kerem Kilic (Ellic Studio); after Optimist (GPL-3.0-only); a port of Open303 (Robin Schmidt, MIT) by way of schwung-303 |
| `open303/bass303.h` | `firmware/src/dsp/bass303.h` | GPL-3.0-only; the same sources, with the Devilfish ranges (after jc303) and the RAT drive (after dm-Rat, GPL-3.0) |
| `open303/fastmath.h` | `firmware/src/dsp/fastmath.h` | GPL-3.0-only |
| `open303/x0x_param.h` | `firmware/src/dsp/x0x_param.h` | GPL-3.0-only |

Nothing in them is changed; to update, copy the four files again from a newer commit and write it here. They build
as C (`gcc -std=gnu99 -ffp-contract=off`) with the port's defaults: 2 times oversampling (Open303 itself uses 4),
control rate 4.

`open303_hosted.*` is DeluQ's, and GPL-3.0-only because it is made for those files. **A DeluQ build that includes
`open303/` is GPL-3.0-only as a whole**, not "or later" (the PM's call, 2026-12-24: upstream's firmware is GPL-3.0).
`bass303_hosted.*` and the tests stay GPL-3.0-or-later.

What the wrapper adds, without a change to the port's files (`open303_hosted.h`):

- The port renders by the block, so the wrapper always asks it for 16 frames: the samples do not depend on the
  caller's blocks, and a note or a param is up to 15 frames late.
- Pitch bend, which the port lacks: the wrapper multiplies the two pitch fields of the port's struct (`osc_freq`,
  the target, and `slew_y`, the slide's state) by the bend's ratio. It relies on those two fields meaning what they
  mean at this commit; a newer copy of the port has to be checked for that.
- A stop that must not ring re-initializes the voice and sets its pots again.
- The Push's eight controls (`kLiveControls`): cutoff, resonance, envelope amount, decay, accent, drive, slide time,
  waveform. The pots keep the port's ranges: slide time 2 to 360 ms (21 is the stock 60), accent decay 30 ms to 3 s
  (7 is the stock 200), drive 0 a bypass.

## Floating point

Both voices compute in single-precision float. `hosted_engine.h` says no call uses floating point; that line has to
change, or this voice has to be rewritten in fixed point, before it joins the firmware.
The samples are the same for any block size (tested), and the build uses `-ffp-contract=off` so a compiler does not
fuse multiplies and adds differently from one build to the next.

Compared on 2026-12-24: the 8-bar acid line through both voices gives the same samples, bit for bit, on x86-64
(g++ -O2) and on armhf with the board's flags (arm-linux-gnueabihf-g++ 14.2, `-O3 -mtune=cortex-a53`, run under
qemu-user in the deluge-cross image): `bass303_render --hash` prints `dbdcf9c494260d27` for DeluQ's own and
`91231c711728b687` for Open303 on both (at commit 872ab30; the number
for Open303 changed when its first sound did). All the tests pass there too. `armhf.sh` does it again. Not run on the
board itself; qemu's timing says nothing about the A53's.
