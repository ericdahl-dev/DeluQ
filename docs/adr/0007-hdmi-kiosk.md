# The HDMI mirror is an X11 kiosk process fed through shared memory

Date: 2026-12-12. Stack decided by Eric; the frame path decided here, for Dex ticket fz63lskj (HDMI stage 1: mirror the
Push 2 display on HDMI).

## Context

The UNO Q drives a monitor over USB-C DisplayPort alt mode (card0-DP-1, 1920x1080). The board already runs lightdm,
Xorg and an Xfce desktop for its user, arduino; light-locker locked that session, and X blanked the screen, after 600 s
without input. Stage 1 shows the Push 2's 960x160 display frames scaled up, with a status line for CPU, underruns and
output level. The board must boot straight into it, stay awake, and the audio suites must still show 0 underruns while
it runs. Two stacks were open: an X11 fullscreen window under lightdm autologin, or KMS/DRM straight to the connector
with no X.

There is no engine daemon yet (yuzvpi87): the firmware runs inside HeadlessTests, started by hand or by the suites.
Whatever is on the screen at boot has to be there before any engine is.

## Decision

**Stack (Eric): an X11 fullscreen kiosk under the existing lightdm and Xorg,** with autologin, and X's screen saver and
DPMS off. The desktop stays reachable: Escape or Q quits the kiosk.

**Frames and figures reach the kiosk through shared memory, not in the engine's process.** The display seam
(`DisplayOut`, `display_out.h`) has two adapters on the surface runner's thread: the Push 2's display (`DisplayWriter`)
and the HDMI mirror's publisher (`hdmi::MirrorPublisher`), which writes each frame's pixels, the sound card's underruns
and recent peak, the engine's PID and a heartbeat into `/dev/shm/deluq-hdmi-mirror` (since version 2,
`/dev/shm/deluq-hdmi-mirror-2`), under a sequence lock: one writer
that never waits, readers that retry. The kiosk (`HdmiKiosk`, `hdmi_kiosk.cpp`) is a process of its own started by the
desktop session; it maps the file read-mostly, computes the CPU figures from `/proc`, and says "ENGINE NOT RUNNING"
when the heartbeat is over 2 s old or there is no file.
Amended 2026-12-17 (3m7kc3yg): the Push 2's display is no longer an adapter here. The Push screen (`push_screen.h`)
draws and sends its own frames on its own thread; the mirror's publisher gets the same frame bytes as before, on the
surface runner's thread.

**The engine publishes only when asked** (`HEADLESS_HDMI_MIRROR=1`), as the Push 2's display is (`HEADLESS_PUSH2_DISPLAY=1`).
Amended 2026-12-13 (Eric, ADR 0008): the headless session publishes by default; `HEADLESS_HDMI_MIRROR=0` turns it off.

**The audio threads are untouched but for one meter.** The firmware's audio routine is not changed. The ALSA player
thread (the codec's stand-in) adds each period's peak and each underrun to a `host_audio::LevelMeter`: relaxed atomics,
no waiting. Nothing the kiosk does can block either thread: the publisher runs on the surface runner's thread
(SCHED_OTHER) and never waits for the kiosk.

**The board's configuration is scripted and reversible** (`hdmi-kiosk.sh install|remove|status`, board side
`hdmi-kiosk-board.sh`): a lightdm drop-in for autologin and `X -s 0 -dpms`, an autostart entry that turns blanking off
and runs the kiosk (restarting it if it fails), and per-user autostart overrides that keep light-locker and the Arduino
App Lab window (which opened over the kiosk and took the keyboard) from starting. The session also turns xfwm4's
compositing off (Eric, 2026-12-12: it cost a quarter of a core at 30 fps, copying the fullscreen kiosk again), noting
what it was so remove can put it back. Every file it writes carries a marker; remove deletes only those.

## Consequences

- The kiosk never opens the Push 2, the sound card or the board lock, so the suites run as before while it shows; a
  run with the mirror off leaves it saying "ENGINE NOT RUNNING".
- A crash in the kiosk can't take the engine down, and the engine needs no X library. The kiosk needs Xlib:
  libx11-dev:armhf in the cross image, libx11-6:armhf on the board.
- What the kiosk draws is pure code tested in SurfaceTests (layout, scaler, font, status line, shared memory); the X11
  window and the mapping are checked on the board.
- The status line draws in a built-in 5x7 font: the board's X server has only its built-in fonts.
- Stage 2 (bypuh0jq, a dashboard) can add figures to the shared memory without touching the engine's threads, and a
  future engine daemon publishes the same way.
- Measured on the board (300 s HeadlessPlayback, kiosk running each time): mirror off, 0 underruns, audio routine
  4.9 % of real time, worst call 326 us; mirror on, 0 underruns, 5.3 %, 522 us, the kiosk redrawing 5.9 times a
  second (Xorg 1.4 %, kiosk 0.5 % of a core). With the kiosk sending the whole 1920x320 frame 30 times a second
  (HDMI_KIOSK_STRESS=1) there were still 0 underruns, but the audio routine rose to 11.3 % and its worst call to
  3.3 ms, with Xorg at 45 % and xfwm4 (compositing) at 24 % of a core: a busy picture costs the engine through the
  shared memory bus and cores. Redraw only what changes; stage 3's editor view must keep that in mind.
- KMS/DRM would have saved X's CPU and the desktop's start-up, but would take the connector from the desktop. It
  stays an option if X costs too much.

## Amendment, 2026-12-17: the dashboard (stage 2, Dex bypuh0jq)

- **Beside the mirror, not a page of its own.** The HDMI screen has no input device, so a second page would need a
  switch somewhere else. On 1920x1080 the mirror at full size (1920x320) leaves 750 lines free: it moves from the middle
  to the top, and the dashboard (`hdmi_dashboard.h`) takes the rest in place of the status line. A screen with less than
  a quarter of its width free under the mirror keeps stage 1's layout. The kiosk's redraw rate is no longer on the
  screen; the engine's run still reports it from the shared memory.
- **Shared memory version 2,** in the magic and in the file's name (`deluq-hdmi-mirror-2`). A kiosk and an engine of
  different versions never map each other's file, so the kiosk says ENGINE NOT RUNNING. A new name and not the old file
  resized: shrinking a file another process has mapped can kill that process (SIGBUS).
- **The engine's state comes from a task on the firmware's scheduler** (`engine_status.h`), ten times a second at the
  lowest priority, on the firmware's own thread, so no other thread reads the song. That thread renders the audio too:
  the task allocates nothing, takes no lock and copies a bounded amount, under a sequence lock. `currentSong` is null
  while an old song is torn down and is otherwise a whole song (a loading one is `preLoadedSong` until it is complete),
  and the task doesn't run while another task waits on the card.
- **The meters are engine patch 0007's** (`output_meters.h`), turned on by the headless session only when it publishes to
  the kiosk. They cost a copy of the mix and a pass over it per track and render: about 1 us a track on the devvm, not
  yet measured on the board. Their peaks start again when read, so they have one reader; the Push 2's Mix view will have
  to share it.
- **Ranked to be read across a room.** The play position is the largest figure. Red fills a tile only for what just went
  wrong, an underrun (held 30 s) or a clipped output (10 s), so an old underrun count doesn't hide a new one. A count
  lower than the last is another run of the engine; the kiosk's first count is taken as old.
- **A missing engine is not a fault for 20 s.** The service restarts it every 300 s, and at boot the kiosk may be up
  first: ENGINE STARTING, then ENGINE NOT RUNNING in red. The mirror is cleared meanwhile, so a dead engine's last
  picture doesn't look alive.
- **Redraws stay small.** Only the text that changed and the part of each meter that moved are sent, ten times a second
  at most for the meters. Their cost to the engine on the board is not yet measured either.

## Amendment, 2026-12-17: the HDMI screen replaces the mirror and dashboard (Dex h7kcfnoi)

- **No permanent mirror on the board's screen (Eric, 2026-12-17; design `docs/ux/hdmi-mix-page.md`, section 13).** On
  1920x1080 the kiosk draws its own page (`hdmi_mix_page.h`): a header with the dashboard's information and a Mix page
  in track colors, up to 64 strips. The Push 2's picture shows only while the Deluge has a menu open (or a popup the
  host can't read as text), at 2x over the top of the strips; the kiosk copies its pixels only then. Other screen sizes
  keep stage 1's mirror with its status line. `hdmi_dashboard.h`'s Dashboard is gone.
- **Shared memory version 4** (`deluq-hdmi-mirror-4`, magic DQM4): `DashboardData` gains the firmware's popup
  (`popup_text::State`), read by the engine's dashboard source on the surface runner's thread and published with the
  state under the sequence lock. Nothing new on the firmware's or the audio threads.
- **Redraws stay small,** as above: the page is split into fixed units (header texts, tiles, each strip's meter rows,
  numbers and the rest, the banner, the panel) and the kiosk sends only the rectangles of units whose contents changed;
  the whole mix area only on a change of layout or message. Its cost on the board is not yet measured.

## Amended 2026-12-24: one picture for both

The Push session (`push_session.h`) draws one picture and the surface runner gives it to the Push screen and the mirror
publisher, so the display seam (`DisplayOut`, `display_out.h`) and the frames it carried are gone. The shared memory was
version 7 (`deluq-hdmi-mirror-7`) by then: each track's pan in `engine_status::Track`.
