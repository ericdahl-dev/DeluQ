# The 303 voice: where it comes from

`bass303_hosted.*`, `bass303_tests.cpp` and `bass303_render.cpp` are DeluQ's own, GPL-3.0-or-later. **No code was
copied or ported.** The voice was written on 2026-12-24 from what is published about the TB-303's circuit: a saw or
square oscillator, a resonant lowpass with one decay envelope, an accent that makes a note louder and brighter with
a short decay, and a slide that glides the pitch of an overlapping note without a new envelope.

It is therefore not Open303 and will not sound like it note for note. The differences that matter to the ear:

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

So the licenses do fit. The port was not done because `bass303.c` is 1400 lines with two headers of its own
(`fastmath.h`, `x0x_param.h`) and the time for this work was 20 minutes. Porting it is the next step for a voice
that sounds like the real thing: vendor the files unchanged in a folder of their own with their notices, pin the
commit here, and put a `hosted::Engine` around them as `fm18p_hosted.*` does for fm1-8p. The tests in this folder
go through `hosted::Engine` only, so they can judge that port too.

## Floating point

The voice computes in single-precision float. `hosted_engine.h` says no call uses floating point; that line has to
change, or this voice has to be rewritten in fixed point, before it joins the firmware. fm1-x0x's port is float too.
The samples are the same for any block size (tested), and the build uses `-ffp-contract=off` so a compiler does not
fuse multiplies and adds differently from one build to the next. Samples on armhf have not been compared with x86.
