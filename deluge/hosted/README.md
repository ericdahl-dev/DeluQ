# Hosted engines

A hosted engine is a whole synth that is not the Deluge's own: it takes notes, bends and params, picks its own voices
and renders a block. A Sound in a hosted synth mode plays through one, then through the Deluge's effects.

- `fm1-8p/`: Eric's fm1-8p, vendored unchanged at the commit in `fm1-8p/PIN.md` (GPL-3.0-or-later). In menus: FM1-8P.
- `gate/`: the no-sound gate. Each of the 32 factory tones plays one script at 4 voices; the bytes must hash to what
  fm1-8p's own tree gives, built its own way (`gate-reference.sh`). Run by ParameterTests (`Fm18pGate`), on x86 and
  as armhf.

Nothing here is upstream Deluge code, so none of it is part of the engine patch series (docs/adr/0006).

## The 303 voice

`bass303/` holds a TB-303-style bass voice behind the same seam, standalone for now: it is not in the firmware
build, the slot or any menu. `bass303/run.sh` builds and runs its tests with plain g++; `bass303/PIN.md` says where
the voice comes from and what stands between it and a synth mode.
