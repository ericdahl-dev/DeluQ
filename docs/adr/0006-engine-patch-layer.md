# 0006: The engine carries a marked patch series on top of upstream

Date: 2026-12-12. Decided by Eric (21:07): "I am not trying to interface with a real Deluge. If we can be better, be
better." For Dex ticket 9mn33zse (slice 1: this decision; slice 2: the mechanism, below). Amends ADR 0004 (its rule
that `deluge/src` stays unmodified) and ADR 0005 (how a sync moves `deluge/src` and `deluge/lib`).

## Context

Until now `deluge/src` and `deluge/lib` have mirrored upstream DelugeFirmware `main` exactly (ADR 0004, ADR 0005). The
port lives around the engine, in `deluge/tests/unit/{firmware,headless,surface,render_spike}`, and reaches the engine
only the way a real Deluge's front panel does: the surface link plays the PIC chip and the encoder pins. The nightly
sync (`scripts/upstream-sync.sh`) re-mirrors both folders and drops any local edit there.

That rule keeps upstream syncs free, but it caps what DeluQ can be. Some things only the engine can do:

- **Eight encoders with their own parameters.** The Push 2 has 8 track encoders. The engine knows 2 gold knobs and 4
  encoders, and the parameters behind the gold knobs are chosen inside the engine. The surface sees only what the
  front panel sees, so it cannot give each of 8 encoders a parameter of its own (docs/push2-mapping.md, "A full
  parameter page on the 8 track encoders").
- **Bigger limits.** Voice culling, grid, track and sample limits are `constexpr` values in `deluge/src`
  (docs/push2-mapping.md, "Deluge limits"). A host setting cannot move a `constexpr`.
- **New features** that need a hook inside the engine.

Eric is not building something that must interoperate with a real Deluge's hardware, and he wants DeluQ to be better
where it can be. He chose a patch layer: `deluge/src` keeps tracking upstream, and DeluQ carries clearly marked engine
patches that every upstream sync replays. A patch that no longer applies comes to a person as a pull request. Generic
fixes also go upstream. He rejected a full fork (it loses upstream) and mirror-only (too limiting).

So the open questions are how the patches are stored and applied, how they are marked, what the nightly sync does
with them, how CI proves they hold, how to keep them few, and what happens to the files DeluQ saves.

## Options for storing and applying patches

Four ways were weighed against the same needs: a reviewer can read each patch on its own; a conflict reaches a person
with enough detail to fix it; the nightly job can run it unattended; CI can prove the patches apply; and nothing is
ever pushed with `--force` (ADR 0005).

1. **A quilt-style series, applied at build time.** `deluge/src` stays a pristine mirror. A `series` file lists
   patch files; every build applies them to a copy before compiling.
   - For: the mirror stays pristine, so the sync script needs no change; each patch is a file that can be read on
     its own.
   - Against: the code in `deluge/src` is not the code that runs. Grep, editors, debuggers and stack traces point at
     the pristine copy. Every build path has to learn to apply the series: `pc-suites.sh`, `suites-run.sh`,
     `headless-run.sh`, `spike-run.sh`, `engine-run.sh`, the armhf cross build and the devvm's builds. A conflict
     shows up as a build failure, not as markers in a file someone can resolve.
2. **A patch series, applied at sync time and committed** (chosen). The same `series` and patch files, but the sync
   applies them to the freshly mirrored tree and commits the result. `deluge/src` is upstream plus the series,
   exactly, and CI checks that equation on every pull request.
   - For: the tree is what is built and debugged, so no build script changes. Each patch is still a file with a
     description. A conflict lands as markers in `deluge/src`, in the same sync pull request that already carries
     `deluge/tests` conflicts, so the people and the workflow that resolve conflicts today handle these too.
   - Against: the patches exist twice, as files and as edits in the tree. A person editing a patched line must
     refresh the patch file. A CI check enforces that the two agree, so drift fails a pull request instead of
     hiding.
3. **Commits on a long-lived branch, rebased onto each upstream update.** The patches are a stack of commits on a
   DeluQ engine branch (in this repo or in a fork of DelugeFirmware), rebased each night.
   - For: ordinary git; a rebase stops at the conflicting commit.
   - Against: a rebase rewrites the branch, so publishing it needs `--force`, which ADR 0005 forbids. A fork has
     upstream's layout (`src/`), not ours (`deluge/src`), so it would need a second sync path. Conflicts happen in a
     rebase that no one is watching, and a nightly job cannot leave a half-rebased branch for review.
4. **Replaying marked commits.** Engine changes are ordinary commits on master, each with a trailer such as
   `Engine-Patch: 0003`. The sync finds them in history and cherry-picks them onto the new upstream.
   - For: no extra files.
   - Against: a patch revised three times is three commits to replay in order, and a fix made while resolving one
     sync conflict is just another commit that the next replay must also find. Squash merges and merge commits make
     the set hard to find. There is no single place to read "every way DeluQ's engine differs from upstream".

Option 2 keeps what is good in option 1 (a readable series) without option 1's split between the code you read and
the code you run, and it fits the sync and conflict flow the repo already has. Options 3 and 4 fail the no-force rule
and the "read the whole set in one place" need.

## Decision

**`deluge/src` and `deluge/lib` are upstream at the commit in `UPSTREAM`, plus the patch series in `deluge/patches/`,
applied in order, and nothing else.** This replaces "mirror upstream exactly" in ADR 0004 and ADR 0005. `deluge/tests`
keeps its three-way regime from ADR 0005, unchanged.

### Where patches live and how they apply

- `deluge/patches/series` lists the patch files, one per line, in the order they apply. Its format is quilt's, so a
  person may use quilt by hand, but nothing requires it: the scripts use `git apply`.
- Each patch is `deluge/patches/NNNN-short-name.patch`: a description header, then a unified diff with paths from the
  repo root (`deluge/src/...`, `deluge/lib/...`). A patch may add, change or delete files. Numbers are never reused,
  and a patch that is dropped or merged upstream leaves the series by an ordinary pull request.
- The folder sits under `deluge/` because patch context is upstream code with upstream's names, which the spelling
  check already exempts there (`.spelling-dialect`). The prose in each header is still American English.
- `docs/patches/` stays as it is: patches parked off the tree and not applied (today only 0001, the 64-bit
  `d_string` fix, see Open questions).
- One script, `scripts/engine-patches.sh`, owns the mechanism, with its tests in `scripts/engine-patches-test.sh`:
  - `apply <upstream clone>`: write upstream's `src/` and `lib/` at `UPSTREAM` into the tree, then apply each patch
    in order, three-way (below).
  - `check <upstream clone>`: prove that `deluge/src` and `deluge/lib` equal upstream at `UPSTREAM` plus the series,
    and that every patch is marked and described (below). It builds the expected trees in a scratch index from
    upstream's trees, applies the series with `git apply --cached`, and compares tree hashes with `HEAD`, so a
    blobless clone is enough: only the blobs of patched files are fetched.
  - `refresh [NNNN]`: rewrite patch files from the tree, quilt-style: patch NNNN becomes the diff between the tree
    with patches before it applied and the tree with it applied. This is how a person records an edit to a patched
    line, or a conflict they resolved.
  - `new NNNN-short-name`: capture the tree's edits beyond the current series as a new last patch, with a header
    template to fill in.

### How a patch is applied three-way

A patch's preimage is upstream's file at the old `UPSTREAM`. The sync has the upstream clone, so for each file a
patch touches it applies with that old file as the base, upstream's new file as theirs and the patched old file as
ours, the same three-way rule ADR 0005 uses for `deluge/tests`. In git terms: `git apply --3way`, with the old
upstream blobs written into the object store from the clone first, so a patch whose context moved still applies,
and a real clash leaves conflict markers in the file.

### How a patched line is marked

Every hunk carries a marker comment in the code it adds, in the file's own comment syntax:

```cpp
// DeluQ patch 0003: eight encoders, each with its own parameter
```

A change longer than a few lines is fenced with `// DeluQ patch 0003 begin` and `// DeluQ patch 0003 end`. A pure
deletion leaves a one-line marker where the code was, saying what was removed and why. Markers name the patch number,
so anyone reading the engine can find the patch file, and `check` rejects a hunk without a marker for its own patch.
Markers do not use `#ifdef DELUQ`: the patched tree is only ever built as DeluQ, and two builds of every patched line
would double what must be tested.

### How a patch is described

The header, before the diff, has these fields. `check` rejects a patch missing any of them.

```text
Subject: Eight encoders, each with its own parameter
Purpose: what the patch does for a DeluQ player, in a sentence or two.
Why not host-side: what the host layer could not do, and why.
Upstream: proposed (link) | merged upstream (link; remove at next sync) | local-only (why it is DeluQ-specific)
Files: none | adds <deluqName> elements to song, kit or synth files (see File format)
Ticket: Dex ticket id
Test: the test that fails without the patch and passes with it
```

### Keeping engine changes minimal

The host layer stays the first choice. A patch is justified only when the host cannot do the job, and its header says
why. Within that:

- **Patch a seam, not a feature.** Where possible a patch adds a small hook to the engine (a setting read at run
  time, a callback the host fills in, a limit that becomes a variable) and the feature itself is written host-side,
  in `deluge/tests/unit/...`. A seam conflicts less, reviews faster and is often generic enough to send upstream.
- **One purpose per patch**, so a conflict names one behavior and a patch can be dropped alone.
- **Generic first goes upstream.** A patch that would help any Deluge (a fix, a limit made configurable) is opened as
  a pull request to SynthstromAudible/DelugeFirmware in upstream's own style, without markers, and its header says
  `Upstream: proposed`. When it merges, the next sync finds the patch applies as empty (below) and a person removes
  it from the series.
- **A patch that changes what an existing Deluge song does is still wrong** (ADR 0004's test stands): a song, kit or
  synth from a real Deluge loads and sounds the same. Bigger limits and extra encoders add room; they do not change
  how an existing song plays.
- The README lists the series' length. A growing series is a cost paid on every sync, and the list keeps it visible.

### What the nightly sync does

`scripts/upstream-sync.sh` changes in one place: after mirroring upstream's `src/` and `lib/` at the new commit, it
applies the series (`engine-patches.sh apply`, three-way), then refreshes the files of patches that applied cleanly,
so their context and line numbers match the new upstream. Each patch ends in one of these states, and only the first
is quiet:

- **Applied cleanly** (possibly at an offset): refreshed, nothing reported.
- **Conflicted**: markers stay in the file, and a line `conflict: deluge/src/<file> (patch NNNN)` is printed, as
  `deluge/tests` conflicts are today.
- **Could not apply** (a file it touches was deleted or renamed upstream): the tree is left as upstream has it, and a
  line `conflict: deluge/patches/NNNN-... (not applied: <file> deleted upstream)` is printed.
- **Applies as empty** (upstream already contains the change): a line `conflict: deluge/patches/NNNN-... (already
  upstream: remove it from the series)` is printed.

Every state but the first makes the script exit 1, so the sync pull request is marked `[failing]` and names the patch.
A patch is never dropped from `series` and its file is never deleted by the sync: only a person removes a patch, by
pull request. `upstream-sync-ci.sh` adds the patch lines to the pull request's "Conflicts" section under their own
heading, "Engine patches", and its commit message lists them like the other conflicts. Then the sync job runs `check`
before the PC suites, and a failed check is reported in the pull request like a failed suite run.

**Resolving a patch conflict** happens on the upstream-sync branch, as ADR 0005 has it for `deluge/tests`: run
`engine-patches.sh apply` locally, fix the conflicted patch's file in the tree, run `engine-patches.sh refresh NNNN`,
let the remaining patches apply, commit the tree and the patch files, and push (never `--force`). `check` in CI then
proves the tree and the series agree again.

### How CI proves patches apply and the suites pass

- **pc-suites** gains two steps before the build: `scripts/engine-patches-test.sh` joins the scripts' tests (fixture
  repos, no network, like `upstream-sync-test.sh`), and `engine-patches.sh check` runs against a blobless, depth-1
  fetch of upstream at `UPSTREAM`. A pull request that edits `deluge/src` or `deluge/lib` without a matching patch,
  or edits a patch without the tree, or adds a hunk without its marker or a patch without its header, fails here.
- **The suites** then build and run on the patched tree, as today, in both pc-suites and armhf-cross. They need no
  change, because the tree is the patched code.
- **The nightly sync** runs `check` and the PC suites on the replayed series, and the board suites still run by hand
  before a sync pull request merges (ADR 0005). A sync that passes every check but changes a patch's behavior is
  caught only by the patch's own test, which is why each header names one.

### File format

- **Loading.** DeluQ loads any real Deluge song, kit or synth XML, and it loads and sounds the same (ADR 0004,
  non-negotiable).
- **Saving.** A DeluQ save may add fields a real Deluge ignores. The rules that keep its files loadable by a real
  Deluge:
  - Additions are new elements or attributes named with a `deluq` prefix (for example `deluqEncoderParams`), so they
    never collide with a field upstream adds later. Upstream's loaders skip tags they do not know (for songs,
    `Song::readFromFile()` falls through to its last branch, which logs "unknown tag" and calls `exitTag`), so a
    real Deluge ignores them. Each patch that adds a field checks this for the element it adds to, since every
    loader (song, kit, synth, clip) has its own tag chain.
  - No existing field changes meaning, unit or range. Where a DeluQ value has no Deluge equivalent (a ninth parameter,
    a count past a Deluge limit), the standard field keeps a value a Deluge accepts and the full value goes in a
    `deluq` field.
  - A patch never raises `earliestCompatibleFirmware` or changes `firmwareVersion` (deluge/storage/Deserializer.cpp):
    a real Deluge refuses a file whose `earliestCompatibleFirmware` is newer than its own firmware.
  - A song that uses a DeluQ-only feature may play differently on a real Deluge (eight encoder assignments become
    the Deluge's own), but it must load there without an error. Each patch header's `Files:` line says what it adds
    and how the file degrades on a Deluge.
- **Test.** For any patch with a `Files:` addition: a round trip of upstream's test songs with the DeluQ feature
  unused saves exactly what the engine saved before the patch, and a save with it used, with every `deluq` name
  removed, is a file the unpatched engine would accept.

### Changes this needs elsewhere

Made in this pull request:

- `README.md`: the opening paragraph and the Layout entry for `deluge/src` no longer say the firmware is unmodified;
  they point here, and say the mechanism is not built yet.

For slice 2, with the mechanism, so the docs describe code that exists:

- `README.md`, "Nightly upstream sync": step 2 replays the series after mirroring, the patch conflict states, and how
  to resolve one; "CI: pc-suites": the new steps; Layout: `deluge/patches/` and `scripts/engine-patches.sh`; the
  series length.
- ADR 0004: an amendment pointing here. Its rule "Engine features go upstream ... `deluge/src` stays unmodified"
  becomes "generic changes go upstream; DeluQ-specific engine changes go in the patch series", and its consequence
  "Reviewers flag any diff to `deluge/src`" becomes "a diff to `deluge/src` comes with its patch file; CI enforces
  it".
- ADR 0005: an amendment pointing here for "How a sync moves files" (`deluge/src` and `deluge/lib` are mirrored, then
  the series is replayed).
- `scripts/upstream-sync.sh` and `scripts/upstream-sync-ci.sh`: their header comments, which cite "ADR 0004:
  deluge/src stays unmodified".
- `docs/push2-mapping.md`: its "not changed" and "read only" lines (Design rules, Sources, Deluge limits, Mapping
  gaps), when the tickets for eight encoders and bigger limits pick them up.
- `CLAUDE.md` needs no change. `GLOSSARY.md` gains "Engine patch" and "Patch series".

## Slice 2: the mechanism, test-first

Strict TDD: one test, run it and see it fail, write the least code that passes, see it pass, commit, and repeat. The
script tests use fixture repos in a temporary folder, as `scripts/upstream-sync-test.sh` does: a fake upstream with
`src/`, `lib/` and `tests/`, and a fake harness. Builds, if any, go through the devvm.

1. `check` passes when `deluge/src` equals upstream at `UPSTREAM` and the series is empty.
2. `check` fails, naming the file, when `deluge/src` has an edit no patch records.
3. `check` passes with one patch in the series whose result matches the tree.
4. `check` fails when the tree matches but the patch file has been edited differently (the two disagree).
5. `check` fails when a hunk lacks `DeluQ patch NNNN` for its own number.
6. `check` fails when a header lacks one of the required fields.
7. `apply` rebuilds the tree from upstream plus the series.
8. `upstream-sync.sh` replays the series after mirroring: a clean patch applies, its file is refreshed to the new
   context, exit 0.
9. A patch that clashes with an upstream change leaves markers and prints `conflict: ... (patch NNNN)`; exit 1; the
   patch stays in `series`.
10. A patch whose file was deleted upstream is reported as not applied; exit 1; the patch stays.
11. A patch upstream already contains is reported as already upstream; exit 1; the patch stays.
12. `refresh NNNN` after a resolved conflict rewrites only patch NNNN, and `check` then passes.
13. `upstream-sync-ci.sh pr-text` puts patch conflicts under "Engine patches" and `[failing]` in the title.
14. Wiring: pc-suites runs `engine-patches-test.sh` and `check`; the sync job runs `check` before the PC suites.
15. **One trivial patch, end to end:** `0001-deluq-patch-level`, which adds a header defining `DELUQ_PATCH_LEVEL 1`
    under `deluge/src`, marked and described (`Upstream: local-only`, `Files: none`). First a test in one of the PC
    suites that fails because the macro is not defined (red on the pristine tree), then the patch via
    `engine-patches.sh new` (green), with `check` green in CI. It changes no behavior, so it proves the mechanism
    and nothing else. The first real patch (eight encoders, or a limit made a setting) is its own ticket.

Then the doc changes listed above for slice 2, and an amendment line here if the mechanism differs from this ADR.

## Consequences

- DeluQ can change the engine where the host cannot, while still taking every upstream update.
- Every way DeluQ's engine differs from upstream is in one folder, in order, each with its purpose, its upstream
  status and its test.
- Each sync costs more as the series grows, and a conflicting patch blocks a sync until a person refreshes it. Seams,
  one purpose per patch and sending generic patches upstream keep that cost down.
- The tree and the series can drift only until the next pull request: `check` fails it.
- Engine patches can make DeluQ's own saves differ from a Deluge's, but only by additions a Deluge ignores. A real
  Deluge's files still load and sound the same.
- Upstream pull requests become a regular part of the work, not an alternative to it.

## Open questions

Each has a recommended answer; Eric decides.

1. **Default limits.** ADR 0004 keeps the Deluge's voice and CPU limits on by default, with a host setting to lift
   them. With patches, a limit can become a runtime setting. Raise the defaults? Recommended: keep the Deluge's limits
   as the default until a board run measures the UNO Q's headroom (underruns at the raised limit), then decide with
   numbers. The patch that makes a limit a setting is generic enough to propose upstream.
2. **The parked 64-bit `d_string` fix** (docs/patches/0001). Make it the first real patch? Recommended: no. It is a
   generic fix, so under this ADR it goes upstream as a pull request when the Mac build (hwmrvprl) resumes; Eric's
   earlier "local-only 64-bit fixes, no upstream PRs" (2026-12-12) predates this decision and should be confirmed.
3. **Marker or `#ifdef`.** Recommended: comment markers only, as decided above. Revisit only if a patch must also
   build unpatched, for example to share code with an upstream pull request.
4. **Patches to `deluge/lib`.** Allowed by this ADR. Recommended: allowed but expected to be rare; the same rules
   apply.
5. **Where the trivial slice 2 patch's test lives.** Recommended: SurfaceTests or HeadlessTests, whichever builds
   fastest in pc-suites, since the test only checks that the patched tree is what is built.

## Amendment: the mechanism as built (slice 2, Dex ticket upakecg0, 2026-12-12)

The mechanism follows this ADR, with these differences in detail:

- `refresh` and `new` take the upstream clone too: `refresh <clone> [NNNN]` and `new <clone> NNNN-short-name`. The
  tree before a patch is upstream's, which the harness repository doesn't hold.
- `apply <clone> [<base commit>]`: the sync passes the old `UPSTREAM` as the base, the commit the patch files' context
  is from. `apply` replays the series on that base in a scratch index first, so every preimage blob is in a scratch
  object store for `git apply --3way`, and refreshes each patch that applied cleanly when the base differs from
  `UPSTREAM`. The sync's mirror step moved into `apply`. A patch after a conflicted one is not refreshed if it touches
  a conflicted file; `refresh <clone>` after resolving rewrites it, reversing it out of the tree three-way from the
  blobs of the series replayed on the last sync's base (the newest earlier `UPSTREAM` in the harness's history that it
  replays on).
- "Already upstream" is found three ways: the patch reverses cleanly; it reverses cleanly with its markers taken out
  (added lines that are only a `DeluQ patch NNNN` comment dropped, a trailing one cut off), which is how upstream
  holds a generic patch merged in its own style; or it merges three-way to no change.
- A patch that doesn't replay on its own base (a conflict committed at the last sync without a refresh) is skipped and
  named `conflict: deluge/patches/NNNN-... (does not replay on <base>: ...)`, saying how to restore a resolution that
  was committed without refresh; a three-way apply that fails without leaving a
  conflicted file is named `conflict: deluge/patches/NNNN-... (does not apply: <reason>)`. Both exit 1.
- A hunk of a file the patch deletes outright needs no marker: there is nowhere to keep one.
- A header field may continue on indented lines; `check` requires each field's first line to have a value.
- Open question 5: the trivial patch's test is in HeadlessTests (`EnginePatches`), not SurfaceTests. SurfaceTests
  builds fastest but compiles no firmware and has no firmware include path by design; HeadlessTests builds the
  firmware from `deluge/src`, so its test proves the patched tree is the one built.
- The sync job writes a failed `check`'s output to `check-failed.txt`, which `upstream-sync-ci.sh pr-text` reports
  under "Engine patch check".
