# fm1-8p, pinned

The sources of Eric Dahl's fm1-8p synth engine (github.com/ericdahl-dev/fm1-8p, GPL-3.0-or-later; see `LICENSE`),
copied unchanged from commit

    57e74d73b5ddef0a7890017d88b2322cebffdcf5

`FM_SOUND_REVISION` 6. What is here: `engine/` (the synth), `firmware/patch_codec.{c,h}` and
`firmware/patch_store_tags.h` (a patch as the bytes of a saved record), `tests/vectors/` (their frozen patch records
and files), and `docs/patch-file.md` and `docs/voices.md`, which the code beside this folder refers to.

fm1-8p is inspired by mid-80s two-oscillator polysynths with a chorus. It is not affiliated with or endorsed by Roland
or M-VAVE.

## Sound revision 6 (taken from revision 1)

Songs always play with the newest sound, and a patch saved at revision 1 now plays at 6. In our tests of the 32
factory tones, patches saved at revision 1 sound different only through these five changes (fm1-8p's own list):

1. One LFO delay for all voices, started by a note with no key down (#511). With overlapping notes it is heard on
   tones 04, 06, 07, 08, 12, 15, 18, 20, 26, 28 and 30.
2. The mod wheel's vibrato is a triangle and ignores the LFO delay (#519).
3. The first note after a patch load starts at the patch's own settings, not at power-on values (#513). It needs the
   late fix for `fm_engine_render_add`, which the hosted slot uses.
4. No burst on a synced voice's first note (#523): factory tones 02, 04, 05, 15, 21, 22, 23 and 25.
5. SYNC does nothing while DCO-2 plays noise, as on the PG-8X (#506): tone 21.

The gate's references (`deluge/hosted/gate/fm18p_gate_expected.h`) are made anew: all 32 hashes and peaks moved, and
agree with fm1-8p's own table for 57e74d7 (sha256 of its file e935abb3...). The card's presets are remade at revision 6.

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
