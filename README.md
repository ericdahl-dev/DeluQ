# DeluQ

<!-- The status lines below mirror docs/manual.md by hand; update them with it. -->

**The Synthstrom Deluge's firmware engine, headless on an Arduino UNO Q, played from an Ableton Push 2.**

![DeluQ's HDMI screen as its code draws it: the song, the transport and the engine's health along the top, and a strip for each of 8 tracks](site/assets/hdmi-mix-page.png)

DeluQ runs the Deluge's own open-source firmware engine on a small Linux board, with no Deluge hardware. The Push 2 is
its front panel, a class-compliant USB interface its audio (an Audient EVO 4 so far), and an HDMI monitor shows a mirror of the Push's display and a dashboard.

**Status: early.** The engine is running about 15 seconds after power-up and plays the card's song. The Push 2's display, its MIDI link and
the pad colors have run with a real Push, and the HDMI dashboard runs on the board. Page Left and Right and note repeat
pass the tests but are not yet tried on the Push. The engine now plays until it is stopped, and finds a Push 2 or an
audio interface plugged in late; that too passes the tests and is not yet tried on the board.

- **Site:** https://ericdahl-dev.github.io/DeluQ/
- **User manual:** [docs/manual.md](docs/manual.md) (also [on the site](https://ericdahl-dev.github.io/DeluQ/manual/)):
  what to plug in, what each Push 2 control does, what works and what is coming.

DeluQ is an unofficial project. It is not affiliated with or endorsed by Synthstrom Audible or Ableton.

## Development

The Synthstrom Deluge firmware's engine, run headless on the Arduino UNO Q, with an Ableton Push 2 as the control
surface and audio through a class-compliant USB interface (an Audient EVO 4 so far). The firmware is upstream DelugeFirmware `main` (ADR 0004), plus a small,
marked series of engine patches where the host layer can't do the job (ADR 0006, `deluge/patches/`). The port is the
host layer and tests around it. Public repo: ericdahl-dev/DeluQ.

**Using it:** [docs/manual.md](docs/manual.md), the user manual: what to plug in, what each Push 2 control does, and
what the HDMI screen shows.

### Layout

- `deluge/src`, `deluge/lib`: upstream's `src/` and `lib/` at the SHA in `UPSTREAM`, plus the engine patch series,
  and nothing else (ADR 0006).
- `deluge/patches/`: the engine patch series: `series` lists the patches in the order they apply (quilt's format), and
  each `NNNN-short-name.patch` is a header (Subject, Purpose, Why not host-side, Upstream, Files, Ticket, Test) and a
  diff, every hunk marked `// DeluQ patch NNNN` in the code it adds. The series today is 15 patches long:
  `0001-deluq-patch-level` (defines `DELUQ_PATCH_LEVEL`, proving the mechanism), `0002-param-edit-seam`
  (`View::modEncoderActionForParam()`: the host turns any parameter as a gold knob turns its own),
  `0003-more-sections` (64 sections, what is past 23 saved as `deluqSection`), `0004-next-section-in-bounds` (an
  upstream off-by-one in the grid layout's next section; to send upstream), `0005-scheduler-clock-runs-on` (only the
  scheduler's first `start()` starts its clock, so the host's slices keep the system tick count running),
  `0006-scheduler-idle-hook` (with nothing due, the scheduler calls a hook the host sets, which sleeps, in place of
  running the audio routine again at once), `0007-output-meters` (a tap after each output renders into the song's
  mix, for per-output meters), `0008-repeat-on-its-step` (a record quantize interval set for the moment, so a note
  repeat records on its own step), `0009-cull-counts` (the engine's voice culls counted by path, for the
  engine-late counters), `0010-seam-turns-quiet` (a seam turn shows no value popup, for the Push's Mix page, and
  marks its own track edited), `0011-scheduler-clock-in-ticks` (the scheduler's clock adds the OS timer's ticks as
  they are, not through seconds and back, which on the 32-bit host were software conversions),
  `0012-scheduler-poll-floor` (a floor the host sets on how often the scheduler polls any task below the audio
  routine's priority; the host's is 0.5 ms), `0013-dx7-bank-bounds` (a DX7 bank file is never read past its buffer,
  and a damaged one is refused or brought into range; to send upstream), `0014-dx7-bank-fields` (a bank's voices keep
  their right scaling depth, LFO wave and pitch mod sensitivity; to send upstream) and `0015-dx7-vibrato-depth` (a DX7
  voice's vibrato follows its depth above 50, where a signed product overflowed; to send upstream). Each patch is paid for on every sync, so keep this count in view.
- `deluge/tests`: upstream's `tests/` plus the port's own code: the host layer (`unit/firmware`), the instrument,
  parameter, render spike, headless and surface suites, and edits to some upstream files.
- `UPSTREAM`: the upstream DelugeFirmware commit the snapshot is at (full SHA).
- `cross/`: the Docker images builds run in: `Dockerfile.host` (deluge-host: x86-64 gcc with -m32, clang, 32-bit
  ALSA), `Dockerfile` (deluge-cross: the UNO Q's armhf cross compiler, armhf ALSA and Xlib), `armhf.cmake`.
- `*.sh` at the root: build on the devvm and run on the board (`suites-run.sh`, `headless-run.sh`, `spike-run.sh`,
  `engine-run.sh`, `hdmi-kiosk.sh`; the first four source `board-pause.sh`), and their checks
  (`board-scripts-test.sh`, `suites-board-test.sh`, `host-config-check.sh`, `hdmi-kiosk-board-test.sh`,
  `hdmi-kiosk-test.sh`, `board-setup-test.sh`).
- `scripts/`: CI and the upstream sync (`pc-suites.sh`, `upstream-sync.sh`, `upstream-sync-ci.sh`, their tests),
  `card-image.sh` (the board's card image, with its test), `card-settings.py` (the card's settings kept over a deploy,
  with its test), `card-swap.py` (the deploy's swap, which loses no file, and the way back, with its test),
  `thread-tests.sh` (ThreadTests, below), `stress.sh` (the stress test, below), `song-view-fuzz.sh` (the song view's, below), and `engine-patches.sh`, which owns the patch series (below, "Engine
  patches"), with its tests in `engine-patches-test.sh`.
- `docs/adr/`: decisions. `GLOSSARY.md`: the host layer's terms. `docs/patches/`: local changes parked off `deluge/src`.
  `docs/push2-mapping.md`: which Push 2 control stands for each Deluge control.
  `docs/push2-ux-spec.md` (mockups in `docs/ux/`): the Push-native interaction design, proposed.

### Builds go through the devvm

Run the scripts from omarchy-black. Every build runs on the devvm (`ssh devvm-deluge-port-spike`, which sees this repo
at the same path), in Docker: deluge-host or deluge-cross. Build folders are `deluge/build-*/` (gitignored). The board
(arduino@<board>) is shared: the scripts take its lock, `~/deluge-run/.board.lock`. Here and below, set `<board>` to
your board's address or hostname (the scripts have it set already).

- All five suites on the board: `./suites-run.sh` (cross-builds, copies, runs, one summary line per suite).
- The test executables are listed once, in `suites.txt`, which `suites-run.sh`, `suites-board.sh` and `scripts/pc-suites.sh` read. A new suite is one line there; `scripts/suites-manifest-test.sh` fails when CMake builds an executable that is neither listed nor deliberately left out.
- The PC suites on the devvm (as CI runs them; `docker build -t deluge-host -f cross/Dockerfile.host cross` first):

      ssh devvm-deluge-port-spike "cd $PWD && docker run --rm --cap-add SYS_NICE --ulimit rtprio=95 \
        -u \$(id -u):\$(id -g) -e HOME=/tmp -v \$PWD:/src -w /src deluge-host sh scripts/pc-suites.sh"

- ThreadTests on the devvm, after a change to the host layer's threads: the serial ports module, the snapshot's popup
  text, the surface runner, the Push screen (the Push 2's display) and the Codec ring with its cards, built 64-bit with ThreadSanitizer
  (`deluge/tests/threads`). Fails on any data race but the known one on the firmware's serial TX rings
  (`deluge/tests/threads/tsan.supp`). CI runs it too, after the PC suites. About a minute, most of it the build:

      ssh devvm-deluge-port-spike "cd $PWD && docker run --rm --security-opt seccomp=unconfined \
        -u \$(id -u):\$(id -g) -e HOME=/tmp -v \$PWD:/src -w /src deluge-host sh scripts/thread-tests.sh"

- The stress test, after a change to the card's code, the scheduler or the engine patches, and after an upstream sync: a
  random hand on the pads, buttons, encoders and a MIDI keyboard while songs are loaded, saved and recorded, checked as
  it goes. A few minutes a seed; not part of CI. What it takes and what a failure leaves are at the top of
  `scripts/stress.sh`:

      ssh devvm-deluge-port-spike "cd $PWD && docker run --rm --cap-add SYS_NICE \
        -u \$(id -u):\$(id -g) -e HOME=/tmp -v \$PWD:/src -w /src deluge-host sh scripts/stress.sh 1 2 3 4"

- The song view's fuzz, after a change to clips, takes, solo, undo or the song view, and after an upstream sync: random
  presses there and in the arranger, in simulated time, so a minute a seed is a hundred or more short songs. It needs a
  build that `stress.sh` or `pc-suites.sh` has made; the same command as above with `scripts/song-view-fuzz.sh 1 2 3 4`.
  Not part of CI.

### HDMI kiosk

The board boots into a fullscreen window on its HDMI output (ADR 0007). On the board's 1920 x 1080 monitor it is the
HDMI screen (`hdmi_mix_page.h`; the design: `docs/ux/hdmi-mix-page.md`): a header with the song, Session or Arranger and
the track count, the selected track, bar.beat, BPM and four health tiles (load, the board's CPU, underruns, output),
and a Mix page in track colors with a strip for each track (up to 64) in the Session grid's order. The popup's text is a
banner over the strips; while the Deluge has a menu open, the Push 2's picture shows over them at 2x. The HDMI screen
has no input. A monitor of any other size shows the Push 2's display, scaled up, with a one-line status instead.

- A track's meter is what the track adds to the mix, before the song's effects and volume; 0 dB is where it would clip
  the output on its own with the song's volume at its default. MIDI and CV tracks have none.
- The health tiles fill only when something is wrong: LOAD amber from 70% and red from 90%; UNDERRUNS red for 30 s after
  one, then amber text until 60 s; OUT says CLIP on red for 10 s.
- With no engine the page says ENGINE STARTING for 20 s (boot, or a restart of the engine service), then ENGINE NOT
  RUNNING on a red band.
- To see the page with no board: build `HdmiPageShot` (target in `deluge/tests/unit/surface`) and run
  `HdmiPageShot <folder> [state...]`. It writes each of the design's states (normal, few-tracks, one-track,
  four-tracks, two-tracks, tracks-16, tracks-32, tracks-48, solo-mute-arranger, clips-off-session, clipping, overload,
  underrun-past, recording-long-names, stopped, no-song, popup, menu, no-song-menu, engine-starting,
  engine-not-running, haze-frozen, and the help pages, help-1 to help-11) as `<folder>/<state>.png`, drawn by the kiosk's own code from made-up shared memory over made-up
  time, to set beside `docs/ux/hdmi-mix-page/`.
- After a change to the shared memory's layout, deploy the kiosk and the engine together (`./hdmi-kiosk.sh kiosk-only`
  does). Of different versions, they don't see each other: the kiosk says ENGINE NOT RUNNING.

- `./hdmi-kiosk.sh kiosk-only` boots the board into DeluQ, not the desktop (ADR 0008): it cross-builds `HdmiKiosk` and
  `deluq`, copies them, the card image and `hdmi-kiosk-board.sh` to the board's `~/deluq-kiosk`, and switches
  at once (lightdm restarts) to a kiosk-only X session (no Xfce, no window manager, no App Lab, no light-locker) and the
  engine service, `deluq-engine.service`, which runs `deluq`: the card's song with the Push 2 and the HDMI mirror,
  under the board's lock, until the service is stopped (below, "The engine's program"). sshd is untouched.
  The card image is `scripts/card-image.sh`'s: the repo's card folder, then, with `DELUQ_CARD_EXTRA=<folder>`, that
  folder's contents (rsynced to the devvm's `~/deluq-card-extra` first; never into the repo), then, with
  `DELUQ_START_SONG=<path in it>`, that song as `SONGS/HEADLESS.XML`. Sized to fit plus 64 MiB free, never under 192 MiB,
  in 32 KiB clusters (FAT16).
  Tests: `scripts/card-image-test.sh` and `hdmi-kiosk-test.sh` (the deploy's own checks, the rsync, the board's free
  space and what a deploy keeps, with stand-ins for ssh and rsync). Both need mtools; CI runs them in deluge-host.
  The Deluge's settings (its flash memory; `host_flash.h`) are in `~/deluq-kiosk/settings.flash`, which the service names
  as `DELUQ_SETTINGS`: no deploy touches it. Beside it, `push-palette.txt` (`DELUQ_PUSH_PALETTE`) keeps the Push 2's
  factory colors, learned once (`docs/manual.md`, "The Push's own colors"). Without `DELUQ_SETTINGS` (a run by hand, the tests, a bounce) the engine
  starts with the defaults and keeps nothing.
  The settings the Deluge keeps on its card (the `SETTINGS` folder) go from the old card image into the new one on the
  board, just before the swap, with the engine stopped, all of them or none: `scripts/card-settings.py` (python3's standard library, so
  nothing needs installing on the board; `scripts/card-settings-test.sh`). `DELUQ_KEEP_SETTINGS=0` leaves them behind.
  They aren't in the share sync: a file edited or restored there would change the engine's settings.
  `scripts/card-swap.py` does the swap (its test: `scripts/card-swap-test.sh`): what is on the old card and, by content,
  neither on the new one nor in `~/deluq-share` goes into the share, and the card before the old one is only deleted if
  all of it is elsewhere. `./hdmi-kiosk.sh back` puts the card and engine before the last deploy back.
- `./hdmi-kiosk.sh desktop` is the one command back: the engine service stopped and removed, the Xfce desktop with the
  kiosk over it, at once. On the board itself: `sh ~/deluq-kiosk/hdmi-kiosk-board.sh desktop now`.
- `./hdmi-kiosk.sh install` sets up ADR 0007's kiosk over the desktop only: lightdm autologin with X's screen saver and
  DPMS off, the kiosk started with the Xfce session (which turns xfwm4's compositing off; remove puts it back),
  light-locker and the Arduino App Lab window kept from starting. Idempotent; takes effect at the next boot.
- `./hdmi-kiosk.sh remove` undoes all of it; `./hdmi-kiosk.sh status` shows it (`hdmi-kiosk-board.sh`; checked by
  `hdmi-kiosk-board-test.sh`).
- `./hdmi-kiosk.sh setup <arguments>` copies `board-setup.sh` to the board and runs it: the Wi-Fi tied to its access point, its
  power saving and the unattended updates off, each with its undo, and `setup update`. The tie reconnects the Wi-Fi, so no
  deploy runs it, and it undoes itself unless confirmed over a new connection. `docs/board-setup.md` has the details and
  the way from a fresh flash to a board that boots into DeluQ. Checked by `board-setup-test.sh`.
- **The engine's program**, `deluq` (target `deluq` in `deluge/tests/unit/headless`; `deluq_main.cpp`), is one DeluQ
  instance (`deluq_instance.h`: boot, the card's song, the sound card, the surface runner, run, stop, report) made from
  the `HEADLESS_*` and `DELUQ_*` variables, with no test runner. It plays until SIGTERM or Ctrl-C, then stops cleanly (the Push 2's
  palette back, the Push 2 handed to Live) and prints its report. While it runs: one status line every 300 s
  (`HEADLESS_LOG_SECONDS`), a missing or unplugged sound card tried again every 5 s with the firmware running on, and
  a Push 2 plugged in late or back found within a second, from the surface runner's thread. `HEADLESS_PLAY_SECONDS`
  ends it after that long. HeadlessTests' `HeadlessPlayback` is a test of the same instance on the board, for a set
  time and with a sound card it must have.
- With `HEADLESS_PUSH2_DISPLAY=1` (the engine service sets it) the Push 2 is the surface: its display shows the OLED,
  and the engine talks MIDI with it on its User Port (pads, buttons and encoders in; pad colors, LEDs and the palette
  out; GLOSSARY "Push MIDI port"). `HEADLESS_PUSH2_MIDI=0` turns the MIDI off; `HEADLESS_PUSH2_LOG=1` prints each
  message from the Push 2 but channel pressure; `HEADLESS_TAIL=200` shows more of a `headless-run.sh` run's output
  than its last 40 lines. `HEADLESS_REALTIME=0` leaves the firmware's thread ordinary (ADR 0009), to compare.
- The engine publishes frames to the kiosk unless told not to: `./headless-run.sh -sg HeadlessPlayback` mirrors;
  `HEADLESS_HDMI_MIRROR=0` turns it off. With no engine running the kiosk says ENGINE NOT RUNNING. The kiosk never
  takes the board's lock.
- The run scripts (`headless-run.sh`, `suites-run.sh`, `engine-run.sh`, `spike-run.sh`) stop the engine service, if
  it is active, when they take the board, and start it again when they end: done, failed or stopped with Ctrl-C
  (`board-pause.sh`, p4g1abf1). Not active or not installed, it is left as it is. A Ctrl-C, or a dropped connection,
  also stops the run on the board within a few seconds, so the service gets the board's lock back at once
  (`BOARD_RUN_GUARD` in `board-pause.sh`, kes4doxa). To keep the board for a while:
  `ssh arduino@<board> sudo systemctl stop deluq-engine` (it starts again at the next boot, or with `start`).
- Escape or Q quits the kiosk: over the desktop it leaves the desktop; in the kiosk-only session it only restarts. The
  board needs `libx11-6:armhf`.

### CI: pc-suites

`.github/workflows/pc-suites.yml` runs on every push to master and every pull request, on a GitHub-hosted Ubuntu
runner. It runs the scripts' tests (`scripts/upstream-sync-test.sh`, `scripts/engine-patches-test.sh`,
`scripts/upstream-sync-ci-test.sh`, which needs jq, `scripts/pc-suites-test.sh`, `suites-board-test.sh`), then the
engine patch check: a blobless, depth-1 fetch of upstream at `UPSTREAM` and `scripts/engine-patches.sh check` against
it, which fails a pull request that edits `deluge/src` or `deluge/lib` without a matching patch, edits a patch without
the tree, or adds a hunk without its marker or a patch without its header. Then it builds the deluge-host image (layers
cached), runs the board scripts' tests in it (`board-scripts-test.sh`, `hdmi-kiosk-board-test.sh`: they need setsid and
`env --default-signal`), and runs `scripts/pc-suites.sh` in it: deluge/tests configured as CI builds it
(x86-64, -m32) with the audio engine and main loop on, the suites' executables built, and those a PC can run run.
The results go to the job summary. Compiles go through ccache, its cache kept between runs with GitHub's cache (master
saves what it used if it compiled anything new, a pull request if that was over a tenth of its compiles:
`scripts/ccache-trim.sh`; the nightly sync only restores master's), and the summary gives the hit rate.
FetchContent's sources are always built from `deluge/build-deps`, fetched or cached: their path is part of ccache's key,
so a build that took them from anywhere else would miss on nearly every compile.

- SurfaceTests, ParameterTests, InstrumentTests: run.
- RenderSpike: built, not run. Its synth renders through `Supersaw::render`, which is ARM-only (`supersaw.cpp`, built
  only for the A9).
- HeadlessTests: run with the card image and no sound card. The tests that play through a card skip themselves (and
  would reach `Supersaw::render` too); the hold-off test that pins to the UNO Q's core 3 is excluded. The container
  gets real-time rights for the timing tests.
  It runs in three parts at once, by test group, each with a card image of its own, and the other suites run beside
  them: most of its time is spent waiting. The script checks that the parts ran every test the program lists. A new
  test group needs no change: it runs in the last part, and the summary has each part's time (they were balanced on 2026-12-28; look at them as groups are added). To move one, see `HEADLESS_1` and on in `scripts/pc-suites.sh`.
  The parts run shuffled (CppUTest's `-s`), all with one seed that is new for each run. The summary names it and the
  command that runs the same order again (`HEADLESS_SEED=<seed> sh scripts/pc-suites.sh`), and so does a failed part.
  The armhf run under qemu keeps the usual order, unless `HEADLESS_SEED` is set.
- SectionReorder (`deluge/tests/section_reorder`, ninja target `section_reorder_tests`): run. Every section move's
  undo/redo round trip against a mock song, 266,112 scenarios at 64 sections. Not CppUTest: its `Passed N ...` line is
  its count line.

This is a build check. The board suites are the test of the port.

A pull request that changes only `site/`, `docs/` or Markdown skips the image, the board scripts' tests in it and the
suites, here and in armhf-cross: `scripts/ci-scope.sh` decides, inside the job, since both are required checks and must
report. The scripts' tests, the benchmark tables' checks and the engine patch check always run. Anything it can't tell
(a push to master, a failed diff) runs everything.

### CI: armhf-cross

`.github/workflows/armhf-cross.yml` runs on the same events, as its own check, so a break that shows only in the
UNO Q's cross build stops here instead of on the board. It builds the deluge-cross image from `cross/Dockerfile`
(layers cached; it carries ccache, the card image's tools and the armhf C++ runtime, as the devvm's image does), and
runs `scripts/pc-suites.sh` in it with `TOOLCHAIN=/src/cross/armhf.cmake`: the suites
cross-built with the deployed build's optimization (`cross/board-build.cmake`) and with the audio engine and main loop
on, as `suites-run.sh` builds them for the board. Compiles go
through ccache, with its own cache kept the way pc-suites keeps its. Then the same executables run under qemu-user
(binfmt), RenderSpike too, since its `Supersaw::render` is built for ARM, and SectionReorder; each step's results go
to the job summary. `RUN=0` builds without running.

### CI: manual

`.github/workflows/manual.yml` runs on every pull request, and again when its body is edited. It runs
`scripts/manual-check-test.sh`, then `scripts/manual-check.sh` on the files the pull request changes: one that changes
what Eric can see or do (the list is in the script) and not `docs/manual.md` fails, unless its body has a line
`no manual change: <reason>` (CLAUDE.md, "The user manual").

### Nightly upstream sync

`.github/workflows/upstream-sync.yml` runs at 07:23 UTC every day, and by hand (workflow_dispatch). It compares
`UPSTREAM` with upstream DelugeFirmware `main`. If upstream hasn't moved, it stops, unless upstream-sync is waiting
with no pull request (below). If it has:

1. **Branch.** On `upstream-sync`: if origin has that branch, not yet merged into master, master is merged into it
   (a merge commit); otherwise it starts fresh from master.
2. **Sync** (`scripts/upstream-sync.sh <upstream clone> <commit>`):
   - `deluge/src` and `deluge/lib` are mirrored from upstream's `src/` and `lib/` at the new SHA (files added,
     changed and deleted), and then the engine patch series is replayed on them, three-way, by
     `scripts/engine-patches.sh apply` (below, "Engine patches"). Each patch ends in one of these states; only the
     first is quiet:
     - applied cleanly (at an offset, or merged three-way): its file is refreshed to the new upstream's context;
     - conflicted: markers stay in the file, and `conflict: deluge/src/<file> (patch NNNN)` is printed;
     - not applied, because a file it changes was deleted or renamed upstream: the tree stays as upstream has it, and
       `conflict: deluge/patches/NNNN-<name>.patch (not applied: <file> deleted upstream)` is printed;
     - already upstream (it reverses cleanly, also with its markers taken out, as upstream would merge a generic
       patch, or merges to no change):
       `conflict: deluge/patches/NNNN-<name>.patch (already upstream: remove it from the series)` is printed;
     - does not replay on its base (a conflict committed at the last sync without a refresh, so the patch file no
       longer applies to its own base): skipped, the tree left as upstream has it, and
       `conflict: deluge/patches/NNNN-<name>.patch (does not replay on <base>: ...)` is printed. If HEAD's copies of
       its files have no conflict markers, a resolution was committed without refresh, and the mirror has just
       overwritten it: the line says so and names the `git checkout HEAD -- <files>` that restores it before
       `refresh`;
     - does not apply (a three-way apply failed without leaving a conflicted file, for example a deletion of a file
       upstream changed): the tree stays as it was, and `conflict: deluge/patches/NNNN-<name>.patch (does not apply:
       <git's reason>)` is printed.

     The sync never removes a patch from `series` or deletes a patch file: only a person does, by pull request.
   - `deluge/tests` takes upstream's own changes from the old SHA to the new one, file by file, three-way: base
     upstream old, theirs upstream new, ours the harness's. A file the harness hasn't changed takes upstream's (added,
     changed or deleted). A file changed on both sides is merged with `git merge-file`; a conflict keeps its markers.
     A file deleted on one side and changed on the other stays as the harness has it. Each conflict is named. Files
     only the harness has are never touched. (Mirroring `deluge/tests` would delete the port.)
   - `UPSTREAM` gets the new SHA. Exit status 0 clean, 1 conflicts, 3 the old or new commit isn't in the upstream
     clone (upstream rewrote its history), touching nothing.
3. **Commit** as github-actions[bot], naming the old and new SHAs and every conflict, conflict markers and all.
4. **Engine patch check** (`scripts/engine-patches.sh check`), then the **PC suites**, as in CI, with at most 100
   minutes. A failed check, a failure or a timeout doesn't stop the run; each goes in the pull request.
5. **Pull request.** The branch is pushed (never `--force`) and the one open pull request from upstream-sync into
   master is opened or updated: the upstream SHAs and commits (linked), conflicted files (engine patch conflicts
   under their own heading, "Engine patches"), the engine patch check's output if it failed, the PC suite results, and
   an unchecked line, `Board: all five suites pass natively on the UNO Q (run by hand)`. A conflict, a failed check or
   a failed PC suite run puts `[failing]` in the title and says what failed. The workflow never merges.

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
master in and carries on from there. An engine patch conflict is resolved the same way, plus a refresh (below).

**The saved-song golden.** `deluge/tests/unit/headless/card/SAVED/PRE0003.XML` is the card's song as the engine saved
it before engine patch 0003, byte for byte: upstream's `firmwareVersion` and every field upstream saves.
`ASongWithNothingPastSection23SavesTheSameBytesAsBeforeThePatch` (HeadlessTests, `more_sections_tests.cpp`) checks
that the song, which uses nothing past section 23, still saves those bytes. So a sync that changes what upstream saves
(a new field, a changed default, a new version string) fails that test until the golden is resaved, and the sync pull
request says so under "PC suites". The test is x86-only (ARM rounds some saved floats differently), so the board
suites don't catch it. To resave it, on the upstream-sync branch, on the devvm:

1. Build and run the PC suites (above, "Builds go through the devvm"), so `deluge/build-pc` holds HeadlessTests and
   the card image.
2. Run that test alone, so nothing else saves over the song, then copy the song it saved off the card image:

       ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp \
         -e HEADLESS_CARD=/src/deluge/build-pc/card.img -v \$PWD:/src -w /src deluge-host sh -c \
         'deluge/build-pc/unit/headless/HeadlessTests -sg MoreSections \
            -sn ASongWithNothingPastSection23SavesTheSameBytesAsBeforeThePatch;
          mcopy -o -i deluge/build-pc/card.img ::SONGS/SECTIONS.XML deluge/tests/unit/headless/card/SAVED/PRE0003.XML'"

3. Check `git diff` on the golden before committing it. It must hold no `deluq` name, and each change must be
   upstream's (in the compare link's song-saving code), not the patch series'. A change you can't trace to upstream is
   a patch bug, not a golden to resave.
4. Commit the golden on upstream-sync and push (no force); the PC suites pass again.

### Engine patches

`scripts/engine-patches.sh` owns the series (ADR 0006). Every command takes a clone of upstream DelugeFirmware (it may
be blobless; `check` works from a depth-1 fetch of `UPSTREAM`), and runs in the harness:

- `check <clone>`: proves `deluge/src` and `deluge/lib` at HEAD are upstream at `UPSTREAM` plus the series, every hunk
  marked with its own patch number and every header complete, and the series and `deluge/patches/` agree (names
  `NNNN-short-name.patch`, each listed once, no number twice, no unlisted patch). It names each file that differs and
  each patch at fault. Nothing is written to the harness (a blobless clone fetches the blobs it reads).

Patches must be git-style diffs (`git diff`, or `new`): quilt's and `diff -u`'s own output has no `diff --git` lines,
and `check` rejects it. Paths with whitespace are rejected too.
- `apply <clone> [<base commit>]`: writes upstream's `src/` and `lib/` at `UPSTREAM` into the tree, then applies the
  series three-way. With a base (the sync passes the old `UPSTREAM`), the patch files' context is upstream at that
  commit, and a patch that applies cleanly is refreshed to `UPSTREAM`'s.
- `refresh <clone> [NNNN]`: rewrites patch NNNN (each patch in turn, with no number) from the working tree,
  quilt-style: the diff between upstream plus the patches before it and the tree less the patches after it. Its header
  is kept.
- `new <clone> NNNN-short-name`: records the working tree's edits beyond the series (uncommitted or committed) as a new
  last patch, with an empty header template that `check` rejects until it is filled in.

**Making a patch.** Only where the host layer can't do the job; patch a seam, not a feature, one purpose per patch,
and send a generic change upstream instead (ADR 0006). Edit `deluge/src`, marking every hunk in the code it adds:
`// DeluQ patch NNNN: why`, or `// DeluQ patch NNNN begin` and `// DeluQ patch NNNN end` around a longer change, and a
one-line marker where code was deleted. Then run `scripts/engine-patches.sh new <clone> NNNN-short-name`, fill in the
header, run `check`, and commit the tree, `series` and the patch file together. To change a patched line later, edit
it and run `refresh <clone> NNNN`.

**Resolving a patch conflict** on the upstream-sync branch, with a clone of upstream main: fix the markers in each
`deluge/src` file the conflict names, keeping the patch's marker; run `scripts/engine-patches.sh refresh <clone>`,
which rewrites every patch in order. A later patch the sync left in the old context (it touches a conflicted file) is
reversed out of the tree three-way. Its old blobs usually come from the harness's own history; if not, from the series
replayed on the last sync's base (the newest earlier `UPSTREAM` in the harness's history it replays on), and a
depth-1 fetch may lack that commit, so a fuller clone (a blobless clone of main) may be needed. Run `check`; then
commit the tree and the patch files, and push (never `--force`). Refresh before committing a resolution: one
committed without it no longer replays at the next sync, which overwrites it and says how to restore it. A patch
reported as not applied or already upstream is fixed by editing or removing it by hand (removing it from `series`
too) and running `check`.

If master changes a workflow file while a sync branch is open, merging it into upstream-sync may make GitHub refuse
the push (a GITHUB_TOKEN can't change workflow files). Merge or close the pull request and delete the branch; the
next run starts fresh.

## License

The Deluge firmware is GPL-3.0 ([SynthstromAudible/DelugeFirmware](https://github.com/SynthstromAudible/DelugeFirmware)),
and so is this repo, which builds on it. `LICENSE` is upstream's license file, unchanged, from the commit in `UPSTREAM`.
