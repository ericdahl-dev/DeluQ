# DeluQ

Port of the Synthstrom Deluge firmware engine to run headless on the Arduino UNO Q, with the
Push 2 as the control surface and audio through the Audient EVO 4. On GitHub, public:
ericdahl-dev/DeluQ. master, upstream-sync and short-lived pull request branches are
pushed, never with --force. A pull request branch merges only by pull request and is deleted on
merge (ADR 0005, amended by Eric, 2026-12-12).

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
