# DeluQ

Port of the Synthstrom Deluge firmware engine to run headless on the Arduino UNO Q, with the
Push 2 as the control surface and audio through any class-compliant USB interface (only the Audient EVO 4 has been
tried so far). On GitHub, public:
ericdahl-dev/DeluQ. master, upstream-sync and short-lived pull request branches are
pushed, never with --force. A pull request branch merges only by pull request and is deleted on
merge (ADR 0005, amended by Eric, 2026-12-12).

## Working rules

For every person or agent that changes this repo. Roles for agents are in `.claude/agents/`.

- **Your own branch and worktree:** from a freshly fetched `origin/master`, under `.worktrees/`. A pull request's base is always
  master. Never commit to master, rebase a shared branch, or add files with `git add -A`.
- **Agents don't merge.** The session that Eric talks to reviews each diff and merges it.
- **Test first:** a failing test that shows the fault or the wish, then the change. Say what wasn't tested, and on what it was: a
  PC, armhf under emulation, or the board.
- **The board is off limits** without Eric's yes for that very test, install or restart, even for a quick look.
- **The engine's own sources** (`deluge/src`, `deluge/lib`) change only through a patch in `deluge/patches/` (ADR 0006). Prefer
  host code. Ask for the patch's number first, so that no two branches take the same one, and run
  `scripts/engine-patches.sh check` after committing.
- **Saved songs must not change:** a change that alters how a saved song sounds stops until Eric has heard his songs old against
  new.
- **Any class-compliant audio interface:** don't build, tune or word anything for the EVO 4 alone.
- **Sound comes first:** no late periods, no underruns, no voices cut. Nothing on the audio threads allocates, locks or
  touches a file. "0 underruns" isn't enough: check that the sound card's clock is within tens of ppm too.
- **This repo is public:** no addresses, passwords, network or user names, and nothing of Synthstrom's factory content (samples,
  kits, songs).
- **Upstream** (SynthstromAudible/DelugeFirmware): agents open no pull requests, issues or comments there.
- **American spelling** in code, comments, docs, commits and pull requests. CI checks it.
- **Tidy up:** when a pull request is merged, remove its worktree and build folders, each by name. Delete only what you made.

## Agent skills

### Issue tracker

Dex task list in push2-seq (dex-trial branch), not in this repo. See `docs/agents/issue-tracker.md`.

### Triage labels

Default vocabulary (`needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`) as tags in Dex task text. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: `GLOSSARY.md` and `docs/adr/` at the repo root, created lazily. See `docs/agents/domain.md`.

## The user manual

`docs/manual.md` is Eric's manual: how to use DeluQ as it is on master. Every pull request that changes what Eric can
see or do (the Push mapping, the Push or HDMI screens, the engine service, the card's songs, the engine patches)
updates `docs/manual.md` in the same pull request, or says why not on a line of its own in the body:
`no manual change: <reason>`. CI's `manual` check enforces it; `scripts/manual-check.sh` holds the list of files that
count. Describe only what is merged and works, mark what hasn't been tried on the Push or the board, and keep the
manual's "Coming" list in step.
