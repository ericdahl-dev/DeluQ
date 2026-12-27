# Hosted engines

A hosted engine is a whole synth that is not the Deluge's own: it takes notes, bends and params, picks its own voices
and renders a block. A Sound with one plays through it, then through the Deluge's effects.

- `fm1-8p/`: Eric's fm1-8p, vendored unchanged at the commit in `fm1-8p/PIN.md` (GPL-3.0-or-later). In menus: FM1-8P.
- Live controls: each engine has up to eight things a player turns and automates (`Engine::controlInfo` and on,
  `control_curves.h` for the curves, `control_text.h` for the texts). The Deluge keeps them as eight ordinary params; the names, ranges and texts are
  the engine's. A control nobody has set plays the record's own value (`Slot::kUnset`).
- `gate/`: the no-sound gate. Each of the 32 factory tones plays one script at 4 voices; the bytes must hash to what
  fm1-8p's own tree gives, built its own way (`gate-reference.sh`). Run by ParameterTests (`Fm18pGate`), on x86 and
  as armhf.

Nothing here is upstream Deluge code, so none of it is part of the engine patch series (docs/adr/0006).

## The 303

`bass303/open303_hosted.*` is Open303 as fm1-x0x ported it (`bass303/open303/`, vendored unchanged, GPL-3.0-only:
a build with it is GPL-3.0-only as a whole) behind the same seam: `Kind::BASS_303`, saved as `hostedEngine="303"`,
in menus 303. One voice; accent from velocity 100 up, slide from overlapping notes. `bass303/PIN.md` says where it
comes from. `bass303/run.sh` builds and runs the voice's own tests with plain g++, without the firmware;
`bass303_hosted.*`, DeluQ's own first voice, is only in those tests, as a second voice the same tests judge.

## RXL

`rxl/` is the second drum synth, beside DRUM, for metal, FM and click attacks: `Kind::RXL`, saved as
`hostedEngine="rxl"`, in menus RXL. Its voices come from the LXR-02 firmware published by Erica Synths, modified;
GPL-3.0-only, so a build with it is GPL-3.0-only as a whole. `rxl/PIN.md` says from what commit, what was changed and
what was left out, and `rxl/run.sh` builds and runs the voice's own tests with plain g++.

## M24

`m24/` is many sound models in one synth: `Kind::M24`, saved as `hostedEngine="m24"`, in menus M24. The models are open source
by Emilie Gillet (MIT), changed for our rate by `m24/make-models.py`; `m24/PIN.md` says from what commits, what was changed
and what was left out, and `m24/run.sh` builds and runs its tests with plain g++.

It is the first engine whose first control is a **map** (`Engine::places()` and on): a control that chooses one of many named
models in groups. A model comes with a home sound, so an unset control's position depends on the model chosen
(`releaseControl()`, `patchPosition()`, `settingHome()`), and a screen says which model it asks about (`look()`,
`Slot::Look`).

## HAZE

`haze/` is no engine but an effect: one texture effect for the song, which every track can send to (engine patches 0082 and 0083). Its
grains, delay and reverb are open source by Emilie Gillet (MIT), changed; `haze/PIN.md` says from what commits, what was changed and
what was left out, how it is wired and what it costs, and `haze/run.sh` builds and runs its tests with plain g++.
