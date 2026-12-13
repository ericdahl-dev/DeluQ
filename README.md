# DeluQ

The Synthstrom Deluge firmware's engine, run headless on the Arduino UNO Q, with an Ableton Push 2 as the control
surface and audio through an Audient EVO 4. The firmware is upstream DelugeFirmware `main` (ADR 0004), plus a small,
marked series of engine patches where the host layer can't do the job (ADR 0006; the mechanism is not built yet, so
today it is upstream unmodified). The port is the host layer and tests around it. Public repo: ericdahl-dev/DeluQ.

## Layout

- `deluge/src`, `deluge/lib`: upstream's `src/` and `lib/` at the SHA in `UPSTREAM`, plus the engine patch series
  (ADR 0006; none yet).
- `deluge/tests`: upstream's `tests/` plus the port's own code: the host layer (`unit/firmware`), the instrument,
  parameter, render spike, headless and surface suites, and edits to some upstream files.
- `UPSTREAM`: the upstream DelugeFirmware commit the snapshot is at (full SHA).
- `cross/`: the Docker images builds run in: `Dockerfile.host` (deluge-host: x86-64 gcc with -m32, clang, 32-bit
  ALSA), `Dockerfile` (deluge-cross: the UNO Q's armhf cross compiler, armhf ALSA and Xlib), `armhf.cmake`.
- `*.sh` at the root: build on the devvm and run on the board (`suites-run.sh`, `headless-run.sh`, `spike-run.sh`,
  `engine-run.sh`, `hdmi-kiosk.sh`), and their checks (`board-scripts-test.sh`, `suites-board-test.sh`,
  `host-config-check.sh`, `hdmi-kiosk-board-test.sh`).
- `scripts/`: CI and the upstream sync (`pc-suites.sh`, `upstream-sync.sh`, `upstream-sync-ci.sh`, their tests).
- `docs/adr/`: decisions. `GLOSSARY.md`: the host layer's terms. `docs/patches/`: local changes parked off `deluge/src`.
  `docs/push2-mapping.md`: which Push 2 control stands for each Deluge control.

## Builds go through the devvm

Run the scripts from omarchy-black. Every build runs on the devvm (`ssh devvm-deluge-port-spike`, which sees this repo
at the same path), in Docker: deluge-host or deluge-cross. Build folders are `deluge/build-*/` (gitignored). The board
(arduino@192.168.3.74) is shared: the scripts take its lock, `~/deluge-run/.board.lock`.

- All five suites on the board: `./suites-run.sh` (cross-builds, copies, runs, one summary line per suite).
- The PC suites on the devvm (as CI runs them; `docker build -t deluge-host -f cross/Dockerfile.host cross` first):

      ssh devvm-deluge-port-spike "cd $PWD && docker run --rm --cap-add SYS_NICE --ulimit rtprio=95 \
        -u \$(id -u):\$(id -g) -e HOME=/tmp -v \$PWD:/src -w /src deluge-host sh scripts/pc-suites.sh"

## HDMI kiosk

The board boots into a fullscreen window on its HDMI output (ADR 0007) that mirrors the Push 2's display, scaled up,
with a status line: the engine's and the board's CPU, underruns, output level, and the window's redraw rate.

- `./hdmi-kiosk.sh install` cross-builds `HdmiKiosk`, copies it to the board's `~/deluq-kiosk` and sets the board up:
  lightdm autologin with X's screen saver and DPMS off, the kiosk started with the Xfce session (which turns xfwm4's
  compositing off; remove puts it back), light-locker and the Arduino App Lab window kept from starting (`hdmi-kiosk-board.sh`; checked by `hdmi-kiosk-board-test.sh`). Idempotent;
  takes effect at the next boot. `./hdmi-kiosk.sh remove` undoes it; `./hdmi-kiosk.sh status` shows it.
- The engine publishes frames only when asked: `HEADLESS_HDMI_MIRROR=1 ./headless-run.sh -sg HeadlessPlayback`.
  Otherwise the kiosk says ENGINE NOT RUNNING. It never takes the board's lock, so the suites run as before.
- Escape or Q in the kiosk quits it, leaving the desktop. The board needs `libx11-6:armhf`.

## CI: pc-suites

`.github/workflows/pc-suites.yml` runs on every push to master and every pull request, on a GitHub-hosted Ubuntu
runner. It runs the scripts' tests (`scripts/upstream-sync-test.sh`, `scripts/upstream-sync-ci-test.sh`, which needs
jq, `scripts/pc-suites-test.sh`, `suites-board-test.sh`), builds the deluge-host image (layers cached), and runs `scripts/pc-suites.sh` in it: deluge/tests configured as CI builds it
(x86-64, -m32) with the audio engine and main loop on, the five suites' executables built, and those a PC can run run.
The results go to the job summary. Compiles go through ccache, its cache kept between runs with GitHub's cache (each
run saves what it used; the nightly sync only restores master's), and the summary gives the hit rate.

- SurfaceTests, ParameterTests, InstrumentTests: run.
- RenderSpike: built, not run. Its synth renders through `Supersaw::render`, which is ARM-only (`supersaw.cpp`, built
  only for the A9).
- HeadlessTests: run with the card image and no sound card. The tests that play through a card skip themselves (and
  would reach `Supersaw::render` too); the hold-off test that pins to the UNO Q's core 3 is excluded. The container
  gets real-time rights for the timing tests.

This is a build check. The board suites are the test of the port.

## CI: armhf-cross

`.github/workflows/armhf-cross.yml` runs on the same events, as its own check, so a break that shows only in the
UNO Q's cross build stops here instead of on the board. It builds the deluge-cross image from `cross/Dockerfile`
(layers cached), adds ccache, the card image's tools and the armhf C++ runtime on top in CI (`cross/` stays as the
devvm builds it), and runs `scripts/pc-suites.sh` in it with `TOOLCHAIN=/src/cross/armhf.cmake`: the five suites
cross-built at -O2 with the audio engine and main loop on, as `suites-run.sh` builds them for the board. Compiles go
through ccache, with its own cache kept the way pc-suites keeps its. Then the same executables run under qemu-user
(binfmt), RenderSpike too, since its `Supersaw::render` is built for ARM; each step's results go to the job summary.
`RUN=0` builds without running.

## Nightly upstream sync

`.github/workflows/upstream-sync.yml` runs at 07:23 UTC every day, and by hand (workflow_dispatch). It compares
`UPSTREAM` with upstream DelugeFirmware `main`. If upstream hasn't moved, it stops, unless upstream-sync is waiting
with no pull request (below). If it has:

1. **Branch.** On `upstream-sync`: if origin has that branch, not yet merged into master, master is merged into it
   (a merge commit); otherwise it starts fresh from master.
2. **Sync** (`scripts/upstream-sync.sh <upstream clone> <commit>`):
   - `deluge/src` and `deluge/lib` mirror upstream's `src/` and `lib/` at the new SHA exactly: files added, changed
     and deleted. A local edit there is dropped (ADR 0004).
   - `deluge/tests` takes upstream's own changes from the old SHA to the new one, file by file, three-way: base
     upstream old, theirs upstream new, ours the harness's. A file the harness hasn't changed takes upstream's (added,
     changed or deleted). A file changed on both sides is merged with `git merge-file`; a conflict keeps its markers.
     A file deleted on one side and changed on the other stays as the harness has it. Each conflict is named. Files
     only the harness has are never touched. (Mirroring `deluge/tests` would delete the port.)
   - `UPSTREAM` gets the new SHA. Exit status 0 clean, 1 conflicts, 3 the old or new commit isn't in the upstream
     clone (upstream rewrote its history), touching nothing.
3. **Commit** as github-actions[bot], naming the old and new SHAs, conflict markers and all.
4. **PC suites**, as in CI, with at most 100 minutes. A failure or a timeout doesn't stop the run; it goes in the
   pull request.
5. **Pull request.** The branch is pushed (never `--force`) and the one open pull request from upstream-sync into
   master is opened or updated: the upstream SHAs and commits (linked), conflicted files, the PC suite results, and an
   unchecked line, `Board: all five suites pass natively on the UNO Q (run by hand)`. A conflict or a failed PC suite
   run puts `[failing]` in the title and says what failed. The workflow never merges.

**A pushed branch with no pull request.** If the push worked but opening the pull request failed, the next run finds
upstream unchanged but upstream-sync ahead of master with no open pull request. It then skips the sync and the commit,
runs the PC suites on upstream-sync with master merged in (that merge isn't pushed), and opens the pull request with
those results, upstream's commits from master's `UPSTREAM` to the branch's, and the conflicts named in the branch's
last sync commit. While a pull request from upstream-sync is open, an unchanged run stops, as before; a pull request
from a fork's branch of the same name doesn't count. If the check for an open pull request fails, the run fails.
So closing a sync pull request without merging gets it reopened (and rebuilt) the next night: to drop a sync, delete
the upstream-sync branch.

The work is split in two jobs: `sync` runs upstream's code (the build and suites) with a read-only token, after the
commits are fixed in a git bundle, with the checkout's `.git` mounted read-only in the build container;
`publish` pushes the bundle and edits the pull request with a write token, running none of upstream's code. The suite
summary goes into the pull request in a code block, its backticks stripped.

Pushes made with the workflow's GITHUB_TOKEN don't trigger other workflows, so pc-suites doesn't run on the sync pull
request. That is why the sync workflow runs the PC suites itself.

**Before a sync pull request merges**, run the board suites by hand, from omarchy-black, on the upstream-sync branch:
`./suites-run.sh`. All five must pass natively on the UNO Q. Then tick the line and merge with a merge commit (a squash
merge leaves upstream-sync looking unmerged, so the next sync would build on it; delete the branch after merging).

**Failures that open no pull request:** master won't merge into upstream-sync (a merge conflict), `upstream-sync.sh`
fails (exit 3: `UPSTREAM`'s commit is gone from upstream, which rewrote its history), or GitHub refuses the push.
The run fails instead, with an error saying why; GitHub notifies about failed scheduled runs. Fix it by hand on
upstream-sync (or delete the branch, so the next run starts fresh from master).

If a sync conflicts, resolve the markers on upstream-sync, commit, and push (no force). The next nightly run merges
master in and carries on from there.

If master changes a workflow file while a sync branch is open, merging it into upstream-sync may make GitHub refuse
the push (a GITHUB_TOKEN can't change workflow files). Merge or close the pull request and delete the branch; the
next run starts fresh.

## License

The Deluge firmware is GPL-3.0 ([SynthstromAudible/DelugeFirmware](https://github.com/SynthstromAudible/DelugeFirmware)),
and so is this repo, which builds on it. `LICENSE` is upstream's license file, unchanged, from the commit in `UPSTREAM`.
