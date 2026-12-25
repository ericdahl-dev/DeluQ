# fm1-8p, pinned

The sources of Eric Dahl's fm1-8p synth engine (github.com/ericdahl-dev/fm1-8p, GPL-3.0-or-later; see `LICENSE`),
copied unchanged from commit

    1d60f3e5912e10c5027bec890f9392b22b9e9a05

`FM_SOUND_REVISION` 1. What is here: `engine/` (the synth), `firmware/patch_codec.{c,h}` and
`firmware/patch_store_tags.h` (a patch as the bytes of a saved record), `tests/vectors/` (their frozen patch records
and files), and `docs/patch-file.md` and `docs/voices.md`, which the code beside this folder refers to.

fm1-8p is inspired by mid-80s two-oscillator polysynths with a chorus. It is not affiliated with or endorsed by Roland
or M-VAVE.

## Rules

- Never edit a file in this folder. A change the engine needs goes to fm1-8p itself, then the pin moves.
- Songs always play with the newest sound. A new pin is taken on purpose: with a changelog line, and before-and-after
  clips for Eric first when the sound changes (a new `FM_SOUND_REVISION`, or their changelog says so).

## Moving the pin

1. In a clone of fm1-8p, at the new commit:
   `git archive <commit> LICENSE engine firmware/patch_codec.c firmware/patch_codec.h firmware/patch_store_tags.h
   tests/vectors docs/patch-file.md docs/voices.md | tar -x -C deluge/hosted/fm1-8p`
   (remove files that fm1-8p has deleted since; `git status` shows what changed).
2. Put the commit above, and the sound revision.
3. Make the gate's references anew from fm1-8p's own tree, built its own way, at that commit:
   `deluge/hosted/gate/gate-reference.sh <clone> <commit>` prints the table for `deluge/hosted/gate/fm18p_gate_expected.h`.
   If a hash moves, the sound has changed: stop and tell Eric.
4. Run ParameterTests (the `Fm18pGate` group).
5. Make the card's presets anew: `scripts/fm18p-presets.py` (the 32 factory tones in
   `deluge/tests/unit/headless/card/SYNTHS/FM1-8P`). `scripts/fm18p-presets-test.sh` fails in CI until that is done.
