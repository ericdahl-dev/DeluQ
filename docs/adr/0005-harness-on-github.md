# 0005: Where the harness lives

Date: 2026-12-12. Decided by Eric.

## Context

The harness was a local repo with no remote. ADR 0004 makes `deluge/src` track nightly DelugeFirmware `main`, synced
again and again (Dex ticket bhrzyix0). Done by hand, each sync is a chore that waits for someone to remember it. A
scheduled job can do it, but only somewhere that runs jobs.

The board can't come along. The five suites are the test of the port, and they run natively on the UNO Q, on the home
network. GitHub's runners can't reach it.

## Decision

**The harness is a GitHub repo, ericdahl-dev/DeluQ (first private, as deluge-port-spike; amended below).** master is pushed. Besides master and
upstream-sync, only short-lived pull request branches are pushed (amended below). Nothing is pushed with `--force`.

**A nightly upstream sync runs on GitHub-hosted Actions, as a build-only check.** It syncs to upstream `main` on
branch upstream-sync, builds and runs the PC suites (`scripts/pc-suites.sh`), and opens or updates one pull request
into master. It never merges. A sync whose files conflict, or whose PC suites fail or time out, still opens its pull
request, marked `[failing]`. A sync that can't be made opens none and fails the run instead: master won't merge into
upstream-sync, upstream rewrote its history (the commit in UPSTREAM is gone), or GitHub refuses the push.

**The board suites still run by hand before a sync pull request merges:** `./suites-run.sh` from omarchy-black, all
five passing natively on the UNO Q. The pull request carries that as an unchecked line.

**The UPSTREAM file records the snapshot:** one line, the full upstream SHA.

**How a sync moves files** (`scripts/upstream-sync.sh`):

- `deluge/src` and `deluge/lib` mirror upstream's `src/` and `lib/` exactly: files added, changed and deleted. A local
  change there is dropped, as ADR 0004 says of b537972 (kept as docs/patches/0001).
- `deluge/tests` can't be mirrored. It holds the port's own code: the host layer, the headless, render spike and
  surface tests, and edits to upstream files such as `tests/CMakeLists.txt`. Mirroring would delete the port. So only
  upstream's own changes from the old SHA to the new one come over, file by file, three-way: the base is upstream old,
  theirs is upstream new, ours is the harness's. A file the harness hasn't changed takes upstream's (added, changed or
  deleted). A file both changed is merged with `git merge-file`; a conflict keeps its markers and is named in the pull
  request. A file deleted on one side and changed on the other stays as the harness has it, and is named. Files only
  the harness has are never touched.

## Consequences

- Syncs happen without anyone remembering them, and each one arrives as a pull request with its upstream commits, its
  conflicts and its PC suite results.
- A green sync pull request is not a passing port. Only the board says that. The checklist line keeps it in view.
- The PC can't run everything: RenderSpike only builds there, and HeadlessTests runs without a sound card. The board
  runs them in full.
- Conflicts in `deluge/tests` are resolved by a person, on the upstream-sync branch.
- The repo's history is on GitHub. Nothing secret goes in it; the workflows use only the default GITHUB_TOKEN.

## Amendment: short-lived pull request branches (Eric, 2026-12-12)

The org ruleset lets nothing into master except by a pull request, so a change that isn't a sync needs a branch of its
own on GitHub (the ccache change, PR #3, was the first). Short-lived pull request branches are allowed: cut from master,
merged into it only by a pull request, and deleted when it merges (the repo's "automatically delete head branches"
setting is on). master and upstream-sync stay as above.

## Amendment: renamed to DeluQ and made public (Eric, 2026-12-12)

The repo is now ericdahl-dev/DeluQ, and it is public. GitHub redirects the old name. The code under `deluge/src` and
`deluge/lib` is upstream DelugeFirmware, which is GPL-3.0, so the repo is GPL-3.0 too: `LICENSE` is upstream's file,
unchanged, from the commit in UPSTREAM. Public means the board's LAN address and the machine names in the scripts and
docs can be read by anyone; Eric accepted that. The devvm keeps its host name, `devvm-deluge-port-spike`, and the
local checkout keeps its folder name, because the devvm is tied to that folder's path.

## Amendment: the sync replays the engine patch series (ADR 0006, 2026-12-12)

"How a sync moves files" changes for `deluge/src` and `deluge/lib`: they are mirrored from upstream as above, and then
the engine patch series in `deluge/patches/` is replayed on them, three-way, by `scripts/engine-patches.sh apply`. A
patch that applies is refreshed to the new upstream's context; a patch that conflicts, touches a file upstream deleted,
or is already upstream is named in the sync pull request under "Engine patches", and the sync is marked `[failing]`. So
`deluge/src` and `deluge/lib` are upstream plus the series, not upstream exactly, and CI checks that with
`engine-patches.sh check`. `deluge/tests` keeps its three-way regime, unchanged. See ADR 0006 and README.md, "Nightly
upstream sync".
