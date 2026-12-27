# Master record: the WAV take, from the Push

The design for starting and stopping a recording of the master output to a WAV file from the Push 2, and for how the
Push and the HDMI screen show it (Dex liw2iywv, part 1: live record). It's for whoever builds the surface and screen
side on top of the engine's `master_record::Recorder` (`deluge/tests/unit/firmware/master_record.h`). **Status: a
design, not built, not tried on the Push or the board.** Section 9 lists the questions for Eric.

The pictures are made by [master_record.py](master_record.py), standard library only. It imports the Push Mix page's
and the HDMI screen's own renderers ([push_mix_page.py](push_mix_page.py), [hdmi_mix_page.py](hdmi_mix_page.py)) and
draws over them, so the glyphs, colors and layouts are theirs. It never runs their `__main__`, so their pictures are
left alone. [master_record_test.py](master_record_test.py) checks the rules below. If this text and a picture
disagree, this text is right.

![Every Push case at 2x](master-record/contact-sheet-2x.png)

## 1. What it is, and what it isn't

- **It records what goes to the audio interface:** the master, after the song's master effects, as the player hands each
  period to the card. It writes 44.1 kHz stereo 24-bit PCM (the top 24 bits of the card's 32-bit samples) into
  `$HOME/deluq-share/RECORDINGS/`, the SMB share's folder, or `DELUQ_RECORDINGS` if that is set
  (`Recorder::folderFromEnvironment()`). It writes to the board's disk, never into `card.img`, which the firmware
  has open.
- **It runs whatever the transport does.** It starts when you press the combo and stops when you press it again. It
  doesn't wait for Play and doesn't stop with the song, so reverb tails and the silence between songs are kept. Load
  another song while it runs and the loading is recorded too (silence).
- **It isn't the Deluge's resample.** Shift + Record is the Deluge's own resample (`Buttons::buttonAction()`,
  `audioRecorder.beginOutputRecording()`), and Record held + Play is its output recording. Both stay as on a Deluge
  and keep their own LED (Record blinks). Those write into the card through the firmware, put its recorder UI on
  screen, and end up as samples in the song. This one never touches the firmware's state. That makes it a "be better"
  addition (ADR 0004): additive, host-only, and no Deluge song behaves differently.
- **The word on screen is `WAV`.** The screens already show the Deluge's own record as a red disc and `RECORDING`
  (the Push Mix page's status line at x 606, the HDMI header at x 860). This recording never uses that word or a
  bare red disc, so you can always tell "the Deluge is recording notes" from "a WAV file is being written". In this
  doc, "the take" is one recording.

## 2. The combo: hold Setup, press Record

| Gesture | What it does |
|---|---|
| **Setup (CC 30) held, then Record (CC 86) pressed** | Idle: start a take. Recording: stop it and save the file. |
| Setup tapped alone (pressed and released, nothing between) | What Setup does today: it leaves the Mix page and shows the hint naming both of its combos, "Setup+Rec: WAV take" and "Setup+Browse: sync" (the share sync's combo, Dex xdxkitf0). Later it opens the Setup view (push2-ux-spec 5.9). All on **release**, not on press. |
| Record without Setup held | The Deluge's RECORD, unchanged, Shift + Record (resample) included. |
| Record held first, then Setup | The Deluge's RECORD, held (Record is already forwarded). Setup does nothing until Record is let go, then counts as Setup. No take. |
| Pedal 2 (CC 69; Record by default, spec 5.9) | Always the Deluge's RECORD, Setup held or not. It never completes the combo, so a foot can't start or stop a take. |

Why this pair:

1. **No collision.** Setup isn't a Deluge button: it isn't in `kButtons`, and the firmware never sees it.
   Record + Setup isn't a Deluge gesture, and spec 8 gives Setup no combo. The Deluge's Record gestures all hold
   Record *first* (Record + Play, Record + Session, Shift + Record), and those stay as they are. Shift is
   forwarded to the firmware (a Shift tap can latch sticky shift there), so anything with Shift would leak.
2. **Hard to hit by accident.** Setup is at the top right of the Push and Record at the bottom left, so it takes two
   hands on purpose. Nothing mid-performance holds Setup. A second press within 1.0 s of a start is ignored
   (section 3), so a double hit can't start and stop at once.
3. **Easy to stop.** The same two buttons, from any view, page or menu. The engine stopping also saves the take.
4. **The LED is free.** Setup's white LED isn't the Deluge's, so it can show the take without hiding a Deluge LED
   (section 4.2). The Record LED stays the Deluge's.

**Ownership of the presses (the rule to build).** The surface keeps one flag per press, as it does for a pad held
across a page change:

- On Setup press: `setupHeld = true; setupUsed = false`. Nothing is sent, and the Mix page stays.
- On Record press while `setupHeld`: `recordOwned = true; setupUsed = true`, then the combo event (section 3). The
  press is **not** forwarded to the firmware.
- On Record release: if `recordOwned`, swallow it and clear `recordOwned`, **even if Setup was let go first**.
  Otherwise forward it as today.
- On Setup release: `setupHeld = false`. If `!setupUsed`, do Setup's tap: leave the Mix page and show the combos'
  hint (today) or open Setup (later). Setup + Browse, the share sync's combo, also sets `setupUsed`.
- On a Push replug, clear all three, with no events. A view change clears nothing, so a swallowed Record press
  always has its release swallowed too.

## 3. The states

### 3.1 State machine

`master_record_test.py` checks the same table (`next_state()` in `master_record.py`).

| State | Event | Next | What happens |
|---|---|---|---|
| idle | combo | starting | `Recorder::start()` on the surface's thread |
| starting | start() true (`opened`) | recording | Banner `start`. Log line (engine's own) |
| starting | start() false (`open_failed`, `Stop::cantCreate`) | error | Banner `cant-create`. Error tag `cant_create`, 5 s |
| starting | engine stop (SIGTERM) | stopping | |
| starting | combo | starting | Ignored |
| recording | combo, 1.0 s or more after the start | stopping | `Recorder::stop()` |
| recording | combo, under 1.0 s after the start | recording | Ignored, and banner `too-soon` |
| recording | `status().dropped` rose (`dropped`) | recording | The lost frames are written as silence (below). The gap flag goes on until the take stops. Banner `gap`, at most once every 10 s |
| recording | `status().stopped == diskFull` (`disk_full`) | stopping | The take is saved as it is |
| recording | `status().stopped == sizeCap` (`size_cap`) | stopping | The take is saved at the WAV limit, about 4 h 30 min |
| recording | engine stop (SIGTERM, SIGINT, SIGHUP) | stopping | `stop()` inside the stop path (`host_stop.h`), before the Push goes back to Live mode |
| stopping | file finished and renamed, by the user (`saved`) | idle | Banner `stop` |
| stopping | file finished after diskFull or sizeCap (`saved_after_failure`) | error | Banner `full` or `size-cap`. Error tag `disk_full` or `size_cap`, 5 s |
| error | 5 s passed (`shown`) | idle | |
| error | combo | starting | A new take (a retry) |

- **starting** usually lasts under one Push frame, since `start()` returns once the file is open. **stopping** is
  asynchronous: the surface calls `Recorder::requestStop()`, which returns at once, and the writer drains the ring
  (`ringFrames`, at most 4 s of audio, about 1 MB), finishes and renames the file. The take shows `WAV SAVING` until
  its 10 Hz poll sees `status().recording` false, so a slow disk never holds up the surface. Neither ever runs on the
  player's thread.
- **The elapsed time** is `Recorder::status().frames / 44100`, rounded down: the frames in the file, not the wall
  clock. While the audio interface is gone the player hands nothing on, so the time stands still and the file doesn't grow.
  That is correct, and no extra state is needed.
- **The surface polls `status()`** at its 10 Hz model update (`Model::update()`). That is how `dropped`,
  `disk_full` and `size_cap` reach it.
- **Gap policy (decided: padded, and built).** The ring drops a whole period when it is full. The writer then writes
  the lost frames as silence in their place (`FrameRing` keeps where each gap was), so the file stays as long as the
  take really was, and the audio after a gap stays in time with the audio before it. That is a hole you can hear,
  not a click from a splice. The gap flag, the banner and the dropped count in the log still say where the gaps are.
- **A power cut** leaves `.<name>.part`, hidden. Its header is rewritten and the file synced (`fdatasync`) every 2 s
  (`WavFile::Options::headerEveryFrames`), so it plays up to then. The next `Recorder` made on that folder (the
  engine's next start) renames it to `<name>` with its sizes set from its length, and logs it. A finished file is
  synced before the rename and the folder after it. The share never offers half a file, because the file is renamed
  only when finished.

### 3.2 The elapsed time format

`M:SS` under an hour, then `H:MM:SS`, whole seconds rounded down: `0:00`, `0:07`, `12:34`, `59:59`, `1:00:00`,
`1:02:34`, `10:00:00`. A take is at most about `4:30:00` (sizeCap stops it: decided, and going on in a second file
is a follow-up), but the format allows 8 characters.

### 3.3 Text, exactly

At the start of a take the surface runner reads the song name from the last published engine status.
Only the firmware's thread reads the song itself. On the runner's thread, `recordingName()` makes
`<SONG>-YYYYMMDD-HHMMSS.WAV` in local time, for example `NIGHT BUS-20261221-213405.WAV`. It trims whitespace
and periods at both ends, uppercases the name and keeps up to 12 characters. Each character outside printable
ASCII or forbidden in a FAT or Windows file name becomes `_`. An empty or unavailable name gives `DELUQ`.

For a local year before 2026 the take starts without waiting for the clock, as `<SONG>-UNDATED-<seconds since boot>.WAV`.
For either form, a WAV or its hidden part file takes the name. Try `-2`, `-3` and so on before `.WAV` until one is free.

Below, `<NAME>` is the name without `.WAV` and `<T>` is the elapsed time. A long name with a counter can take a
banner past the Push's 52 characters (push-mix-page.md section 7). A colon never follows `<T>` directly because
`12:34:` reads as part of the time.

| Key | Banner on the Push | Shown for |
|---|---|---|
| start | `WAV STARTED: <NAME>.WAV` | 1.5 s |
| stop | `WAV SAVED: <NAME>.WAV <T>` | 3 s |
| cant-create | `WAV FAILED: CAN'T MAKE THE FILE` | 4 s |
| full | `DISK FULL OR WRITE ERROR: WAV SAVED <T>` | 4 s |
| size-cap | `4 GB WAV LIMIT: WAV SAVED <T>` | 4 s |
| gap | `DISK TOO SLOW: WAV GAP AT <T>` | 4 s |
| too-soon | `WAV JUST STARTED: PRESS AGAIN TO STOP` | 1.5 s |

Error tags, by why the take failed (`ERROR_TAGS` in `master_record.py`). Every one starts with `WAV`:

| Kind | Cause | Push tag (11 characters at most) | HDMI line 1 |
|---|---|---|---|
| `cant_create` | `Stop::cantCreate`: the folder or the file couldn't be made | `WAV FAILED` | `WAV FAILED` |
| `disk_full` | `Stop::diskFull`: ENOSPC or another write error | `WAV FULL` | `WAV DISK FULL` |
| `size_cap` | `Stop::sizeCap`: the WAV format's 4 GB | `WAV LIMIT` | `WAV 4 GB LIMIT` |

The banner is the surface's own message banner (push2-ux-spec 4.1): y 44-71, full width, a 2 px white frame, black
inside, the text at 3x, white, centered. It covers the middle of the OLED image or the Mix page's peaks while it
shows. A Deluge popup that arrives during a banner replaces it.

Log lines: the engine's `Recorder` already logs each file's name, length and dropped count when it stops. The
surface adds one line per event: `master record: start`, `master record: stop`, `master record: refused (too soon)`,
`master record: gap, N frames dropped`.

## 4. The Push

### 4.1 The WAV tag on the display

One tag, at the **top left, x 0-151, y 0-19**, in every Push page. It is drawn last, over everything but a banner.

| State | Box | Text |
|---|---|---|
| idle | none | none |
| starting | 2 px DIM outline | `WAV` 2x DIM at (8, 3), `0:00` 2x DIM at (50, 3) |
| recording | 2 px RED outline | `WAV` 2x RED at (8, 3), the elapsed time 2x WHITE at (50, 3) |
| recording, gap | AMBER fill | `GAP` and the elapsed time, 2x BLACK, same places (`GAP 10:00:00` ends at x 150) |
| stopping | 2 px DIM outline | `WAV SAVING` 2x DIM at (8, 3), 118 px |
| error (5 s) | RED fill | The Push tag of section 3.3 (`WAV FAILED`, `WAV FULL`, `WAV LIMIT`), 2x BLACK at (8, 3) |

- **Box geometry:** x 0, y 0, 152 x 20, the height of the Mix page's readouts. The widest time, `10:00:00`, is 94 px
  and ends at x 144.
- **Colors** are the Push page's, RGB565: RED 0xFACA (6.8:1 on black), WHITE 0xFFFF, DIM 0x8C71, AMBER 0xFD00
  (black text on it 10.4:1), BLACK 0x0000. A fill means something is wrong, as on the Mix page: a working take is
  an outline, a damaged one amber, a failed one red. The word is always there, so color is never the only sign.
- **Nothing blinks on the display.** The time changes once a second, which costs one Push frame a second
  (ADR 0007). The blink is on the LED (4.2).
- **OLED view** (the Deluge's OLED at 3x, x 288-671, y 8-151): the tag sits in the black to its left and covers
  nothing ([push-oled-recording](master-record/push-oled-recording.png)).
- **Mix page:** since the upper strip has keys (push-mix-page.md section 14) the tag covers the VOLUME key and the
  first 32 px of the PAN key, but not its word. Nothing moves ([push-mix-recording](master-record/push-mix-recording.png),
  [push-mix-long](master-record/push-mix-long.png)). What the encoders turn is still told by the PAN key, filled or not,
  by the lights of the buttons over the keys, and by the numbers (`40` or `R12`). The transport's place, x 600-839, was
  the other choice: it would have hidden the position and the tempo, which nothing else on the Push shows.

### 4.2 The Setup LED (CC 30, white)

Values per push2-mapping.md: 127 full, 16 dim (`kLedDim`), 0 off. Blinks are timed by the host and sent as CC
values, as the Deluge's blinks are, so they don't rely on the Push's clock-synced LED animations. `setup_led()` in
`master_record.py` is the rule.

| State | LED |
|---|---|
| idle | 0 (or 127 while the Setup view is open, later) |
| starting, stopping | 16, steady. Only for those moments: when they end the LED goes to the next state's value, and idle is always 0, never 16 |
| recording | 127 for 500 ms, 16 for 500 ms: a 1 Hz pulse that never goes dark, so it never reads as "off" |
| recording, gap | 127 for 250 ms, 0 for 250 ms: 2 Hz, on and off |
| error (5 s) | 127 for 125 ms, 0 for 125 ms: 4 Hz |

**The Record LED (CC 86) is untouched:** it is the Deluge's RECORD LED (red 127, or blinking for resample and
arrangement recording).

## 5. The HDMI screen

On the 1920 x 1080 Mix screen (hdmi-mix-page.md), the header's left column gives way while a take is under way or
just failed. The song name stays at (24, 16). The two scale-4 lines under it (`SESSION - 8 TRACKS` at y 76 and
`SELECTED ...` at y 116) are cleared (x 16-611, y 62-158) and replaced:

| State | Line 1, y 67, scale 6 | Line 2, y 122, scale 4 | Rule at y 160 (2 px) |
|---|---|---|---|
| idle | (the mode and SELECTED lines, as today) | | LINE |
| starting | `WAV` DIM at x 24, `0:00` DIM at x 162 | `<NAME>` TEXT | LINE |
| recording | `WAV` RED at x 24, the elapsed time WHITE at x 162 | `<NAME>` TEXT | **RED**, full width |
| recording, gap | AMBER box x 16, y 64, 588 x 50; `WAV`, time and `GAP` (x 468) BLACK on it | `<NAME>` TEXT | **AMBER** |
| stopping | `WAV SAVING` DIM (ends at x 384) | `<NAME>` TEXT | LINE |
| error (5 s) | RED box, as the gap's; the HDMI line 1 of section 3.3 (`WAV FAILED`, `WAV DISK FULL`, `WAV 4 GB LIMIT`), BLACK | `CAN'T MAKE THE FILE` or `WAV SAVED <T>`, TEXT | LINE |

- `WAV 4 GB LIMIT`, the widest line 1, ends at x 522. `<NAME>` is cut to its first 23 characters. A long song name can push the time or counter out of view. The
  widest line-1 text, `10:00:00` at x 162, ends at x 444, and `GAP` ends at x 572, both short of the bar.beat label
  at x 628. The test checks that nothing in the block passes x 604.
- Scale 6 (42 px) reads at about 2.3 m, as the song name does. The red rule under the whole header is the cue seen
  from across the room. It is a 2 px line, not a fill, so it doesn't read as an alarm.
- **What gives way, and why.** The mode line (`SESSION`/`ARRANGER`, the track count) and `SELECTED` are the least
  needed while playing a take. The selected track still shows as the framed name key, and Session or Arranger still
  shows in MUTE and CLIP OFF. Nothing else on the screen moves. (Eric may prefer otherwise: section 9.)
- Only the Push shows the banners. The HDMI block carries the same states, and its error line carries the detail.
- The other screen (a monitor that isn't 1080p, which mirrors the Push) shows the Push's tag in the mirror.

Pictures: [recording](master-record/hdmi-recording.png), [long](master-record/hdmi-long.png),
[gap](master-record/hdmi-gap.png), [saving](master-record/hdmi-saving.png),
[disk full](master-record/hdmi-disk-full.png), [can't create](master-record/hdmi-cant-create.png).

### 5.1 Data the screen needs: a SharedMirror version bump

The HDMI kiosk is another process. It reads `SharedMirror` (`hdmi_shared.h`), which needs these fields, so the
version goes up and the engine and kiosk deploy together (`./hdmi-kiosk.sh kiosk-only`, as the manual says):

| Field | Type | From |
|---|---|---|
| `recState` | `uint8_t`: 0 idle, 1 starting, 2 recording, 3 stopping, 4 error | The surface's state (section 3.1) |
| `recFrames` | `uint64_t` | `Recorder::status().frames`, or the last take's while in error |
| `recGap` | `uint8_t` | `status().dropped > 0` |
| `recError` | `uint8_t`: 0 none, 1 cantCreate, 2 diskFull, 3 sizeCap | `status().stopped` |
| `recName` | `char[32]` | The file name without `.WAV` |

The Push page reads the same state from the surface directly, with no shared memory.

## 6. Cases and pictures

| Picture | What it shows |
|---|---|
| [push-oled-start](master-record/push-oled-start.png) | The take has just started: the tag and the start banner over the OLED view |
| [push-oled-recording](master-record/push-oled-recording.png) | Recording, 12:34, OLED view |
| [push-oled-gap](master-record/push-oled-gap.png) | A gap: the amber tag and the gap banner |
| [push-oled-saving](master-record/push-oled-saving.png) | Stopping, finishing the file |
| [push-oled-saved](master-record/push-oled-saved.png) | Stopped: no tag, the saved banner |
| [push-oled-disk-full](master-record/push-oled-disk-full.png) | The disk filled: the take saved, error tag and banner |
| [push-oled-cant-create](master-record/push-oled-cant-create.png) | The file couldn't be made |
| [push-mix-recording](master-record/push-mix-recording.png) | Mix page: the tag over the VOLUME key |
| [push-mix-long](master-record/push-mix-long.png) | Mix page: a 10-hour time and a long song name, cut to 8 |
| [push-mix-gap](master-record/push-mix-gap.png) | Mix page with a gap |
| hdmi-* | Section 5 |

The OLED in the Push pictures is a stand-in (`SYNTH 12` / `LEAD`), because the mockup has no engine.

## 7. Tests (the seams)

What `master_record_test.py` checks, against literals from this doc:

1. **Elapsed format** (3.2): `0:00` up to `10:00:00`, and one frame short of a second still `0:00`.
2. **File names for an unnamed song** (3.3): `DELUQ-20261221-213405`, then `-2` and `-3`, as the engine's `recordingName()`.
3. **Every banner** is 52 characters or fewer for the unnamed song and times tested (the start banner 40), in glyphs the host
   font has, word for word as section 3.3, and none has a colon right after the time. Every error tag starts with
   `WAV`, and the Push's are 11 characters or fewer.
4. **State machine** (3.1): a whole take, the 1 s guard, ignored presses while starting and stopping, failures,
   gaps, engine stop.
5. **Setup LED** values and blink phases (4.2).
6. **Push tag bounds**: in every state the tag draws only in x 0-151, y 0-19, and never inside the OLED's place. On
   the Mix page, the word PAN keeps clear of the tag.
7. **HDMI block**: no text under scale 4, at least 4.5:1 contrast for every string on what it is drawn on, no
   MAGENTA, and nothing in the block past x 604.

For the C++ build, the same seams: the press-ownership rule (section 2) in `surface_tests.cpp` (Setup + Record
starts, Record's release swallowed after Setup lets go first, Setup tap still leaves Mix, Record alone forwarded),
the state table against a stand-in `Files` (`master_record.h` already has one for disk full), and the Push frame's
pixels in the tag box for each state.

## 8. Offline bounce from the Push: later

`scripts/bounce.sh song.XML out.wav [bars]` (liw2iywv part 2) comes first, as a CLI. A Push entry waits, for these
reasons:

- There is no native song list before stage 4 (Browse is the Deluge's own, in the OLED), so the Push can't pick
  another song to bounce.
- Bouncing the song that is playing means a second engine process on the board. Whether it can run without
  underruns in the live engine (ADR 0007) is part 2's own question.
- The Setup view, where it belongs, isn't built.

When it comes: Setup gets a **[Record]** group with lower keys **[Bounce Song]** and **[Bounce 8 Bars]**. They bounce
the song as it was last saved to `RECORDINGS/<SONG>-BOUNCE.WAV`, with a progress banner `BOUNCING 42%` and the same
WAV tag in DIM, and they refuse while a live take runs (`WAV: STOP THE TAKE FIRST`).

## 9. Decided, and still open

Decided (Orchestrator, after the Finish-Gate review, 2026-12-21): the combo is Setup held + Record; the word is
`WAV`; drops are padded with silence (section 3.1); the take stops at the 4 GB cap, and going on in a second file is
a follow-up; 24-bit PCM.

Still open for Eric:

1. **HDMI:** while a take runs, the mode line and SELECTED give way to the WAV block. Fine, or would you rather lose
   something else?
