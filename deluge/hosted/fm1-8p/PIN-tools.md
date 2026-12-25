# fm1-8p's patch tools, pinned

Beside the engine ([PIN.md](PIN.md)), copied unchanged from the same commit,

    57e74d73b5ddef0a7890017d88b2322cebffdcf5

for `scripts/fm18p-bank-presets.py`, which makes Deluge presets of patch banks:

- `tools/jx8p.py` (a JX-8P SysEx dump into fm1-8p's values) with what it imports: `tools/params.py`,
  `tools/cutoff_curve.py` and `tools/res_top.py`. It reads the ranges from `engine/*.h` here, so it always belongs to the
  engine beside it;
- `tools/patchfile.py` (the `.fm18p` file);
- `data/jx8p-factory-1-32.syx`, the 32 factory tones: patch data and names only. The test converts them.

Never edit them here: PIN.md's rules hold. fm1-8p has its record encoder in C only (`firmware/patch_codec.c`), so
`scripts/fm18p-bank-presets.py` has its own, and its test holds that to the records in `tests/vectors/`. The rule for a tone's name (`firmware/jx8p.c`,
`name()`) is copied there too.

## Moving the pin

With step 1 of PIN.md, at the same commit:

`git archive <commit> tools/jx8p.py tools/patchfile.py tools/params.py tools/cutoff_curve.py tools/res_top.py
data/jx8p-factory-1-32.syx | tar -x -C deluge/hosted/fm1-8p`

Put the commit above, then run `python3 -I scripts/fm18p-bank-presets-test.py`. If the factory bank's records differ, the
converter has changed: a tone made anew sounds different from the frozen vectors, so stop and tell Eric. A new record
version or a new import in `tools/jx8p.py` fails the test too. Look
at `name()` in `firmware/jx8p.c` for a change by hand: only one test covers it.
