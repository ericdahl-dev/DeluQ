# The UNO Q boots into DeluQ: a kiosk-only X session and the engine as a system service

Date: 2026-12-13. Decided by Eric (2026-12-12: no Arduino desktop needed, kiosk-only X now, DRM later as d7r9l3jt;
2026-12-13: the headless session publishes to HDMI by default), for Dex ticket 1eik2uul.

## Context

ADR 0007 put the HDMI kiosk over the board's Xfce desktop: lightdm logs arduino in, Xfce starts with xfwm4, xfdesktop,
the panel, blueman and the rest, and the kiosk opens over all of it. Nothing on the board needs the desktop. The engine
didn't start at boot at all: the firmware runs only inside HeadlessTests, started by hand or by the suites, and there is
no engine daemon yet (the headless session, yuzvpi87).

## Decision

**A kiosk-only X session** (`hdmi-kiosk.sh kiosk-only`, board side `hdmi-kiosk-board.sh kiosk-only`): lightdm still
logs arduino in at boot with X's blanking off, but into a session of its own, `deluq-kiosk`
(`/usr/share/xsessions/deluq-kiosk.desktop`), which runs `~/deluq-kiosk/kiosk-only-session.sh`: blanking off, then the
kiosk, started again whenever it ends. No Xfce, no window manager (the kiosk sizes its window to the screen), no App
Lab window, no light-locker. Escape or Q only restarts the kiosk, as there is nothing under it. ADR 0007's files stay
installed, so going back is one step.

**The engine at boot as a system service** (`/etc/systemd/system/deluq-engine.service`, enabled): HeadlessTests'
HeadlessPlayback from `~/deluq-kiosk` (its own copy, so another run's `~/deluge-run` doesn't change what boots), as
arduino, with the Push 2 display and the HDMI mirror, real-time rights from the unit (`LimitRTPRIO=95`,
`LimitMEMLOCK=infinity`). Each run is 300 s under the board's lock (`flock ~/deluge-run/.board.lock`), then systemd
starts it again 5 s later. A run script waiting for the lock gets the board in that gap, so the scripts need no change,
at a cost of up to 300 s of waiting; `sudo systemctl stop deluq-engine` frees the board until the next boot. This is
"only what boot needs": the song plays, the Push 2 and the HDMI screen show the firmware. The real run loop is the
headless session's (yuzvpi87), which should replace HeadlessPlayback here.

**One command back** (`hdmi-kiosk.sh desktop`, on the board `hdmi-kiosk-board.sh desktop now`): the engine service
stopped, disabled and removed, the kiosk-only session removed, lightdm restarted into the Xfce desktop with the kiosk
over it, as ADR 0007 left it. `remove` takes away both. sshd and its configuration are never touched; every file
written carries the marker line, and a file of the same name it didn't write is left alone.

**The headless session publishes to the HDMI kiosk by default** (Eric, 2026-12-13): HeadlessPlayback mirrors unless
`HEADLESS_HDMI_MIRROR=0` (`hdmiMirrorWanted()`, `headless_song.h`), and `headless-run.sh` passes 1 unless told
otherwise. This amends ADR 0007's "publishes only when asked".

## Consequences

Measured on the board, 2026-12-13 (three desktop boots, two kiosk-only; CPU over 60 s, 2+ minutes after boot; "used" from `free -m`):

| | desktop (ADR 0007) | kiosk-only |
|---|---|---|
| kiosk on screen, s after boot | 26.5, 26.4, 25.9 | 24.5, 24.4 |
| engine running, s after boot | (by hand only) | 15.6, 15.4 |
| RAM used, engine stopped | 683, 761, 766 MB | 495, 496 MB |
| RAM used, engine running | 707 MB | 492, 496 MB |
| board CPU, engine stopped | 0.7, 0.9, 0.8 % of 4 cores | 0.7, 0.7 % |
| board CPU, engine running | 29.0 % | 29.7, 29.7 % |
| processes | 217, 214, 220 | 195 to 199 |

- The desktop idles cheaply, so the CPU freed at rest is small; the RAM freed is about 190 to 270 MB (xfce4-session,
  xfdesktop, xfce4-panel, xfwm4, blueman and the App Lab's window). The boot gains about 2 s on screen: most of the
  time to the kiosk is the kernel, X and lightdm's session start (the Xsession scripts and logind take about 4 s after
  X is ready), which kiosk-only doesn't change. KMS/DRM (d7r9l3jt) would remove X itself.
- With the engine running the board is about 29 % busy: the headless main loop spins one core (q6564fez). The audio
  routine stays at about 5 % of real time with 0 underruns (300 s runs: the service's own, 0 underruns, 5.0 %, worst call 312 us; `headless-run.sh`'s, after waiting for the
  service's lock, 0 underruns, 5.0 %, worst call 196 us). The engine's audio thread gets SCHED_FIFO 80 from the unit's
  limits.
- The engine plays the card's song at every boot, through the EVO 4, until the headless session can start without
  playing.
- The engine service holds the board's lock 300 s at a time: a suite run waits up to that long. Amended by Eric,
  2026-12-13 (p4g1abf1): the run scripts stop the service, if it is active, when they take the board, and start it
  again when they end, on failure and Ctrl-C too (`board-pause.sh`), so they no longer wait for it.
- If arduino's last login session ended, logind could remove the mirror's shared memory (`RemoveIPC`); the kiosk-only
  session keeps a session open, so this needs the session to end.

## Amended: the engine's own program, playing until stopped (Eric, 2026-12-17, Dex drxaap06)

The service no longer runs HeadlessTests' HeadlessPlayback 300 s at a time. Each restart loaded the song again (unsaved
work lost), darkened the Push 2, was the only time a Push 2 plugged in late was found, failed the run if the song had
been stopped, and with no EVO 4 came every 5 s. Eric chose "run until stopped".

- The service runs `deluq` (`deluge/tests/unit/headless/deluq_main.cpp`): one DeluQ instance
  (`deluq_instance.h`) with no test runner, which plays until SIGTERM and then stops cleanly. `Restart=always` stays,
  for a crash.
- It holds the board's lock for as long as it runs. Nothing waits for a gap any more: the run scripts already stop the
  service while they run (`board-pause.sh`, p4g1abf1), and that is now the only way they get the board.
- A missing sound card is waited for, the firmware running on; the Push 2 is looked for again every second, from the
  surface runner's thread; a stopped song is no failure; the run's figures are one log line every 300 s.
- The host layer's own failures (an unbuilt firmware function called) no longer call CppUTest's FAIL directly but a
  hook the test runners set (`host_failure.h`), so a program that isn't a test can run the host layer. `deluq` still
  links CppUTest's library: the allocator stand-in (`parameters/mocks/memory.cpp`) calls it on a bad free.
