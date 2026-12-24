# Hosted engines

A hosted engine is a whole synth that is not the Deluge's own: it takes notes, bends and params, picks its own voices
and renders a block. A Sound with one plays through it, then through the Deluge's effects.

- `fm1-8p/`: Eric's fm1-8p, vendored unchanged at the commit in `fm1-8p/PIN.md` (GPL-3.0-or-later). In menus: FM1-8P.
- Live controls: each engine has up to eight things a player turns and automates (`Engine::controlInfo` and on,
  `control_curves.h` for the curves). The Deluge keeps them as eight ordinary params; the names, ranges and texts are
  the engine's. A control nobody has set plays the record's own value (`Slot::kUnset`).
- `gate/`: the no-sound gate. Each of the 32 factory tones plays one script at 4 voices; the bytes must hash to what
  fm1-8p's own tree gives, built its own way (`gate-reference.sh`). Run by ParameterTests (`Fm18pGate`), on x86 and
  as armhf.

Nothing here is upstream Deluge code, so none of it is part of the engine patch series (docs/adr/0006).
