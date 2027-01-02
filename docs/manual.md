# DeluQ user manual

DeluQ is the Synthstrom Deluge's firmware running on an Arduino UNO Q, played from an Ableton Push 2, heard through an
USB audio interface (an Audient EVO 4 so far), with a status screen on the board's HDMI output. This manual says what to plug in, what to press and
what you should see, for what is built and merged today. What is planned but not built is listed at the end, under
[Coming](#coming).

You know the Push well and the Deluge a little. The short version: **the Push 2 is the Deluge's front panel.** The
firmware underneath is a real Deluge. It thinks it has its own pads, buttons and knobs, and DeluQ plays the Push's
controls into it as if they were those. So most of what you can do is what a Deluge does, reached from Push buttons
that stand for Deluge buttons. Where a Push button stands for a Deluge button with a different name, the tables say
which.

DeluQ is an unofficial project, not affiliated with or endorsed by Synthstrom Audible, Ableton, Arduino or Audient.
Like the Deluge firmware it builds on, it is licensed under GPL-3.0. Its engine is upstream DelugeFirmware's code at a
pinned commit, plus DeluQ's small engine patches, each marked in the source; the patches are listed in
[deluge/patches/](https://github.com/ericdahl-dev/DeluQ/tree/master/deluge/patches). Every night a job checks upstream
for new commits and, when there are any, opens a pull request to move the pin, which is merged by hand after the board
tests pass.

Some features are marked "(not yet tried on the Push)" or "(not yet tried on the board)". Those pass the automated
tests on a PC but nobody has played them on the real hardware yet. If one misbehaves, that is a bug to report, not
something you did wrong.

## Contents

1. [Start-up](#start-up)
2. [The board and the engine service](#the-board-and-the-engine-service)
3. [The Push 2](#the-push-2)
4. [The HDMI screen](#the-hdmi-screen)
5. [Songs and the card](#songs-and-the-card)
6. [The Deluge's settings](#the-deluges-settings)
7. [Stereo width, master glue and limiter](#stereo-width-master-glue-and-limiter)
8. [Warble LFOs and envelopes 2 to 4](#warble-lfos-and-envelopes-2-to-4)
9. [A new synth from a list](#a-new-synth-from-a-list)
10. [The physical synth's exciters](#the-physical-synths-exciters)
11. [The complex synth's modulators](#the-complex-synths-modulators)
12. [The FM1-8P synth](#the-fm1-8p-synth)
13. [The 303 synth](#the-303-synth)
14. [The MINI synth](#the-mini-synth)
15. [The DRUM synth](#the-drum-synth)
16. [The RXL synth](#the-rxl-synth)
17. [The M24 synth](#the-m24-synth)
18. [HAZE, a texture effect](#haze-a-texture-effect)
19. [Recording what you hear to a WAV file](#recording-what-you-hear-to-a-wav-file)
20. [MIDI out](#midi-out)
21. [MIDI in](#midi-in)
22. [Bounce: a song to a WAV file](#bounce-a-song-to-a-wav-file)
23. [Known limits and quirks](#known-limits-and-quirks)
24. [Troubleshooting](#troubleshooting)
25. [Coming](#coming)
26. [Keeping this manual current](#keeping-this-manual-current)

## Start-up

### What to plug in, and in which order

1. **HDMI monitor** into the UNO Q, and switched on. Plugging it in before the board powers up is still the tried way.
   A monitor plugged in after boot, or unplugged and plugged back, should come on by itself within a few seconds
   (x2wc6nsg): the kiosk-only session turns the output on and the HDMI screen starts again at the monitor's size. That
   passes its tests but is not yet tried on the board. It reaches a board with `./hdmi-kiosk.sh kiosk-only` (which
   rewrites the session and restarts it, so the song starts afresh), not `./hdmi-kiosk.sh install`. If it stays blank,
   see [A blank HDMI screen](#a-blank-hdmi-screen).
   The scripts that reach the board (`hdmi-kiosk.sh` and the run scripts) read where it is from `BOARD=user@host` in the
   environment, or from one line in `~/.config/deluq/board` on your computer; without either they say so and stop.
2. **Your audio interface** into the board over USB. The engine plays through it. Without it the engine runs silent and
   waits for it: see [No sound card](#no-sound-card). DeluQ is tried with the Audient EVO 4; which others it plays through
   is in [Your audio interface](#your-audio-interface).
3. **Push 2** into the board over USB, with the Push's own power supply connected.
4. **Power** to the UNO Q.

Optional: a **USB MIDI interface**, such as the Blokas Midihub, into the board over USB, any time. See [MIDI out](#midi-out)
and [MIDI in](#midi-in).

The Push 2 and the audio interface can also be plugged in later, or unplugged and plugged back: the engine finds them again by
itself. See [Plugging the Push 2 in late, or back](#plugging-the-push-2-in-late-or-back) and
[No sound card](#no-sound-card).

### What you should see

Measured on the board (PR #20): the engine is running about 15 s after power-up, and the HDMI screen shows DeluQ about
25 s after power-up.

- **The start screen,** on the Push and the HDMI screen: DELUQ, the build (the commit it was made from), and that it is
  the Deluge firmware, modified, with RXL's modified drum voices ([The RXL synth](#the-rxl-synth) says where they come
  from). It stays at least 3 seconds, until the song is up, and is gone at any press on the Push, which does what it always does.
  A monitor that isn't 1920 x 1080 shows what the Push shows, and at power-up may come too late for it. (Passes the
  surface's tests; not yet seen on the Push or the board.)
- **HDMI screen:** the start screen, with ENGINE STARTING while the engine does, then the song, the transport and the engine's health along the top, and a
  meter strip for each track under it. See [The HDMI screen](#the-hdmi-screen).
- **Push 2:** every pad and button goes dark for a moment, then the pads and buttons light in the Deluge's colors, and
  the display shows the Deluge's OLED screen, scaled up, in the middle of the Push's display,
  with the selected track on its left and the names of the buttons under it.
- **Sound:** the card's song starts playing by itself, through your audio interface.

The board boots straight into DeluQ: there is no desktop, no login and no keyboard needed.

## The board and the engine service

The engine is a system service on the board, `deluq-engine.service`. It starts at boot and plays the card's song with
the Push 2 as its surface and the HDMI screen showing what it does.

### It plays until it is stopped

The service runs the engine's own program, `deluq`, which **plays until the service is stopped**. Tried on the board
(2026-12-17): the start-up song played through the EVO 4 with the pads lit, and over 300 s the engine did not restart
(the service's restart count stayed 0). Until this change the engine restarted every 300 s. Nothing restarts by itself
any more:

- The song you are working on stays loaded, with your unsaved changes, for as long as the board is on and the service
  runs. Save as on a Deluge to keep them past that.
- Once the screen says a song is saved, it is on the board's disk, and pulling the plug doesn't take it back. If the
  power goes while you save over an old song, you have the old one or the new one, whole. A file `TEMP0000` may then be
  left in `SONGS`, empty or with the old song in it: delete it if you like. The same holds for a kit, a synth or a kit
  row saved over an old preset, and for a file copied from the shared folder over the card's; and if the card is full or
  the save fails, the old one is as it was. If the card can't check for the old song or preset, you see `SD card error`
  and the save stops before it writes anything (not yet tried on the board). A preset or song saved under a new name
  is there once it says it is saved. A recording under way, a resample or an audio clip's, is saved every 5 seconds,
  so a power cut costs at most about its last 5: what is there plays. A
  resample is then in `SAMPLES/RESAMPLE` as always. One that is the same on both sides is made mono once it is over, as on
  the Deluge: if the power goes during that, you have the stereo one or the mono one, whole. The mono one is written beside the stereo
  one first, so on a card with no room for both it stays stereo. It also stays as it was recorded if the sample browser or a
  kit has it before it is finished. If the card fills up during a recording, the screen shows a card error: an audio clip plays what was
  written, in time, and is silent for the rest of it. One the card gives no file at all plays from memory until you load another song,
  and each save says that the song lacks it. If memory runs out the recording ends, and the screen says "Insufficient RAM".
  Only one audio track at a time can record the same track: a second one is told "Track is already being recorded", and the first goes
  on. In the arranger nothing is left of the second one, so it can record there as soon as the first no longer does.
  An audio clip's recording is in `SAMPLES/CLIPS/TEMP` until its song
  is saved, a folder the sample browser doesn't open, so take it from there with a computer. No later recording is written
  over it, after a restart or in another song either. If it can't be moved as the song is saved, because another file has its
  name, say, the screen says "Song saved, but error moving temp files": the recording stays in that folder, and the song plays
  it from there, so don't delete that one (the shared folder doesn't get it). Otherwise the takes of songs you never saved add up there, on the card's
  room, until you delete them with a computer. If the power goes just as
  the save moves a recording out of there, the next start finishes the move. (Tested
  on a PC with every moment the power could go; not yet tried on the board.)
- The Push 2 stays set up. It goes dark when the service stops: the Push is left in Live mode, and with no Ableton
  Live connected it has nothing to show. It does not return to a stock Ableton screen; its factory colors are put back
  for the next program that uses it ([The Push's own colors](#the-pushs-own-colors)). Starting the service again lights
  it up (tried on the board).
  A Push whose display has become very slow doesn't hold the stop up any more: after 0.15 s, and a second more at most
  for what is on its way, it is left with its last picture unfinished, and the log says `Push 2 display: stop cut short`
  (tested on a PC, not yet tried on the board).
- Stopping the song with Play is just that: the engine runs on, stopped, until you press Play again (tried on the
  board: Play stopped the song, and Play again started it, with the engine still running).

The engine starts afresh (the card's song loaded again, unsaved changes gone) only when the board boots, when the
service is restarted, or when the engine crashes; the service then starts it again 5 s later.

Every 300 s the engine writes one status line to its log, for example
`engine up 300 s: song playing, 0 underruns (0 new), worst audio call 312 us, audio load 5.0 %; engine late 0 (0 new),
late periods 0 (0 new), fewest queued 96, near misses 0, direness max 0, culls 0 (0 new: 0 hard, 0 soft, 0 under
min), voices culled 0; longest gap between audio calls 230 us (12 us on CPU); output latency 6.1 ms (7.0 at most),
sound card clock +12.3 ppm; card buffer 128 frames, longest wait 0.98 ms (0 over 1.45 ms, 0 over 2.18), at least 205 frames
left`. See
[Troubleshooting](#troubleshooting) for how to read the log, and [The board's tuning](#the-boards-tuning) for what the
figures read on the board with the start-up song.

The underruns count only the sound card running dry. The figures after them say whether the engine itself ran late,
which you hear as a click or a gap all the same:

- **engine late**: the engine's own count of renders that started after the sound card had played everything the
  render before had queued. The Deluge's settings menu shows the same count under render headroom, from when the menu
  last reset it; DeluQ's keeps counting from the engine's start.
- **output latency**: how long after the engine has rendered it a sound leaves DeluQ for the sound card's own electronics, on average and at
  most in these 300 s. What the interface adds after that isn't in it: no software knows it. **sound card clock**: how much faster (+)
  or slower (-) the card's crystal runs than the board's, in parts per million. Tens are normal, and nothing to act on (thousands aren't, and the line then says so in words): it will be
  what keeps DeluQ in step with others on Ableton Link. It is there from about 6 s after the card starts. (Both pass the tests with a made-up
  card; not yet tried on the board.)
- **card buffer**: how near the sound card came to running dry in these 300 s: the longest it made the engine wait to hand over the next piece (0.73 ms
  is the usual), how many waits were long, and the fewest samples it still had. A long wait is the board stalling.
- **SOUND CARD: EVO4 plays 9.8 % slow: replug it**, only if it is so: the interface takes the sound at the wrong speed. See
  [The sound card plays slow or fast](#the-sound-card-plays-slow-or-fast).
- **late periods**: 32-frame periods the sound card was given before the engine had rendered them; each plays what
  that part of the buffer held 2.9 ms before. Counted by DeluQ itself, not the engine: the plainest sign of a glitch.
  The engine has until the sound card has room for the period; until Dex ea1nswib's fix for bunched periods, a period
  was taken, and counted, 0.73 ms before that, so counts from before then read higher.
- **fewest queued**: the fewest samples, of 128, waiting for the sound card when a render started, as the engine sees
  it. Under 20 is close. After the card has stalled and then taken several periods at once, the engine is shown them
  half a period apart, so for up to 1.1 ms this reads up to 96 too high; the late periods don't. **near misses**:
  renders that started with fewer than 16 waiting.
- **direness max**: the highest the engine's CPU direness reached in these 300 s, 0 to 14. Above 0 the engine is
  making oscillators and filters cheaper because it is short of time.
- **culls**: times the engine cut voices to keep up, by how: hard (a voice or more at once, one for each 16 samples
  it is short), soft (one, with a fast release), under min (one, with 7 or fewer playing). **voices culled**: the
  voices those culls went after. The sound card on the board stalls for 2 to 3 ms about every 306 s, then takes three
  or four periods at once; the engine used to take that for overload and cut a voice. It should no longer (not yet
  tried on the board), so a cull now means the engine really was short of time.
- **longest gap between audio calls**: in these 300 s, the longest time between the end of one call of the engine's
  audio routine and the start of the next. Nothing is rendered in a gap, so a gap near 2900 us (the 128-sample
  buffer) makes the engine late however short its calls are. In brackets, how much of the gap the engine's thread
  spent working: close to the gap, other work on the engine's thread took it (a screen update, a file, a sync step);
  well under it, the thread was held off by the board or asleep.
- **the longest a command held the engine's thread** is there once you have used the Push for something the Deluge has
  no control for. Each kind is named as it is: **volume** and **pan** (a Mix page encoder), **select** and **mute or solo** (a track, on the Mix page), **bend** (the
  touch strip in Note view), **scroll** (Page, or an arrow past the edge), **Shift used**, **hosted control**, **hosted reset**, **touch**,
  **quantize**, **browse**, **load answer**, **delete or duplicate**, **drum key**, **song control**, **HAZE** and **Master**. Since the engine started: the longest, and
  in brackets how many and their mean. The engine renders nothing meanwhile, so these are part of the longest gap. **a
  run** is all the commands done in one go. Not yet tried on the board.
- **integer divisions by zero** is there only if there were any. The engine's code makes some, for example for silence
  in a time-stretched sample. A Deluge plays on, and so does DeluQ. The count and the place of the first are for
  finding the slip in the code; you needn't do anything.

engine late, late periods and culls have the 300 s period's new ones in brackets (the culls' new ones by how); fewest
queued, near misses and voices culled run from the engine's start. All of them should stay at 0 (fewest queued well
above 20) in normal playing. When the service stops, its last lines give the whole run's figures, with each kind of
cull.

The first time since its start that the engine plays a late period, the log has one more line, after the next status
line (or at the stop): `first late moment: 0.912 s after the start, 0.840 s after the sound card opened, 0.733 s after the
song started: an audio call of 3426 us, 180 us after the one before it, 410 us of the two on the CPU; the sound card took
160 frames meanwhile; 5 late periods; in the 9.8 ms up to its end 12 page faults (1 from storage), preempted 2 times; song
playing, 7 voices, share sync running` (made-up figures; not yet seen on the board). The audio call is the longest one of
the last few milliseconds, the likely cause. Nearly all its time on the CPU means the engine had too much to do; little of
it, that the board held the engine up. The sound card takes about 44 frames a millisecond; many more, and it asked for
them in a bunch. The end of the line says what was going on: the share sync, a song loading, the card in use. Later late
moments aren't described, only counted in the status lines.

### If the engine freezes with an error

Not yet tried on the board. When the Deluge's firmware finds something wrong inside itself, it freezes and shows an
error code (such as E123). DeluQ does what a Deluge does, so you can save your song:

(FROZEN or HAZE FROZEN in a white box is not this: that is [FREEZE](#freeze), and Convert ends it.)

1. The sound fades out and stays silent. (A Deluge buzzes, repeating the last instant.) Nothing plays, and the pads and
   the other buttons do nothing.
2. The Push display shows `Error:` with the code, then "Press select knob to attempt resume. Then save to new file."
   The select knob is the Push's **Master** button. The Mix page and the HDMI screen show it as a banner:
   `E123: PRESS MASTER, SAVE TO NEW FILE`.
3. Press **Master**. The engine carries on from where it stopped, the song too if it was playing, and a popup says
   "Operation resumed. Save to new file then reboot."
4. Save the song under a **new name**, in case the error damaged it, then restart the engine or the board.

It waits as long as you like, also with the Push unplugged: plug it in and press Master. It can freeze again after
that; do the same. The code is in the engine's log too (`firmware froze with error E123`). If the engine is stopped or
the board shut down while frozen, it stops as usual, and unsaved changes are lost. While it is frozen, a note held on a
MIDI device you play from DeluQ keeps sounding.

For a developer: `HEADLESS_FREEZE_AFTER=20` in the engine service's environment freezes the engine once, with the
error TEST, 20 s after it has started.

### The board's tuning

The engine's service comes with a second one, `deluq-tuning.service`, which sets the board up for real-time sound
before the engine starts: every core's clock is held at its top speed, 2016 MHz (the cpufreq governor `performance`
in place of the board's own `schedutil`). With `schedutil` the clock changed hundreds of times a second, between
1305 and 2016 MHz, and the engine's renders and wake-ups paid for each change. `./hdmi-kiosk.sh kiosk-only`
installs it with the engine; `./hdmi-kiosk.sh desktop` and `remove` stop it, which puts `schedutil` back. The board
runs a little warmer (about 50 °C at the CPU with the song playing, tried on the board).

A third service, `deluq-wifi-core.service`, keeps the Wi-Fi out of the engine's way. While the board takes in a big file, its
Wi-Fi driver holds a processor core for up to 5 ms at a time, and the engine waited for it: a big copy into the shared folder
while a song played made the sound late. The driver's work now stays on one core and the engine on the other three. Copies
are as fast as before. It starts and stops with the engine. (Tried on the board as installed,
2026-12-25: 640 MB copied in 27 s while the song played, with nothing late and nothing culled. Not yet tried: a start of the
board with it, and a reload of the Wi-Fi driver.)

- To see it: `ssh arduino@<board> sh ~/deluq-kiosk/board-tuning.sh status` (`policy0: performance at 2016000 kHz`, `Wi-Fi's
  receive thread (994): on core 3`),
  or `./hdmi-kiosk.sh status`.
- To undo it until the next boot, without stopping the sound: `ssh arduino@<board> sudo systemctl stop
  deluq-tuning`. `sudo systemctl start deluq-tuning` sets it again.
- What the Wi-Fi's service does: `ssh arduino@<board> journalctl -u deluq-wifi-core`. To stop it until the engine's next start:
  `sudo systemctl stop deluq-wifi-core`.

The figures, with the start-up song (DEMO.XML: a TR-909 kit, four synths and a delay), each over 300 s on the board,
are in `docs/benchmarks/board-tuning.md`. In short:

- **What the tuning did (2026-12-22):** over 30 minutes with it, the engine was never late by its own count, played 1 late
  period and culled 5 times; without it, in 20 minutes, it was late 2 times, played 12 late periods and culled 8 times.
  Its audio load went from about 27 % to 20.5 %, its worst call from 1.2-2.2 ms to 1.0-1.5 ms.
- **The engine since (2026-12-24):** 35 minutes with nothing late, no underruns and nothing culled, which is the aim. Its
  audio load was 19.0 %, its worst call 1.1 ms. That is one run of the start-up song.
- **As the song starts,** two ordinary starts that day were as clean. A start whose [share sync](#the-shared-folder-on-your-network)
  copies many files could still cull then: one with 41 files culled 3 times. That is cured (2026-12-27): a start that copied
  153 files had no culls and nothing late.

### How the engine renders

Two things differ from the newest Deluge firmware, both on by themselves:

- **A note sounds as soon as it starts.** The newest firmware lets each note wait for the next stretch of sound, up to 3 ms.
- **The engine works in stretches that fit the sound card,** 64 samples each, instead of long and very short ones in turns.
  That takes less of the processor for the same sound.

On the board, with the start-up song for 25 minutes each way (2026-12-24): the audio load went from 18.9 % to 14.5 %, with no
late sound either way. A note played on the pads in Note view is heard 0.6 ms sooner: 9.1 ms after the Push 2 sends it instead
of 9.7, on average over 3000 pretend hits each way. Nobody has compared the two by ear.

For a developer: `DELUQ_CARD_FRAMES=96` in the engine service's environment asks for a shorter sound card buffer, for a test only: on the board
the EVO 4 then took a tenth of its frames too few ([the card's buffer](benchmarks/card-buffer.md)). The engine notices within half a
minute and goes back to 128 by itself (tested with a pretend card, not yet on the board). `DELUQ_NOTES_AT_ONCE=0` and `DELUQ_WHOLE_PERIODS=0` in the engine service's environment turn them off, each by
itself. The figures: `docs/benchmarks/note-starts.md` and `docs/benchmarks/render-lengths.md`. `DELUQ_LOCK_MEMORY=touched` there keeps every page
of the engine's memory in memory once it is used, and `DELUQ_LOCK_MEMORY=1` reads all of it in ahead as well; off unless set, and not yet tried on the board.
`DELUQ_CARD_READS=1` there has each status line say how long the card took over the pieces of samples it read since the line before:
`; 412 card reads, mean 0.31 ms, longest 4.20 ms (12 up to 0.1 ms, 399 up to 0.5, 1 up to 5), 2 waited for`. Each count in the brackets
leaves out those before it. **waited for** counts the reads whose end the engine stood waiting for: a piece wanted at once, as when a clip's
view opens, while the sound goes on, or one given up while it was read, while no sound is rendered. Loading and saving files, which
wait for the card too, aren't in it. A piece that the board still has in its memory counts as a read, a very short one. Off unless set, and not yet tried on
the board.

When a developer runs tests on the board, the service is stopped for them and started again when they finish: the
engine starts afresh then, and the HDMI screen shows ENGINE STARTING or ENGINE NOT RUNNING meanwhile.

### Only DeluQ: what is turned off on the board

Things the board did by itself stalled the sound, so they are turned off. The Wi-Fi tie and the timers were done by hand on
the board on 2026-12-24. The commands here (`./hdmi-kiosk.sh setup ...`, from the development machine) are **not yet tried on the
board**: they pass their tests on a PC.

| What is off | Why | To turn it back on |
|---|---|---|
| The Wi-Fi's search for other access points, about every 5 minutes: the board is tied to the access point it is on (the network profile `deluq-tied`) | Each search stalled the board for 2 to 3 ms | `./hdmi-kiosk.sh setup wifi undo` (the Wi-Fi drops for a moment) |
| Wi-Fi power saving, if it was on | The Wi-Fi sleeping and waking | `./hdmi-kiosk.sh setup powersave undo` |
| Updates and upkeep by themselves: `apt-daily`, `apt-daily-upgrade`, `fwupd-refresh`, `man-db` | They take the processor and the disk at any time | `./hdmi-kiosk.sh setup timers undo` (what was missed may start at once) |

- **To see it:** `./hdmi-kiosk.sh setup status`.
- **To turn it all off** (a new board, or after an undo): `./hdmi-kiosk.sh setup all`, then within 5 minutes
  `./hdmi-kiosk.sh setup wifi confirm`. Without the confirm the Wi-Fi goes back to how it was by itself, so a mistake can't lock you
  out. The Wi-Fi drops for a moment: expect a click or two if a song plays.
- **To update the board**, now that it doesn't by itself: `./hdmi-kiosk.sh setup update`, when you aren't playing. It says what it
  will do first, and at the end if a restart is needed. The kernel, the boot loader and firmware stay as they are unless you add
  `--with-kernel`; only do that when you can reach the board, in case it doesn't start again.
- **If you replace the router** with the same network name and password, the board should connect to it by itself, with the
  searches back. Then run `setup wifi tie` and `setup wifi confirm`. With another name or password the board can't connect:
  it needs a cable, or a screen and keyboard.

Docker and Arduino's own services stay on. A new board from a fresh flash, step by step: `docs/board-setup.md`.

### Your audio interface

DeluQ plays through any class-compliant USB audio interface that runs at 44.1 or 48 kHz. **All but the EVO 4 is tried only with
pretend cards in the tests, with no real interface yet.** It finds the interface by itself, by what it can do.

- **The mix comes out of outputs 1 and 2.** On a mixer such as the Behringer XR18 that is USB channels 1 and 2. An
  interface with more than four outputs also plays each track on a pair of its own: see
  [Tracks on outputs of their own](#tracks-on-outputs-of-their-own).
- **Two interfaces plugged in:** the one with the most outputs plays. The one that plays is never left for another: it
  changes when you unplug it, or when the engine restarts.
- **44.1 or 48 kHz, as the interface is set.** The engine makes its sound at 44.1. For an interface at 48, as an XR18 comes, DeluQ converts it, the
  mix and the tracks' pairs alike. You have nothing to set. It is heard about 1.6 ms later than at 44.1. What the conversion does to the
  sound: level to 0.02 dB up to 20 kHz, and what it adds is 98 dB under the sound or less. An interface that can do 44.1 gets the sound as it is.
- **If you'd rather have no conversion,** set the interface to 44.1 kHz. On an XR18: X AIR Edit, under Setup, Audio/MIDI, Clock Rate. Then
  unplug it and plug it back in.
- **An interface that takes 44.1 kHz and goes on at 48** plays too fast and too high for a second or two; DeluQ then hears it, and opens it again at 48.
- **At 88.2 or 96 kHz** there is no sound. The HDMI screen says `XR18 AT 96 KHZ: SET 44.1 OR 48` over the track strips, and the log says the same.
- **An interface that can't take sound in blocks of 32 samples** plays in longer ones, and is heard later. Simple USB sound dongles are often like that: in
  blocks of 64, about 3 ms later. The engine has nearly as much time for its work as with any other (15/16). One whose shortest block is over 1024 isn't used; the log says so.
- DeluQ never touches an interface's own volume or mixer settings. It never plays to the HDMI monitor or the board's own
  sound chip.
- To force one interface, set `HEADLESS_AUDIO=hw:EVO4` (or another card's name from `/proc/asound/cards`) in the engine
  service, in place of `auto`.
- **To see what it does with yours,** the log's line as it opens: `host_audio: hw:XR18 at 48000 Hz, DMA period 32 frames, card buffer 160 frames, TX ring
  128 frames, 18 channels of S32_LE, converted from 44100 Hz`.

A board gets this with `./hdmi-kiosk.sh kiosk-only`, which writes `auto` into the engine service. Until then it plays only
through `hw:EVO4`.

### Tracks on outputs of their own

With an interface of more than four outputs, each track also plays on its own stereo pair, by itself and with nothing to
set. **Tried only in the tests, with no real interface yet.** With the EVO 4, or any interface of two or four outputs,
nothing is different.

- **Which track is where:** outputs 1 and 2 are the whole song, as always. Then come the synths, kits and audio tracks in
  the order of the Session grid, left to right: the first on 3 and 4, the second on 5 and 6, and so on. MIDI and CV tracks
  make no sound of their own and take no pair. A track that is only in the arrangement, and not in the grid, takes one
  too. The Push and the HDMI screen don't show the pairs yet: the engine now tells them each track's outputs (`3/4`), and
  the screens that draw it are still to come.
- **Nothing of this is kept in the song.** A song saved here is the same file as before, and plays the same on a Deluge,
  on an interface of two outputs and on one of eighteen: the outputs are given anew each time it is loaded, by the rule
  above, in the grid's order. So a track added in the middle of the grid, which took the first free pair while you
  played, moves the tracks to its right by one pair when the song is next loaded.
- **A track keeps its outputs** until you load another song. A new track takes the first free pair and moves none of the
  others, and neither does moving a track in the grid. Deleting a track leaves its pair free for the next new one.
- **There are eight pairs at most:** the XR18 has room for the mix and eight tracks. Later tracks are in the mix only.
- **The tracks stay in the mix.** If you use the channels on the mixer, mute 1 and 2 there.
- **A pair has the track with its own effects, its volume, pan, mute and solo.** It is dry of what the song adds:
  reverb, the song's effects and volume, the compressor, the glue and the limiter. The metronome and sample previews are
  in the mix only.
- **A kit is one track.** To have a kick on a channel of its own, put it in a kit by itself.
- A track's pair is in step with the mix (to within half a sample) and about 1.4 dB quieter than the track is in the mix (with
  the song's volume where a new song has it), so a track that doesn't clip in the mix doesn't clip on its pair.
- If the engine is late, the pairs are silent for that moment (0.7 ms at a time).

### No sound card

With no audio interface plugged in, the engine runs on without sound (not yet tried on the board): the Push 2 and the HDMI
screen work, the song is loaded but stopped, and the engine tries the sound card again every 5 s. Plug one in
and the song starts playing by itself within 5 s. The same happens if it is unplugged while the song plays: the
song stands still where it was, and goes on from there when the card is back. The log says `sound card (any USB
interface) not there` (or `gone`), and `found` when it is back.
That holds too while a song you loaded waits for the playing one's loop to end: it waits until the card is back, then
starts at the loop's end. (Before, the engine didn't look for the card in that wait, and only Play got out of it. Passes
the engine's tests; not yet tried on the board.)

What the Push 2 and the HDMI screen show goes on as with a sound card: popups go away by themselves, lights blink, the pads
get their colors back after a song is loaded, and a button held is told from one tapped. (Before, all of these stood still
until a card was there.) Play pressed with no card turns the song on, but it waits at its start, silent, and plays
from there once a card is there, as before. With the song stopped, Note Repeat's repeats wait for the card too, and so does a
stem export that isn't rendered offline. (Passes the engine's tests; not yet tried on the board.)

Tried on the board: with the EVO 4's USB pulled mid-song, the Push and the HDMI screen stayed up, and when it was
plugged back in the sound came back within a few seconds. The log then read `sound card hw:EVO4 gone` and `found after
10 s`, with 2 underruns around the unplug, which is expected. Booting with no EVO 4 plugged in has not been tried.

### Plugging the Push 2 in late, or back

The engine looks for the Push 2 every second while it isn't there. Plug it in after the engine has started, or
unplug it and plug it back, and within a second or two its pads and buttons light up and its display shows the
Deluge's screen again, as at start-up. The song plays on meanwhile. Tried on the board: unplugging the Push's USB for
5 s and plugging it back brought back the pads, their colors and the screen, with the song still playing. Plugging it
in late (after the engine started with no Push) has not been tried.

While the Push is unplugged, note repeat is switched off and the pads it was repeating are released (tried on the
board: pulling the cable while holding a repeating pad stopped the repeats, with no stuck note). Everything else you
were holding when you pulled the cable is released for the firmware too: pads (at the column where you pressed them,
even if the window moved since), buttons such as Shift, and the scene and upper-row buttons. Each is released once,
as you would by letting go. This is covered by the engine's own tests; it has not yet been tried on the real Push.

### ENGINE STARTING and ENGINE NOT RUNNING

These appear on the HDMI screen when no engine is publishing to it:

| What you see | What it means |
|---|---|
| ENGINE STARTING | The engine is gone for less than 20 s: boot, or a restart. Normal. Wait. |
| ENGINE NOT RUNNING on a red band | The engine has been gone for 20 s or more. Something is wrong: see [Troubleshooting](#troubleshooting). |

### Getting back to the desktop

The board normally boots into DeluQ only. To get the UNO Q's own desktop back, with the engine service stopped and
removed:

- From the development machine (omarchy-black), in the repo: `./hdmi-kiosk.sh desktop`
- On the board itself: `sh ~/deluq-kiosk/hdmi-kiosk-board.sh desktop now`

The screen switches at once. To boot into DeluQ again: `./hdmi-kiosk.sh kiosk-only` from the development machine
(it builds and copies the engine first). `./hdmi-kiosk.sh status` shows what is set up.

In the commands below, set `<board>` to your board's address or hostname.

To stop the engine for a while without leaving DeluQ: `ssh arduino@<board> sudo systemctl stop deluq-engine`. It
starts again at the next boot, or with `sudo systemctl start deluq-engine`. A stop is clean: the Push 2 gets its own
colors back and goes back to Live mode.
A stop doesn't wait for a loaded song to start, nor for a stem export to finish: the export is canceled, as with Back.
(Passes the engine's tests; not yet tried on the board.)

When a stem export is over, the menu says "Export Done!". If the card had no room for some stems, or failed them, it says how many,
"2 of 3 failed": those are missing from the folder in `SAMPLES/EXPORTS`, or cut short. (Tested on a PC; not yet tried on the board.)

## The Push 2

The Push 2 talks to the engine on its User Port. While DeluQ runs, the Push is in User mode; when the engine stops cleanly
it is put back in Live mode with its own colors, so you can plug it into Ableton Live afterwards. DeluQ has to learn
those colors once: see [The Push's own colors](#the-pushs-own-colors).

Status on the hardware: the Push 2's display, its MIDI link and the palette have run on the board with the real Push
(PRs #21, #28, #33). Eric's own playing session with the Push (Dex 11q8sne2) is still to come, so treat every control
below as not yet signed off.

**Button lights: dim = available, bright = on.** Every Push button that does something lights dim, and bright while it
is on, held or active. A button that does nothing where you are stays dark: the unmapped ones (see
[Controls that do nothing yet](#controls-that-do-nothing-yet)), and an arrow or Page with nowhere to go. Most buttons
dim to a gray; Play dims green and Record dims red, once DeluQ's colors are loaded into the Push (gray for a moment
before that). The Deluge's own blinks now go between bright and dim instead of bright and dark. (Built and tested in
the surface's tests; not yet tried on the Push, so how dim the dim lights look is still to be judged there.)

### Views

There is one set of Push controls everywhere, because the Push stands for the Deluge's front panel and the Deluge's
own views (song, arranger, clip, keyboard) are the firmware's. You move between them as on a Deluge, with the buttons
that stand for its view buttons: **Session** (the Deluge's song button), **Clip** (clip view) and **Note** (the
Deluge's keyboard button). The Push's display shows the Deluge's OLED screen, so it tells you where you are.

Two things change with the view:

- **Note view** (the keyboard screen: a synth's keyboard, or a kit's drums layout) adds note repeat: see
  [Note view: note repeat](#note-view-note-repeat). The touch strip bends there and scrolls rows everywhere else: see
  [The touch strip](#the-touch-strip).
- What the pads, the scene buttons and the upper-row buttons mean is the Deluge view's own: see
  [The pads](#the-pads) and [The sidebar](#the-sidebar-scene-and-upper-row-buttons).

### The Push display

The display shows the Deluge's OLED screen (128 x 48 pixels), scaled up three times and centered, white on black.
Round it is what the Push's own controls do. (Checked by the surface's tests against the design's pictures; not yet
tried on the Push.)

- **Left, the selected track:** its number and name, and a bar in its color. When it makes no sound, why: MUTED, CLIP
  OFF or OTHER SOLO, and the bar is dim.
  In the song browser it also says what of the performance isn't saved (see
  [Loading a song over work that isn't saved](#loading-a-song-over-work-that-isnt-saved)).
- **Right, what the Master knob does now:** SONG VOLUME with the volume from 0 to 50, and what it would do with Shift;
  SELECT in a menu or a browser, or FOR WHAT YOU HOLD. See [The Master knob](#the-master-knob).
- **Below, the names of the eight buttons under the display:** KNOB 1, KNOB 2, SYNTH, KIT, MIDI, CV, KNOB X and
  KNOB Y. A name is filled white while its button is bright.

When the Deluge draws in the top four rows of its screen, as a popup of four lines does, the whole screen shows and the eight
names give way to it for that long. Otherwise those rows, which are black, are left out.

The HDMI screen on the board's 1920 x 1080 monitor shows this picture only while the Deluge has a menu open (see
[The HDMI screen](#the-hdmi-screen)); a monitor of another size mirrors it all the time.
Press **Mix** for the Mix page instead, or **Device** for the Device page.

### Mute and Solo

They work the same on every page and in every view, with a menu open or a pad held too. (Checked by the engine's and the
surface's tests; not yet tried on the Push.)

- **Tap Mute or Solo** to mute or solo the selected track, or take it back. A tap is pressed and let go within 0.4 s; it
  acts when you let go.
- **Hold Mute or Solo and press a button below the display** to mute or solo that button's track. While you hold it, those
  buttons are the tracks' in every view, the bright ones the tracks that sound, or with Solo the ones soloed.
- **Changed your mind?** Hold it for longer than 0.4 s and let go: nothing happens. A button below the display pressed
  meanwhile, a dark one too, also makes it no tap.
- **Shift + Mute** keeps Mute on until you press Mute again, go to another page, or another song takes over.

**The display says it.** With the OLED screen showing, the left says MUTE or SOLO, PRESS A TRACK BELOW, and what letting go
does now (`TAP: T17 SOUNDTRACK`, or `LET GO: NOTHING`), and the names below are the tracks'. On the Mix and Device pages
the selected track's name turns white for as long as letting go is a tap.

**Watch for START NOW:** a tap of Mute on a track whose clip is off starts that clip at once, in the middle of the loop.
A clip whose launch style is FILL or ONCE is the exception: while the song plays, Mute and Solo leave it off, as Shift and
its pad do. Launch it with its pad in song view. A FILL clip then plays up to the next launch, or to the next bar if
nothing else plays, and stops there (tested on a PC, not yet tried on the board).

**The lights** are for the selected track: Mute is bright amber while the track is muted or its clip off, Solo bright blue
while it is soloed. Each is bright while held, too.

A switch takes effect at once, not at the end of the loop:

- In song view a mute is the Deluge's own: it switches the track's clip off, as Shift and its status pad do, so the
  display says CLIP OFF, not MUTED, and the song saves it that way. On again, it plays from where the song is.
- With the arrangement on, the track itself is muted, and the display says MUTED (MUTE on the Mix page).
- Mute on a soloed track ends the solo and leaves the track on, as on the Deluge. Press it again to mute.
- **While a song you loaded waits for its start** they work on the song that still plays, and the lights and the HDMI
  screen show it. The new song starts when it was to, with none of it: no mute, no solo, and nothing to undo. A Mute or
  Solo pressed before it starts and let go after does nothing. Two limits: tracks that weren't sounding when you loaded
  are gone from the song that plays, so they can't be switched back on, also after a solo; and Mute leaves a track alone
  that is being recorded. (Before, both keys did nothing in that wait. Passes the engine's and the surface's tests; not
  yet tried on the Push.) The keys that pick a track, and a kit's drum keys, work on it in the wait as well, unless a menu was
  open as the wait began. (Before, they were dark. Not yet tried on the Push.)

### The Mix page

Press **Mix** (it lights bright; dim when the page is not shown) and the display shows a Push-style page of the tracks in place of the OLED screen. Press
Mix again, or any view button (Session, Clip, Note, Automate, Browse, Setup), to go back to the OLED screen;
the view button still does what it always does on the Deluge. Device goes to the Device page. Mix itself presses
nothing on the Deluge.

Tried on the real Push and the HDMI screen (2026-12-17): Mix showed the colored page on both, the track names, the
level numbers and the dimmed tracks were readable from the playing position, and pressing Mix again went back to the
Deluge screen. (Not yet tried: what drawing the page ten times a second costs the audio, measured on its own.)

**Top line, left to right:**

| Where | What it shows |
|---|---|
| VOLUME, PAN, HAZE | What the encoders set (below): the one chosen is filled white. The song's name was here before HAZE; the HDMI screen and the song's page have it. |
| AUDIO LOAD | The audio engine's share of real time. Amber from 70% (until it drops under 65%), red from 90% (until under 85%). |
| UNDER RUNS | How many times the sound card ran dry. Red for 10 s after one, then an amber number until 60 s after it. |
| OUT | The output's peak in dBFS, or -INF. CLIP, red, for 3 s after the output reached full scale. |
| Play icon, position | Play, record or stop, and bar.beat (STOP when stopped, COUNT during a count-in). |
| BPM | The tempo; EXT when following an outside clock. While HAZE is frozen, FROZEN instead ([FREEZE](#freeze)). |
| Right | Which tracks the 8 columns show, such as 9-16/24, when there are more than 8. |

**Eight columns,** one for each track, in the song view grid's left-to-right order (tracks with a clip), starting
from the song view's scroll and the Push's 8-column window, in the arranger too. The page has no scrolling of its own.

A turn of a column's encoder, its Select, Mute or Solo is for the track you saw in that column. If the columns shift
before the engine gets to it (it can wait while the card is read or written, and meanwhile a take or Browse adds a
track, or a load removes the tracks that don't sound), it is dropped: no other track is turned, selected or switched.
The page shows the columns as they are now; turn or press again. Not yet tried on the Push.

- **Top:** the track's grid number, then its volume, its pan or its send to HAZE, as a number (below). MIDI and CV tracks have neither:
  their number is followed by their kind instead (6 MIDI, 8 CV).
- **Volume:** under each encoder, the track's volume as the Deluge's own popup numbers it, 0 to 50 (a new synth starts
  at 19 to 35, by its mode: [the list of synth modes](#a-new-synth-from-a-list)). Dimmed with the track.
- **Pan:** in the volume's place while PAN is chosen, as the Deluge's own popup numbers it, 25 to either side: L13, R25,
  or C for the center, with a small bar from the center.
- **Fader mark:** a small triangle just right of the meter, pointing at it, shows where the volume knob sits on the
  meter's own dB scale, so you read it against the same ticks as the level. At the Deluge's 40 it points at the 0 dB
  tick; at 50 it is about 4 dB above it, at 25 about 8 dB below, and from 0 to 2 (the knob's lowest few steps, under
  -48 dB) it sits at the meter's bottom. Turn a track down 6 dB and its mark moves down as far as its level falls
  (from 40, to where the meter turns from green to amber). The 0 dB here is the knob at 40, not the track's level, so
  a fresh kit's mark starts lower (25, -8 dB) and a fresh audio track's lower still (19, -13 dB): their knobs really
  are turned lower. It shows the knob only, as the number does: patch cables to a synth's volume and the sidechain
  don't move it. Dimmed with the track; none for MIDI and CV. Not yet tried on the Push.
- **Meter:** what the track adds to the mix, -48 dB to +6 dB, 0 dB marked. The bar falls 20 dB a second; a line
  holds the peak for 1.5 s, and the peak's number shows above it. Over 0 dB the number turns red with a + sign, for
  3 s. MIDI and CV tracks have no meter.
- **SOLO** and **MUTE** boxes: SOLO when the track is soloed. MUTE only in the arranger; in song view a track whose
  clip is off is dimmed instead. When anything is soloed, the tracks that aren't are dimmed.
- **Bottom:** the track's name, in its own color (9 characters at most, keeping a number at the end).

In the middle of the page, NO SONG if none is loaded (after half a second, so loading a song doesn't flash it), and STARTING
before the engine has said anything.

**Popups:** a Deluge popup with text shows as a banner across the columns. A popup without text, or an open menu,
shows the OLED screen itself in the middle of the page, over columns 4 and 5.

**The encoders set the volumes.** On the Mix page the 8 encoders above the display set the volume of the track under
each one: the same volume the Deluge's volume gold knob sets, so undo takes a turn back and the song saves it. About
one turn of an encoder goes from 0 to 50. For a kit it is the kit's own volume, the one its volume gold knob sets with
affect entire on, not a drum's. With a step held in a clip on the Deluge, that clip's track takes the turn on the step,
as its gold knob would; the other tracks' volumes are set as usual. MIDI and CV tracks have no volume, so their encoders
do nothing. With
[Track Link](#encoders) on, as it is for a new track, a turn sets the volume of all the track's clips. Turning one raises no popup: the number in the strip is the value, shown at once. Leave the page (Mix
again, or a view button) and the encoders go back to their usual jobs ([Encoders](#encoders)). The master, tempo and
swing encoders work the same on the page.
Not yet tried on the Push.

**The buttons above the display choose what the encoders set:** the first VOLUME, the second PAN, the third HAZE, the
tracks' sends to [HAZE](#haze-a-texture-effect). Mix always opens with VOLUME. The pan is the one the track's pan gold knob sets. Turned onto the center it rests there a moment, about 20
degrees of the turn, so you find the center without looking; turned back it leaves at once. The other buttons are
dark and do nothing here, but for the seventh while HAZE is frozen. Not yet tried on the Push.

**The buttons below the display select the tracks:** press one and its track is the one you work on. In a clip's view, or
Note view, you see and play that track's clip at once; in song view and the arranger only the selection moves. Each button
has its track's color, the selected one bright. Dark means there is nothing to select: no track in that column, a menu or
browser is open, or you are holding a pad. Not yet tried on the Push.

**Hold Mute or Solo** and the buttons below the display mute or solo their tracks instead: see
[Mute and Solo](#mute-and-solo), which work the same everywhere.

While the page shows, these 16 buttons don't do their usual jobs (the mute column above; SYNTH, KIT, MIDI, CV and the
knob pushes below). Leave the page for those.

### The Device page

Press **Device** (it lights bright; dim when the page is not shown) and the display shows the sound of the track you
are working on, in place of the OLED screen. Press Device again to go back. Device presses nothing on the Deluge; its
old job, Affect entire, is **Shift + Device**, on the page and off it.

**Not yet tried on the Push or the board.** It passes the engine's and the surface's tests on a PC.

**An FM1-8P, 303, MINI, DRUM, RXL or M24 track** shows the synth's eight controls, one over each track encoder, each with its name, its
value as the synth has it (Hz, ms, percent) and a bar. The top line has the synth, the preset's name and the track.

| Encoder | FM1-8P | 303 | MINI | DRUM |
|---|---|---|---|---|
| 1 | CUTOFF | CUTOFF | CUTOFF | PITCH |
| 2 | RES | RES | EMPHASIS | DROP |
| 3 | ENV AMT | ENV MOD | CONTOUR | DROPTIME |
| 4 | ATTACK | DECAY | ATTACK | T DECAY |
| 5 | DECAY | ACCENT | DECAY | N FILTER |
| 6 | RELEASE | DRIVE | SUSTAIN | N DECAY |
| 7 | OSC MIX | SLIDE | GLIDE | MIX |
| 8 | CHORUS (off, I, II, fast) | WAVE (saw, square) | DRIVE | DRIVE |

DRUM's eight are in [The DRUM synth](#the-drum-synth). RXL's change their names with the kind of drum:
[The RXL synth](#the-rxl-synth).
M24's first chooses the model from a map that takes the page while you turn it, and the others go with it:
[The M24 synth](#the-m24-synth).

**The page can show the song instead of a sound: SONG**, the seventh button above the display, goes to it and back
([The song on the Device page](#the-song-on-the-device-page)). While HAZE is frozen it says FROZEN and opens HAZE's page
([FREEZE](#freeze)). Its place on the display was the BPM's, which is on the Mix page and the HDMI screen.

- **Turn an encoder** to change its control. It takes about 0.9 of a turn from one end to the other. A control with
  positions (CHORUS, WAVE) moves one position every 12 steps, and ENV AMT and OSC MIX rest at their center for a
  moment. No popup comes up: the value is over the bar.
- **A control you have never turned** plays the preset's own value: its bar is an outline. The first turn starts from
  there. Once turned, the bar is solid, and a small mark stays over the place the preset has it.
- **Undo** takes back a turn; undo of a control's first turn makes it the preset's own again. Touching another encoder
  starts a new undo step. Loading a preset can't be undone.
- **With Record on** while the song plays, a turn is recorded as automation. **With a step held** in the clip, a turn
  writes automation over that step, the page shows that step's values, and says STEP.
- **An automated control** says AUTO. Turn it with Record off and no step held, and all of its automation moves up or
  down with it, by as much as you turned; undo takes that back. While you record a turn, AUTO is an outline: your hand
  has the control until the automation takes it back. To be rid of a control's automation, put the control back with
  Delete (next).
- **Hold Delete and touch an encoder** to put its control back to the preset's own value. That also deletes the
  control's automation in this clip, and a value you set by hand. It is one undo step. Delete is lit dim when there is
  something to put back, and dark otherwise; while you hold it, turning an encoder turns nothing.
- **A control that does nothing in this sound** is dim and says why: GATE for attack, decay and release of an FM1-8P
  tone that uses its envelope as a gate, `--` for OSC MIX when both oscillators are off. Its encoder writes nothing.
- **Touching an encoder** inverts its control's name, so you see which column your hand is on.
- On these tracks encoders 1, 2, 7 and 8 are controls too, not the gold knobs and the X and Y knobs. To scroll, use
  the arrows and Page Left and Right, or leave the page.

**Any other track** shows what the Deluge's two gold knobs turn: the two parameters' names, their numbers as the
Deluge shows them and a bar each, over encoders 1 and 2, which turn them as they do off the page. Encoders 7 and 8
stay the X and Y knobs. A line says whose parameters they are: this track's, the kit's, this drum's, a MIDI track's
CCs. A MIDI track's CC with no name of its own shows as `CC 74`. That is in a clip's view: in song view and the arranger
the page of such a track is [the song's](#the-song-on-the-device-page).

**A kit's drum with an FM1-8P, 303, MINI, DRUM, RXL or M24 sound** shows its eight controls when that drum is selected and Affect entire is
off, with the drum's name. With Affect entire on (Shift + Device) the page is the kit's.

**A DRUM sound has more than eight: three pages**, on the first three buttons above the display. Not tried on the
Push or the board; the pictures are checked pixel for pixel against the design's on a PC. **An RXL sound has four
pages**, on the first four buttons: MAIN, VOICE, COLOR and TRIM. All that is said here of SHAPE and TRIM holds for them.

- **MAIN** is the eight controls above. **SHAPE** has eight settings of the sound, **TRIM** seven: see
  [The DRUM synth](#the-drum-synth) for what each does. The page shown has its button bright and its word filled on
  the display; the other two are dim. Device always opens the page on MAIN. From drum to drum and track to track the
  page you chose stays; on a synth without it (an FM1-8P) you see its eight, and your page is back on the next DRUM.
- **A setting is turned like a control**, about 0.9 of a turn from end to end, WAVE and CLAP one position every 12
  steps, FLT TYPE, FINE and EQ GAIN resting at their center for a moment. **Undo** takes a turn back, and redo puts it back;
  touching another encoder starts a new undo step. The exception: **while you record into the arranger** the Deluge
  keeps no undo steps, so a setting turned then stays as you turned it, and Delete and a touch then can't be undone
  either.
- **A setting belongs to the sound, not to the clip.** A control on MAIN is this clip's own, with
  [Track Link](#encoders) on too, so two clips of a track can have two values; a setting is the same in every clip of the track. When the track has more than one clip, the
  top line says which for a second and a half, when you choose a page and at your first turn on it: `THIS CLIP` on
  MAIN, `ALL CLIPS` on SHAPE and TRIM.
- **A setting can't be automated.** With Record on, SHAPE and TRIM say `NO AUTO` beside the drum's name: a turn is
  heard and kept, and nothing is recorded. With a step held they are all dim and say `NOT PER STEP`: nothing turns.
- **A setting you have changed** has a solid bar and a small mark where the sound had it when it was loaded, and
  the page's button has a small square after its word, on the pages you aren't looking at too, so MAIN shows that
  something on SHAPE was changed.
- **Hold Delete and touch an encoder** to put a setting back to what the sound had when it was loaded; one undo
  step. Delete is lit for what the page you see has to put back, and the top line says `TOUCH: RESET` while you
  hold it. The loaded sound is only remembered while the engine runs: **after the engine restarts, or the song is
  loaded again, every setting counts as the sound's own**: no marks, Delete dark, and undo is gone as always. The
  values themselves are kept in the song.
- **A setting that does nothing right now** is dim and says why in its bar's place: `MIX NOISE` (the tone's
  settings with MIX at all noise), `MIX TONE` (the noise's with MIX at all tone), `NO DEPTH` (VIB RATE with VIB DPTH
  off), `NO GAIN` (EQ FREQ with EQ GAIN at 0 dB). The controls on MAIN say it the same way (`NO DROP` for DROPTIME with DROP at 0).
- **The top line** has the pages, then `DRUM` and the drum's name, where the other synths have the track's number
  and the three health readouts. A readout shows only when it isn't quiet (an underrun, the output clipping, or the
  load), at the right of the name. With Shift held on a kit's drum it says `DEVICE: KIT`: Shift + Device gives the
  page to the whole kit.

**The buttons below the display select the tracks**, and with **Mute** or **Solo** held they mute or solo them, as on
the Mix page ([The Mix page](#the-mix-page)). The buttons above the display are dark and do nothing here, except SONG, which
says FROZEN while [HAZE is frozen](#freeze), a DRUM sound's three pages, an RXL sound's four and, in a kit, the last one. On the song's
page they are COMP, KNOBS and HAZE.

**In a kit the buttons below the display are its drums**, of any kind (DRUM, RXL, another synth, samples), while Affect
entire is off. Not tried on the Push or the board; the pictures are checked pixel for pixel against the design's on a PC.

- **Eight drums at a time**, by name, in the order of the kit's rows from the bottom up, all in the kit's color; the
  selected one is bright and its key filled. With more than eight, **the last button above the display** goes to the
  next eight, and after the last to the first: it says `DRUMS 1/2`. The page stays on its drum meanwhile. Select a
  drum in another way, by its scene button say, and the buttons go to its eight.
- **Press one to select its drum**; the page, and the page of settings you chose, follow. **Stopped, it also sounds**, for as long as
  you hold it. **While the song plays it doesn't**, as you hear the drum in the beat; but a drum with no notes in this
  clip, or whose row is muted, sounds then too. It is never recorded.
- **The tracks are under Shift:** hold Shift and the buttons are the tracks; press one to select it. Affect entire is
  left alone, and Shift doesn't stay on. Mute or Solo held brings the tracks too: they mute and solo tracks, never a drum.
- **Hold Delete and press the selected drum's button** to put the whole drum back: its settings on all pages as they
  were when the sound was loaded, and its eight controls, with their automation in this clip. The button says
  `RESET ALL` while there is anything to put back. It is one undo step, so Undo and redo flip between the
  sound as loaded and your own while the beat plays. On the other drums' buttons Delete does nothing. Delete is lit when
  anything on any page can be put back. A drum with no hosted synth has nothing to put back.
- With **Affect entire** on (Shift + Device) the page is the whole kit's, and the buttons are the tracks.

**Session, Clip and Note keep the page open** and do their own job, so you can change what the pads show and keep
the sound in front of you. Mix goes to the Mix page. Automate, Browse and Setup leave the page. After **Browse** the
page comes back when the Deluge's browser closes, with a sound loaded or not, unless you asked for another page
meanwhile.

The board's 1920 x 1080 HDMI screen keeps its own page of the tracks; a monitor of another size shows the Device
page, as it shows whatever the Push display shows.

### The song on the Device page

The Device page can show the song: its **compressor**, the one that glues a mix together, with a meter. Not tried on the
Push or the board; the pictures are checked pixel for pixel against the design's on a PC.

**How to get there.** Press **Device**, then **SONG**, the seventh button above the display; in any view, with a clip open
too. SONG again goes back to the sound. So does any button below the display: it selects its track, and the page shows that
track's sound. In song view and the arranger the song comes up by itself when the selected track has no hosted synth (FM1-8P,
303, MINI, DRUM, RXL), or none is selected. A song you asked for with SONG stays while you open clips and change views, until you
go back or close the page.

**COMP**, the first button above the display, is the compressor:

| Encoder | Name | What it does | Range |
|---|---|---|---|
| 1 | THRESH | How much of the song is over the threshold: turned right, more is compressed | OFF, 1 to 50 |
| 2 | RATIO | How hard what is over it is turned down | 2.0:1 to 256:1 |
| 3 | ATTACK | How fast it turns down | 0.5 to 64.4 ms |
| 4 | RELEASE | How fast it lets go | 50 to 369 ms |
| 5 | SC HPF | Keeps the bass from setting it off: lows under this are not listened to. It takes no bass out of the song | OFF, 1 to 104 Hz |
| 6 | BLEND | How much of the compressed song is in the mix, against the plain one | 0 to 100 % |

- **THRESH makes the song louder too.** The Deluge makes up the level by itself, more as THRESH goes up, and there is no
  separate knob for it. To compare fairly, turn the song down with Master. THRESH has no dB: the Deluge counts it from the
  song's volume, so the same number is another level at another volume.
- **A new song has it off:** THRESH says OFF, and the four knobs that then do nothing are dim and say `NO THRESH`. Turn THRESH up to
  switch it on. With BLEND at 0 % it is off too, and they say `NO BLEND`. Off means that nothing is turned down; the Deluge still
  rounds off a song's loudest peaks a little, as in every song.
- **A start for glue:** RATIO 2.0:1, ATTACK about 9 ms, RELEASE about 77 ms, SC HPF about 60 Hz, then THRESH up until the
  meter says 1 to 4 dB in the loud parts.
- **GAIN REDUCTION**, over the last two encoders, which turn nothing here: an amber bar that grows to the right as more is taken
  off, wide from 0 to 8 dB and narrow from there to 20. The number is the most of the last second and a half, and the white line stands
  there. `0 DB` over an empty bar: it is on, and nothing is over the threshold now. With BLEND under 100 % it is what the compressed part
  loses, not the whole mix. `+ MST GLUE` beside it: Master glue is on as well (below), and the meter doesn't count that.
- **Turning, undo and Delete** are as for a sound's settings: a touch is an undo step; hold Delete and touch an encoder to
  put it back as the song was loaded; a solid bar with a small mark is one you have changed. A turn is work that isn't saved,
  so loading another song asks first.
- **None of it can be automated.** With Record on the page says `NO AUTO`: a turn is heard and kept, not recorded. With a step held it says `NOT PER
  STEP`, and nothing turns.

**KNOBS**, the second button above the display, in song view and the arranger: what the Deluge's two gold knobs turn, on
encoders 1 and 2, with their names, and X and Y on 7 and 8. With the song's Affect entire off they turn nothing, and the page
says how to give them the song: Shift + Device.

**HAZE**, the third button above the display, is the song's texture effect: [HAZE's page](#hazes-page).

**The two compressors.** This one belongs to the song, has these six knobs and is saved with the song. **Master glue** is a second,
gentle one after it, which belongs to the instrument: every song goes through it, and it is only on or off
([Master glue and master limiter](#master-glue-and-master-limiter)). A track's and a sound's own compressor are again others, in their menus.

### Where deeper things are

What has no page on the Push yet is in the Deluge's own menus, on the display as the Deluge shows them. Turn the
**Master** knob to a line and press it to open it; **Undo** goes back. By the code of the menus, not each tried on the Push.
Page and column buttons don't change the selection in vertical menus, even after you've visited the horizontal version.

| You want | Go to |
|---|---|
| The song's level, pan and stereo width | Song view, press Master, MASTER ([Stereo width](#stereo-width)) |
| The song's filters | Song view, press Master, FILTERS |
| The song's EQ, delay, reverb, mod FX, distortion, stutter | Song view, press Master, FX |
| The song's compressor | Here: Device, SONG. (In the menus it is in no list: with horizontal menus on, open MASTER, then Shift + Scale twice.) |
| Swing's interval, the song's time signature, the active scales, threshold recording, stem export | Song view, press Master: further down the list |
| Everything of a synth or a kit's row: oscillators, envelopes, LFOs, filters, arpeggiator, unison, patch cables, its own compressor and sidechain | Its clip, press Master |
| A whole kit's level, filters, FX, compressor, sidechain | The kit's clip with Affect entire on (Shift + Device), press Master |
| An audio track's | Its clip, press Master |
| Master glue and Master limiter, and the other community features | Shift + Master pressed, COMMUNITY FEATURES |
| MIDI, defaults, recording, the settings to reset | Shift + Master pressed ([The Deluge's settings](#the-deluges-settings)) |

### The pads

The Deluge's grid is 16 columns wide and 8 rows high; the Push has 8 x 8 pads. **The Push shows half the Deluge grid
at a time:** an 8-column window onto it.

| Control | What it does |
|---|---|
| A pad | Presses that Deluge pad: plays a note, toggles a step, launches a clip, as the Deluge view does. A pad held while you move the window is released where you pressed it. |
| Left arrow | Moves the window 8 columns left. From the left half, it scrolls the view one Deluge screen left and shows that screen's right half. Held, it keeps moving. |
| Right arrow | Moves the window 8 columns right. From the right half, it scrolls the view one Deluge screen right and shows that screen's left half. Held, it keeps moving. |

- **Pad colors** are the Deluge's own pad colors, through a palette DeluQ loads into the Push. Dim Deluge colors stay
  dim but visible.
- **Arrows, continuous** (not yet tried on the Push): Left and Right move through the whole clip 8 columns at a
  time, not only between the two halves of one screen. A held arrow repeats after 0.4 s, then every 0.15 s, until you
  let go. At the clip's start or end, and in song view's grid, the Arranger's automation editor and menus, the window
  stops at the edge of the Deluge's screen. If the engine doesn't scroll a screen (Shift on, the clip's end), the
  window goes back where it was.
- **Arrow lights:** an arrow is lit dim when there is more grid that way, the next screen included, and dark when
  there is none. (They were full white before.)
- **How soon a pad sounds:** the engine now takes a pad's press as it arrives, where it looked for one every 5 ms. That is
  2.6 ms sooner on average and up to 5, and steadier. (By the engine's own tests; not yet tried on the Push.) On the board a pad
  in Note view is heard 9.1 ms after the Push 2 sends it on average, and 10.6 at the latest: `docs/benchmarks/pad-latency.md`.
- **Velocity:** in Note view (a synth's keyboard, or a kit's drums layout at the zoom of one pad a drum) a pad plays,
  and records, at the velocity you strike it, Repeat on or off. (Tested in the engine's own tests; not yet tried on
  the Push.) At wider zooms the drums layout takes a drum's velocity from where in its pads you strike it, as on the
  Deluge (not tested here). Elsewhere pads play at the Deluge's default velocity, as a Deluge's pads do: the clip
  view's audition column is on the scene buttons, which have no velocity. A pad you press just after Shift is still a
  shortcut.
- **Several at once:** pads or scene buttons you press together outside Note view (auditioned rows, clips, sections)
  start together, within about 3 ms. They used to start one every 5 ms, as on a Deluge, so eight were spread over 35 ms.
  In Note view they always did start together. (Tested in the engine's own tests; not yet tried on the Push.)

### The sidebar: scene and upper-row buttons

The Deluge has two columns of pads to the right of its grid. On the Push they are buttons:

| Control | Deluge pad | What it does |
|---|---|---|
| Scene buttons (right of the pads), top to bottom | The audition column (in song view, the section column), rows 8 down to 1 | As on the Deluge: in a clip view, audition the row beside it; in song view, launch a section. In song view with **grid** layout they pick the grid's mode instead: the top one launch, the one below it edit. Press one to stay in its mode, or hold it and use a pad to have it only that long. The sections are on the upper row there. Each sits on the same row as the pads beside it. |
| Upper-row buttons (above the display), 1 to 8 | The mute column (in song view, the clip status column), rows 8 down to 1 | As on the Deluge: mute a row in a clip view; in song view, a clip's status; in song view with **grid** layout, launch a section. **Left to right is top to bottom:** button 1 is the top row, button 8 the bottom row. On the Mix page they are its keys instead ([The Mix page](#the-mix-page)), and on the Device page the first ones are a DRUM or RXL sound's pages or the song's, the seventh is SONG, and the last goes to a kit's next eight drums ([The Device page](#the-device-page)). |

Both rows light in the Deluge's colors for those pads. In a clip's view, a scene button whose Deluge pad is black is
dim gray instead of dark, because it still auditions its row. (Not yet tried on the Push.) In song view, the Arranger,
the audio clip view, the automation editor and while a menu is open, black stays dark: DeluQ can't tell a clip's view
from those there.

### Buttons

Every Push button that stands for a Deluge button lights bright when the Deluge's LED for it is lit, and dim when it
isn't (dim = available, bright = on; not yet tried on the Push). When the Deluge blinks an LED, the button goes between
bright and dim. Holding a button doesn't light it, except the six whose Deluge button has no LED: lower-row buttons 1,
2, 7 and 8, Master and Metronome light bright while held.

| Push button | Deluge button | What it does |
|---|---|---|
| Play | PLAY | Starts and stops the song. Lit green while playing, dim green when stopped. |
| Record | RECORD | Record, as on the Deluge. Lit red, dim red when not recording. With Setup held, it starts or stops a WAV file of what you hear instead: see [Recording what you hear](#recording-what-you-hear-to-a-wav-file). |
| Setup | (none) | A modifier; hold it first. Setup + Record: starts or stops a WAV file (above). Setup + Browse: copies new files from the shared folder onto the card ([The shared folder](#the-shared-folder-on-your-network)); not while the song plays, stop it first. Both work in one hold. **Shift + Setup:** on its release, shows or closes [the help page](#the-help-page) on the HDMI screen (not yet tried on the Push). Tapped alone: on its release, leaves the Mix page and shows a two-line hint, "Setup+Rec: WAV take" over "Setup+Browse: sync". Dim, bright while held, and it pulses while a WAV file records. Held while the disk is low, the Push's top left corner says how much a WAV file still has, `LEFT 9:12`, or `DISK FULL` ([Limits](#recording-what-you-hear-to-a-wav-file)); not yet tried on the Push. |
| Shift | SHIFT | Shift, for the Deluge's shift shortcuts. While it is held or stuck on, Page Left and Right do nothing (below). |
| Session | SONG | Song view (Session; press again in song view for the arranger, as on the Deluge). |
| Clip | CLIP | Clip view. |
| Note | KEYBOARD | The keyboard screen: Note view. |
| Undo | BACK | The Deluge's back button, which is also its undo. Shift + Undo is redo. An undo in a clip of something you did in song view takes you back there at once; on a Deluge the clip closes with a short animation first. |
| Browse | LOAD | Tapped, opens what the view is about: in song view and the arranger the songs; in a synth, kit or MIDI clip that track's presets; in an audio clip the samples. (A CV clip has no presets: the songs.) Held with another button it is the Deluge's LOAD: with SYNTH, say, the synth presets. Passes the engine's tests; not yet tried on the Push. With Setup held, the shared folder's sync instead (Setup, above). |
| New | SAVE | Save, as on the Deluge. Also the Deluge's delete gesture (SAVE with a clip or row held). A reverb sidechain sync you set by hand stays as it is over saves and loads; before, each one made it a step longer (not yet tried on the board). |
| Scale | SCALE | Scale mode. |
| Layout | CROSS SCREEN | Cross-screen edit. |
| Tap Tempo | TAP TEMPO | Tap tempo. Shift + Tap Tempo turns the metronome on and off. |
| Automate | LEARN | The Deluge's learn button. |
| Delete | (none) | In song view, hold it and press a clip's pad: the clip is deleted and notes sent to it by selected-clip MIDI Follow are released. Undo brings it back, which on a Deluge it doesn't, and restores its clip-launch macros unless their slots have been reassigned. After saving the song, undo can't bring back anything from before if the clip was the last to use one of its kit's drums: the save drops that drum. An empty row does nothing. |
| Duplicate | (none) | In song view, hold it, press a clip's pad, then a pad in the row the copy should go to. The copy is off and in the next section, as on the Deluge. Undo takes the copy away and restores the previous scroll position; redo brings back both the copy and its scroll position. |
| Quantize | (none) | Hold it and turn the tempo encoder: quantizes the clip you are in, below. Tapped, it says so. Shift + Quantize clears the tempo's automation. Dim in a clip's view, dark elsewhere. |
| Repeat | TRIPLETS | Triplets view, as on the Deluge, except in Note view, where it is note repeat. |
| Mute, Solo | None: the Push's own | Tapped, for the selected track; held, for the track of the button pressed below the display ([Mute and Solo](#mute-and-solo)). |
| Convert | None: the Push's own | FREEZE: holds what was last sent to HAZE, for a tap until the next, or for as long as you hold it ([FREEZE](#freeze)). Not yet tried on the Push. |
| Shift + Convert | None: the Push's own | Opens and closes [HAZE's page](#hazes-page). Shift doesn't stick on. |
| Device | None: the Device page | Opens and closes the Device page ([The Device page](#the-device-page)). Presses nothing on the Deluge. |
| Shift + Device | AFFECT ENTIRE | Affect entire. The Deluge doesn't see Shift with it, and Shift doesn't stick on. |
| Lower-row button 3 (below the display) | SYNTH | Synth. With Shift, a new one, its mode chosen from [a list](#a-new-synth-from-a-list). |
| Lower-row button 4 | KIT | Kit. |
| Lower-row button 5 | MIDI | MIDI. |
| Lower-row button 6 | CV | CV. |
| Lower-row button 1 | Upper gold knob, pushed | Press of the upper gold knob. |
| Lower-row button 2 | Lower gold knob, pushed | Press of the lower gold knob. |
| Lower-row button 7 | Horizontal (X) encoder, pushed | Press of the X encoder. |
| Lower-row button 8 | Vertical (Y) encoder, pushed | Press of the Y encoder. |
| Master button | Select encoder, pushed | Press of the select knob: opens and confirms menus. |
| Metronome | Tempo encoder, pushed | Press of the tempo knob. (The metronome itself is Shift + Tap Tempo.) |
| Page Left | One bar left | See [Page Left and Page Right](#page-left-and-page-right). |
| Page Right | One bar right | See [Page Left and Page Right](#page-left-and-page-right). |

**Delete and Duplicate** pass the engine's tests; not yet tried on the Push. A few cases: a clip the arrangement plays stays
in the arrangement, and that can't be undone (the popup says "Kept in arranger. No undo"); the last clip can't be deleted;
neither works while recording. A track whose only clip you delete keeps its row in the arranger, empty.
Duplicate keeps to the clip you pressed: between its pad and the target row you can scroll to a row that wasn't on the
screen. If that clip is deleted before the second press, nothing is copied and the popup says "That clip is gone".

On the Mix page the lower-row buttons select tracks instead ([The Mix page](#the-mix-page)). Off it, the lower-row
buttons 3-6 (SYNTH, KIT, MIDI, CV) light white when the Deluge LED they stand for is lit, and dim gray otherwise.
Lower-row buttons 1, 2, 7 and 8 stand for knob pushes, which have no LED on the Deluge: they are dim gray, and white
while you hold them.

Holding the Master button while the engine starts does **not** factory-reset the Deluge settings, as holding select
at power-up would on a real Deluge: DeluQ ignores the Push until the engine has finished starting. To reset them, see
[Back to the defaults](#back-to-the-defaults).

### Encoders

| Push encoder | Deluge knob | What it does |
|---|---|---|
| Track encoder 1 (leftmost) | Upper gold knob | Turns the upper gold knob: the parameter the song's current mod setting gives it. |
| Track encoder 2 | Lower gold knob | Turns the lower gold knob. |
| Track encoder 7 | Horizontal (X) encoder | Scrolls or zooms in time, edits a held step, as the Deluge's X knob does. |
| Track encoder 8 | Vertical (Y) encoder | Scrolls rows up and down, transposes, as the Deluge's Y knob does. |
| Master encoder | None, or the select encoder | The song's volume; in menus and browsers it scrolls and sets values. See [The Master knob](#the-master-knob). |
| Shift + Master encoder | Select encoder | The next section, a preset and so on: [The Master knob](#the-master-knob). |
| Tempo encoder | Tempo encoder | Tempo, one Deluge detent per Push click. Shift + turn sets swing. |

The smooth Push encoders take about 8 steps for one Deluge detent, about 26 detents a turn. A change of direction
starts the count again.

What you hold while you turn counts for the whole turn, however fast you turn and let go: Shift, a button, or a step.
(Passes the engine's tests; not yet tried on the Push.)

**To quantize,** in a clip's view hold **Quantize** and turn the tempo encoder right, 10% a click: every note moves that
much of the way to the grid you see, so the zoom sets how fine. Left humanizes. To do only some rows, hold their scene
buttons as well. It is the Deluge's own quantize, with no row sounding, and one Undo takes the whole turn back. It needs
the Deluge's Quantize setting (in COMMUNITY FEATURES, on unless you turn it off). (Passes the engine's tests; not yet
tried on the Push.) The button was the Deluge's SYNC SCALING before; that has no button for now, nor has the Fill it can be
set to be.

On the Mix page track encoders 1 to 8 set the volumes, pans or sends to HAZE of the 8 tracks shown instead ([The Mix page](#the-mix-page)).
On the Device page, on an FM1-8P, 303, MINI, DRUM, RXL or M24 track, they turn the synth's eight controls ([The Device page](#the-device-page)), and on HAZE's page its eight
([HAZE's page](#hazes-page)).

**Track Link** says whose value a knob, a menu or the Mix page sets: with it on, the track's, so every clip of the track
follows, and a clip that was set differently keeps its difference; with it off, this clip's alone. **It is on for every new track, and for
the tracks of a song saved before Track Link existed**; it was off. A song saved since keeps what it was saved with, so
in a song you made on DeluQ before this it is off. Nothing sounds different until you turn something. It is in the clip's
sound menu (Master button in clip view), under Actions, then Track Link, and is saved with the song.

- What you record, and a turn with a step held, is the clip's own either way. So are the eight controls of the FM1-8P, 303,
  MINI, DRUM, RXL and M24 on [the Device page](#the-device-page).
- With it on, turning a gold knob set to a patch cable the clip doesn't have yet creates that cable in every clip of the
  track, as one change that undo takes back.

(Tested on a PC; not yet tried on the Push.)

### The Master knob

(Passes the engine's tests; not yet tried on the Push.) Outside menus and browsers the **Master** knob is the **song's
volume**. It is saved with the song, Undo takes a turn back, and a loaded song brings its own. With Record on while the
arrangement plays, a turn is recorded as automation; in song view it is not, as on the Deluge. It isn't your audio interface's level.
One turn goes nearly from 0 to 50. Pressing the knob is as before: it opens and confirms menus.

What the Deluge's select knob does outside menus is on **Shift + Master**:

| Where | Shift + Master |
|---|---|
| Song view, Performance view | While playing, turned right: launches the next section when the loop ends, or stops everything if there is none. Once something is armed: how many loops until then |
| Arranger | The loops until a launch into the arrangement, while one is armed |
| A synth's or kit's clip, Note view | The next or previous preset (can't be undone) |
| A MIDI or CV clip | The channel (can't be undone) |
| An audio clip | The audio track's mode |
| The automation view | Which parameter |

- **It says what it will do before you turn it:** hold Shift, and the display has it beside the Deluge's screen: SECTION 3,
  2 LOOPS, PRESET, or STOP ALL in red. NOTHING NOW means that a turn does nothing there.
- **On the Mix and Device pages** a small box at the top right shows it: SONG 31 while you touch or turn the knob and for
  1.5 s after, and MASTER: SECTION 3 or the like while Shift is held.
- **In a menu or a browser** the display says what a press of the knob does: PRESS: LOAD on a file, SAVE where you are
  saving, OPEN on a folder or a menu's line that opens something, CHOOSE in a question. Nothing on a line that a press
  switches on or off, or on a value.
- **With a step, a clip's pad or a Deluge button held,** Master is the Deluge's select knob for what you hold, as before: a
  held step's probability, the scale's root with Scale held. The pads you play in Note view don't count as held.
- **A turn that was scrolling doesn't turn the song up or down.** When a menu, a browser or a load closes under your hand,
  Master does nothing until you lift your finger from it or let it rest for a third of a second.
- **One gesture is gone:** in an audio clip, Shift + select moved the clip to another audio track. Shift + Master is
  now the track's mode there.

### Page Left and Page Right

(Not yet tried on the Push.) Page Left and Page Right move the view one bar back or forward a press, at any zoom,
in the clip's own time signature (a 3/4 clip pages by 3/4 bars). If the view starts between bar lines, for example
after an arrow moved it a screen while zoomed in, a press goes to the next bar line (or the column just past it,
where a bar isn't a whole number of columns, as 7/8 can be). Zoomed out, where one screen holds
several bars, a press goes to the next screen's page, as the X knob does there. Paging stops where the X knob's
scrolling stops, at the clip's start and end. In the Arranger and song view's rows, a bar is a 4/4 bar.

| View | One press moves |
|---|---|
| Clip views (synth, kit, audio), the automation editor, song view in rows layout, Arranger | One bar (or one page, zoomed far out) |
| The Arranger's automation editor | One X knob click |
| Song view in grid layout | One track, as the X knob does |
| Keyboard screen and menus | Whatever the X knob does there |

- **With Shift held, or sticky shift on,** Page Left and Right do nothing, because Shift + X changes the clip's
  length. DeluQ reads the Deluge's own shift state, so this holds even when the SHIFT light is set not to light.
  Track encoder 7 still works with Shift.
- **With something held, Page edits,** as the X knob does: with a step held the first press shows its velocity and
  the next changes it, with an audition button held it changes its row's length, with a clip held in song view's grid
  it moves the clip's track. With the X knob's push held (lower-row button 7), Page zooms.
- **Presses after a Page wait their turn:** a pad or button pressed just after Page or an arrow that scrolls a
  screen is sent once the engine has moved the view, a few milliseconds later, so the order you pressed them in is
  kept. If the engine doesn't take the move within half a second (during a song load, say), it is dropped.
- **Page lights:** dim when there is a bar to move to that way, dark when not. They are also dark wherever Page acts
  as an X knob click (something held, song view's grid, menus), though the button still works there.

### Note view: note repeat

(Tried on the Push in Note view, on a synth: Repeat lit white, and a held pad repeated in time with the song. The
kit's drums layout and the other rates have not been tried.) In Note view (a synth's keyboard, or a kit's drums
layout), Repeat turns note repeat on and off, and held pads play again and again at the rate on the scene buttons.

| Control in Note view | What it does |
|---|---|
| Repeat | Note repeat on or off. Lit white while on, dim while off (not yet tried on the Push). |
| A pad, Repeat on | Plays at once, at the velocity you struck it, then again on every step of the rate while you hold it. |
| A pad, Repeat off | Plays once, at the velocity you struck it, until you let go. (Not yet tried on the Push.) |
| Pressure on a held pad, Repeat on | The pad's later repeats play at that pressure. The Push's channel pressure (its default) counts only while one pad alone is held. |
| Scene buttons, Repeat on | The rate, from the top: 1/4, 1/4t, 1/8, 1/8t, 1/16, 1/16t, 1/32, 1/32t. The chosen rate is lit white, the others dim. 1/16 each time the engine starts. |
| Shift held | Repeats pause: with Shift held a pad is a shortcut, not a note. |

- **Timing:** repeats follow the song's tempo and swing. A press just ahead of a step (within a 64th note) counts as
  that step, so you don't get a double.
- **Song stopped:** repeats still run, at the song's tempo with no swing, from the first pad you held.
- **Recording:** each repeat is recorded as a note on its own step, at the velocity it played, whatever the record
  quantizing (except 1/32t in a song coarser than 96 ticks a quarter note, whose steps aren't a whole number of ticks).
  It ends at least a 96th of a quarter note, or 3 ms, before the next step (at a fast tempo, or with heavy swing), but
  never more than half a step before it. Held past the loop's end, a repeat lands on the note the last pass put there,
  so you get no flam, at any song resolution. A pad held as the song starts records its first beat at the start.
  (Tested in the engine's own tests, including songs at 384 ticks a quarter note; not yet tried on the Push.)
- **Repeat off with a pad held:** the note goes on sounding until you let go.
- **Leaving Note view** ends the repeats; a pad still held needs a new press.
- Outside Note view, the scene buttons are the audition column again and Repeat is TRIPLETS.

### The touch strip

(Not yet tried on the Push.) The touch strip left of the pads does one thing in Note view and another everywhere else.

| Where | What the touch strip does | Its lights |
|---|---|---|
| Note view (a synth's keyboard, a kit's drums layout) | Pitch bend: up bends up, down bends down, the middle is no bend. Let go and the pitch springs back to the middle. | The Push's own bend display: one light under your finger, back to the middle when you let go. |
| Everywhere else | Swipe to scroll the rows up and down: one row for each eighth of the strip your finger moves, up to scroll up, as track encoder 8 (the Y knob) turned right. A whole swipe is 7 rows. | In a clip's view, one light shows where the view is among the clip's rows: bottom at the lowest rows, top at the highest. Dark in other views (song view, the Arranger, the automation editor, menus), where the swipe still turns the Y knob. |

- **The swipe starts where your finger lands,** so lifting it and touching again elsewhere never jumps the view.
  Touch, move, lift, and touch again to keep going. Track encoder 8 is still there for single rows.
- **At the clip's first or last row** a swipe stops there, and a swipe back scrolls at once.
- **The bend** is the sound's own pitch bend, as a MIDI keyboard's pitch wheel gives it, so it uses the sound's bend
  range (2 semitones by default; set it in the sound's menu) and is recorded as pitch bend when you record. On a
  kit it bends every drum. Note repeat goes on as before while you bend.
- **Changing view with your finger on the strip** ends the swipe or the bend (a held bend springs back); lift and touch
  again to use the strip in the new view.

### The arranger's loop

The Deluge's ARRANGER LOOP plays a part of the arrangement round and round. Switch it on in COMMUNITY FEATURES (Shift +
Master pressed); it is off until you do. (Tested on a PC; **not yet tried on the Push or the board.**)

- **The loop has a row of its own,** under the lowest track in the arranger: green where it starts, red where it ends, yellow
  between. Until you move them it is the whole arrangement.
- **To move an end,** press its pad, which then blinks, and press the pad it is to go to. Press the blinking one again to leave it.
  The end can be past the last clip.
- **The upper-row button of that row** ([the sidebar](#the-sidebar-scene-and-upper-row-buttons)) switches the loop off and on for
  this song.
- **Hold a pad inside the loop and press Play** to start at its beginning. Started past its end, the arrangement plays on to the end.
- It doesn't loop while you record, nor in [a bounce](#bounce-a-song-to-a-wav-file) or an export, which go through to the end.
- The loop is saved with the song. Clearing the arrangement, or recording a new one from song view, sets it back to the whole.

### The Push's own colors

DeluQ loads the Deluge's colors into the Push, and when the engine stops cleanly it puts the Push's factory colors
back, even if the run before crashed or was killed. The Push has no command for that, so DeluQ keeps a copy of the
factory colors on the board, and **you teach it that copy once**. (All of this passes the tests with a pretend Push; not
yet tried on the real one.)

1. Stop DeluQ, from the development machine: `ssh arduino@<board> sudo systemctl stop deluq-engine`. The song's unsaved
   changes are lost, so save first.
2. Switch the Push off with its own power button. Every light must go out. If any stays lit, unplug its USB cable and
   its power supply too. Unplugging the USB cable alone is not enough: the Push keeps DeluQ's colors.
3. Wait 5 seconds, plug back what you unplugged, and switch the Push on. Don't connect it to a computer in between:
   Ableton Live may load colors of its own.
4. Start DeluQ: `ssh arduino@<board> sudo systemctl start deluq-engine`. Wait until the pads light up.
5. Check it: `ssh arduino@<board> 'journalctl -u deluq-engine -n 200 | grep "Push 2 colors"'`. It worked if it says
   `read from the Push, none of them DeluQ's: its factory colors`, then `saved to` and the file's name.

From then on each start says `Push 2 colors: the factory colors, from ...`, and there is nothing more to do. The copy is
`~/deluq-kiosk/push-palette.txt`, beside the Deluge's settings, and a deploy leaves it alone.

**Until DeluQ knows them**, the log says so once at each start: `Push 2 colors: the factory colors aren't known`, with
how many of the 63 colors it read were DeluQ's own. It never keeps a copy with even one of those in it. DeluQ plays as
usual meanwhile; only the colors after a stop are affected. If the line still comes after the steps above, the Push
wasn't fully off: do them again.

To teach it again (another Push, or colors that came from another program), stop DeluQ, delete the file
(`ssh arduino@<board> rm deluq-kiosk/push-palette.txt`), and go on from step 2.

When the Push is unplugged and plugged back, or switched off and on, while DeluQ runs, DeluQ reads its colors afresh
before it loads the Deluge's, as at a start. For that moment the pads can show wrong colors, and Play and Record are gray.

### Controls that do nothing yet

These Push controls do nothing today. Their buttons stay dark.

| Push control | |
|---|---|
| Up and Down arrows | Do nothing yet. |
| Track encoders 3, 4, 5 and 6 | Do nothing yet, except on the Mix page (volumes, pans and sends), the Device page (an FM1-8P, 303, MINI, DRUM, RXL or M24 track's controls) and HAZE's. |
| Swing encoder | Does nothing yet (swing is Shift + the tempo encoder). |
| Touching an encoder | Does nothing yet, except on the Mix and Device pages: there it starts a new undo step, and the Device page shows which control it is. |
| Foot pedals | Do nothing yet. |
| Stop Clip | Does nothing yet. |
| Double Loop, Fixed Length | Do nothing yet. |
| Delete, Duplicate | Do nothing yet outside song view's rows layout, but for Delete on the Device page ([The Device page](#the-device-page)). |
| Select, User, Add Device, Add Track | Do nothing yet. |
| Accent, Octave Up, Octave Down | Do nothing yet. |

The Deluge's 8 parameter buttons beside its gold knobs have no Push button yet, so the gold knobs (track encoders 1
and 2) control only the parameters the song starts with.

## The HDMI screen

The HDMI screen is read-only: nothing on it responds to touch or a mouse. On the board's 1920 x 1080 monitor it shows
the song, the transport and the engine's health along the top, and under them a strip for each track, in track colors,
with its meter, its peak and level as numbers, SOLO, MUTE and CLIP OFF, and its name. A monitor of any other size shows
the Push 2's display, scaled up, with one status line under it instead.

(This screen is built and drawn the same as the design's pictures, `docs/ux/hdmi-mix-page/`, and runs on the board:
seen in a screen grab on 2026-12-17, Dex h7kcfnoi. The layout changes since that grab, bar.beat shrinking from bar 1000,
TRACK n headings and wide strips for 1 to 4 tracks, are **not yet tried on the board**: Dex cyi2n3jn.)

### The top

| Where | What it shows |
|---|---|
| Top left | The song's name (16 characters at most, keeping a number at the end). UNSAVED SONG if it has none. NO SONG if none is loaded, after half a second, so loading a song doesn't flash it. |
| Under it | SESSION or ARRANGER, and how many tracks: SESSION - 8 TRACKS. 48/50 TRACKS when some tracks have no clip in the song view's grid (they have no strip). |
| Under that | SELECTED and the name of the track you're on. While HAZE is frozen, HAZE FROZEN on white instead, also in place of a recording's file name ([FREEZE](#freeze)). Not yet tried on the board. |
| In the session line's place, amber | `DISK LOW: 9 MIN OF WAV`: the disk that holds your WAV files has 10 minutes or less left ([Recording what you hear](#recording-what-you-hear-to-a-wav-file)). Not yet tried on the board. |
| BAR.BEAT | A green play triangle, a red record dot (and RECORDING), or a gray stop square; then the bar and beat, large, such as 12.3; COUNT during a count-in, STOP when stopped. From bar 1000 it is a step smaller (1070.1), and smaller again from bar 10000, so it always ends well before the BPM and the two never read as one number. |
| BPM | The tempo, and INT CLOCK or EXT CLOCK. |
| LOAD | The audio engine's share of real time. Fills amber from 70% (until it drops under 65%), red from 90% (until under 85%). |
| CPU | The whole board's CPU use. It never warns: LOAD is the one that predicts clicks. |
| UNDER RUNS | How many times the sound card ran dry (1K+ from 1000). Fills red for 30 s after one, then shows amber until 60 s after it. |
| OUT | The output's peak in dBFS, or -INF. CLIP, filled red, for 10 s after the output reached full scale. |

A tile is quiet, gray in an outline, while all is well. Every underrun is an audible click or gap.

### The strips

One strip for each track in the song view's grid, left to right in its order (tracks with a clip), in the arranger
too, numbered from 1 as on the Push's Mix page, so 9 is the first track of the Push's second bank. With 1 to 4 tracks
the strips are wide, twice the width, with larger numbers and names; 5 to 8 tracks are tall, with names on two lines;
9 to 16 in two rows; 17 to 32 in four rows of 8; 33 to 64 in four rows of 16, with only the number in the colored box
and 4 letters of the name under it. Up to 8 tracks the row is centered, so the black is shared on both sides.

- **Top:** the track's number and kind (3 SYNTH), white for the track you're on, and a bar in the track's color. When
  the name starts with the kind, as the Deluge's own names do (SYNTH 0, MIDI 3, CV 1), it says TRACK and the number
  instead (TRACK 3), so the strip's number and the name's never read as swapped. The Push's Mix page still says
  3 SYNTH there.
- **PEAK** (large): the loudest the track has been lately, in whole dB, held for 1.5 s and then falling. Over 0 dB it
  has a + and sits on a red box, for 3 s after the last over.
- **LEVEL:** where the meter stands now, in whole dB, changing at most four times a second so you can read it. `--`
  means silence.
- **Meter:** what the track adds to the mix, before the song's effects and volume. Green to -6 dB, amber to 0 dB, red
  over 0 dB, which is where that track alone would clip the output with the song's volume at its default. Cuts mark
  0, -12, -24 and -36 dB (labeled at the left of the first strip beside tall and wide strips; beside wide strips only
  -24 and -36). A white line holds the peak.
- **Fader mark:** the small triangle just right of the meter shows where the track's volume is set, as on the Push's Mix
  page: at the 0 dB cut for a volume of 40, about 4 dB above it at 50, 8 dB below it at 25, and at the bottom at 0. It is
  gray while the track is dimmed. A track without a volume (MIDI, CV) has none. Not yet tried on the board.
- **SOLO** on blue, and **MUTE** on amber (in the arranger only). In the song view a track whose clip is off says
  CLIP OFF instead. A track the engine wouldn't play (muted, clip off, or not soloed while another is) is dimmed.
- **The name,** in a box in the track's color; the track you're on has its box filled, inside a white frame.
- MIDI and CV tracks have no meter: they say NO METER (in the smallest strips, MIDI or CV).

**COMP**, small, at the bottom of the left margin: how much the song's compressor takes off, in whole dB, the most of the last
second and a half (`-3`). Only while it is on ([The song on the Device page](#the-song-on-the-device-page)). Not yet tried on the
board.

### Popups and menus

- A Deluge popup with text (a value you're turning, LOADING, SAVING) shows as a white-framed banner across the top of
  the strips, for as long as the Deluge shows it. The red over boxes wait under it.
- While the Deluge has a menu open (the sound editor, Browse, settings), or shows a popup the screen can't read as
  text, the Push 2's own picture shows, twice its size, across the top of the strips: the only copy of the menu.

### No engine, no song

ENGINE STARTING for the first 20 s without an engine, then ENGINE NOT RUNNING on a red band (see
[ENGINE STARTING and ENGINE NOT RUNNING](#engine-starting-and-engine-not-running)). The board's CPU still shows. With
an engine and no song, NO SONG in the middle; a popup's banner or the Push's menu picture still shows over it, so
Browse is readable on the screen while you pick a song.

### The help page

Hold **Shift** and press **Setup**: the HDMI screen shows the Push's controls for the view or page that is open now, in place of
the tracks, in letters you can read from two meters away. It follows you: open another view, page or menu and it shows that
one's. **Shift + Setup** again brings the tracks back. The top of the screen stays, with the song, the position and the engine's health,
and a popup shows in the title's place. While a menu is open the page has the menu's controls, not the Push's picture. The Deluge
isn't told of the press, Shift doesn't stick on, and the page you have open on the Push stays. It shows on a
1920 x 1080 monitor only. Unplugging the Push closes it. Not yet tried on the Push or the board.

The tables here are what it shows, word for word: the screen's text is made from them. The rest of this manual says more.

<!-- hdmi-help: any -->

**ANYWHERE**

| Control | What it does |
|---|---|
| Play | Start and stop the song |
| Record | Record, as on the Deluge |
| Setup + Record | A WAV file of what you hear |
| Session, Clip, Note | The views |
| Mix, Device | The tracks, the sound |
| Shift + Convert | HAZE's page |
| Convert | FREEZE |
| Browse | Songs, presets or samples |
| New | Save |
| Undo, Shift + Undo | Undo, redo |
| Mute, Solo | The selected track |
| Master | The song's volume |
| Shift + Tap Tempo | The metronome, on or off |

<!-- hdmi-help: song -->

**SONG VIEW**

| Control | What it does |
|---|---|
| Pads | The clips, as on the Deluge |
| Scene buttons | Rows: launch a section. Grid: the mode |
| Above the display | Rows: clip on or off. Grid: sections |
| Encoders 1, 2 | The two gold knobs |
| Encoders 7, 8 | X and Y: scroll and zoom |
| Arrows, Page | Move the view |
| Master | The song's volume |
| Shift + Master | The next section, at the loop's end |
| Delete + pad | Delete the clip, in rows layout |
| Duplicate + pad, pad | Copy the clip, in rows layout |
| Mute, Solo | The selected track |
| Browse, New | Load a song, save this one |
| Session | The arranger |

<!-- hdmi-help: arranger -->

**ARRANGER**

| Control | What it does |
|---|---|
| Pads | The arrangement, as on the Deluge |
| Scene buttons | The audition column |
| Above the display | The mute column |
| Encoders 1, 2 | The two gold knobs |
| Encoders 7, 8 | X and Y: scroll and zoom |
| Arrows | 8 columns left or right |
| Page | One bar back or forward |
| Touch strip | Scroll the rows |
| Master | The song's volume |
| Shift + Master | Loops until an armed launch |
| Mute, Solo | The selected track |
| Browse, New | Load a song, save this one |
| Session | Song view |

<!-- hdmi-help: clip -->

**CLIP VIEW**

| Control | What it does |
|---|---|
| Pads | Steps, or an audio clip's end |
| Scene buttons | Audition the rows, not in audio |
| Above the display | Mute the rows, not in audio |
| Encoders 1, 2 | The two gold knobs |
| Encoders 7, 8 | X and Y: scroll, zoom, edit a step |
| Arrows, Page | 8 columns, or one bar |
| Touch strip | Scroll the rows |
| Shift + Master | Preset, MIDI channel or audio mode |
| Master pressed | The sound's menu |
| Quantize + Tempo | Quantize the notes |
| Master | The song's volume |
| Browse, New | Presets or samples, save the song |
| Note | Note view |

<!-- hdmi-help: note -->

**NOTE VIEW**

| Control | What it does |
|---|---|
| Pads | Play, as hard as you strike |
| Touch strip | Pitch bend |
| Repeat | Note repeat, on or off |
| Scene buttons | The rate, while Repeat is on |
| Pressing a held pad | How loud its repeats are |
| Encoders 1, 2 | The two gold knobs |
| Encoders 7, 8 | X and Y: scroll the notes |
| Shift + Master | Preset, or MIDI channel |
| Master pressed | The sound's menu |
| Mute, Solo | The selected track |
| Browse | The track's presets |
| Clip | Clip view |
| Arrows | The other half of the pads |

<!-- hdmi-help: automation -->

**AUTOMATION VIEW**

| Control | What it does |
|---|---|
| Pads | As on the Deluge |
| Shift + Master | Which parameter |
| Encoders 1, 2 | The two gold knobs |
| Encoders 7, 8 | X and Y |
| Arrows | 8 columns left or right |
| Page | Back or forward |
| Touch strip | As the Y knob |
| Master | The song's volume |
| Mute, Solo | The selected track |
| Clip | Back to the clip, or the arranger |

<!-- hdmi-help: mix -->

**MIX PAGE**

| Control | What it does |
|---|---|
| Encoders | Each track's volume, pan or HAZE send |
| Above the display, 1 | VOLUME on the encoders |
| Above the display, 2 | PAN |
| Above the display, 3 | HAZE: the tracks' sends |
| Below the display | Select a track |
| Mute + a track | Mute it |
| Solo + a track | Solo it |
| Mute, Solo tapped | The selected track |
| Shift + Mute | Mute stays on |
| Undo | Takes a turn back |
| Master | The song's volume |
| Device | The Device page |
| Mix | Back to the Deluge's screen |

<!-- hdmi-help: device -->

**DEVICE PAGE**

| Control | What it does |
|---|---|
| Encoders | What the display has under each |
| Above the display, 1-4 | The sound's pages, if it has them |
| Above the display, 7 | SONG: the song's page |
| Above the display, 8 | In a kit: the next eight drums |
| Below the display | Select a track, in a kit a drum |
| Shift + below | In a kit: select a track |
| Delete + encoder | Touch: back to the sound's own value |
| A step + encoder | Automation on that step |
| Shift + Device | Affect entire |
| Undo | Takes a turn back |
| Mute, Solo | The selected track |
| Browse | In a clip: presets. Else: songs |
| Device | Back to the Deluge's screen |

<!-- hdmi-help: songpage -->

**THE SONG'S PAGE**

| Control | What it does |
|---|---|
| Above the display, 1 | COMP: the song's compressor |
| Above the display, 2 | KNOBS: the gold knobs |
| Above the display, 3 | HAZE's page |
| Above the display, 7 | SONG: back to the sound |
| Encoders 1 to 6 | The compressor, on COMP |
| Encoders 1, 2 | The gold knobs, on KNOBS |
| Below the display | A track, and its sound |
| Delete + encoder | Touch: back to the value as loaded |
| Undo | Takes a turn back |
| Master | The song's volume |
| Mute, Solo | The selected track |
| Device | Back to the Deluge's screen |

<!-- hdmi-help: haze -->

**HAZE'S PAGE**

| Control | What it does |
|---|---|
| Convert tapped | FREEZE, until you press it again |
| Convert held | FREEZE, until you let go |
| Above the display, 1 | GRANULAR |
| Above the display, 2 | DELAY |
| Above the display, 7 | SONG, or BACK |
| Above the display, 8 | In a kit: the drums' shares |
| Encoders | What the display has under each |
| Delete + encoder | Touch: back to the value as loaded |
| Undo | Takes a turn back |
| Below the display | A track's sound. On drums: a drum |
| Mix, then HAZE | The tracks' sends |
| Shift + Convert | Back to where you were |

<!-- hdmi-help: menu -->

**MENU OR BROWSER**

| Control | What it does |
|---|---|
| Master | Move in the list, or set the value |
| Master pressed | Open, load, save or choose |
| Undo | Go back |
| Mute, Solo | The selected track |
| Convert | FREEZE |
| Play | Start and stop the song |
| Pads, Arrows | Letters, when you name or find a file |

<!-- hdmi-help: end -->

### After a change to the screen

The engine and the screen share their data through a file whose layout changes now and then (version 18 since
the help page): deploy
both together (`./hdmi-kiosk.sh kiosk-only` does). An engine and a screen of different versions don't see each other,
and the screen says ENGINE NOT RUNNING.

### Screenshots of the HDMI screen

From a computer that reaches the board over ssh, in the repository:

```sh
scripts/hdmi-shot.sh                  # saves hdmi-YYYYMMDD-HHMMSS.png in the current folder
scripts/hdmi-shot.sh -o mix.png       # or wherever -o says
```

It reads the board's screen exactly as the monitor shows it and saves a 1920 x 1080 PNG on the computer. It only reads:
the sound keeps playing (tried on the board, with no underruns), and nothing needs installing on either side beyond
python3 (and the board's libX11, which its screen already uses). `BOARD=user@host` picks another board.

## Songs and the card

The engine has a card image, like the Deluge's SD card, at `~/deluq-kiosk/card.img` on the board. Each run loads the
song `SONGS/HEADLESS.XML` from it and starts it playing. That song is made from the Deluge's own blank song: 100 BPM,
two clips.

A preset whose arpeggiator has PATTERN as its note mode brings the order it plays the notes in, and a clip you duplicate keeps its
order. A preset that has no such order, or not a whole one, leaves the clip its own. Undo out of the preset browser gives each clip
its own arpeggiator settings back, also where clips share a sound. Not yet tried on the Push or the board.

You can load other songs and synths from the card with Browse: from song view the songs, from a clip its track's presets. Out of the box
the card holds only what the repo puts on it, and each time the engine starts it loads HEADLESS.XML again.
Undo (Back) out of a clip's preset browser restores its original preset even after trying several presets on a clip that
shares its original sound with another clip. Not yet tried on the Push or the board.

In the browser that puts a preset on a kit's row (the row's scene button held, and SYNTH), Undo brings back the drum the row had,
in every clip of that kit, each clip with its own sound for it, its automation, and the drum's part of the HAZE send. The browser
loads each preset as you come to it. Only choosing one (a press of the Master button, long or short) keeps it, and it then
replaces the drum in every clip of the kit. SYNTH, KIT, MIDI and CV do nothing while it is open: they change a track, and this is one row of it.
If a folder on the card can't be read, the browser closes, here and for a track's presets, and what was there before it
comes back. Not yet tried on the Push or the board.

What you play on the Push while a song loads is forgotten: pads, buttons, encoders and the touch strip. The new song starts
as it was saved, with nothing of it played late. (Passes the engine's tests; not yet tried on the Push.)

### Loading a song over work that isn't saved

Choosing a song in the song browser replaces the one that is loaded, playing or not. When work in it isn't saved, the
Push asks first, once, on its whole display. (Passes the engine's and the surface's tests, the display against the
design's pictures; not yet tried on the Push or the board.)

The title names the song: `NIGHT BUS ISN'T SAVED`, or `THIS SONG ISN'T SAVED` for one that has no file yet. Under it is
the song you chose, `TO LOAD: FOUR ENGINES`. Three choices are over the buttons below the display, each over two of
them; the buttons are lit, the pair Master would press brighter, and the third and sixth are dark.

| Choice | How | What happens |
|---|---|---|
| **SAVE, THEN LOAD** | Lower button 1 or 2, or press Master | Saves the song under a new name, then loads the one you chose |
| **LOAD ANYWAY** | Lower button 4 or 5, or turn Master to it and press | Loads. The changes are lost |
| **CANCEL** | Lower button 7 or 8, or Undo, or turn Master to it and press | Back in the browser on the same song. Nothing has changed |

- **Work** is what loading would lose: notes, automation, sounds and presets, the song's settings, a track's volume or
  pan, clips and tracks made, deleted or recorded, the arrangement. It is told by what a save would write, so an edit
  you undid is no change.
- **Performance alone never asks:** which clips play, mutes and solos, the song's volume, the tempo. With some of that
  different from the song's file, the song browser says so on the left of the Push display: `NOT SAVED:` and under it
  those of `MUTES`, `VOLUME` and `TEMPO` that differ.
- **Save never overwrites.** It saves under the song's name with the next number no file has, which the question
  shows over the first choice: `AS NIGHT BUS 2`, then `NIGHT BUS 3`. The file you loaded stays as it was. A number
  that a song saved as JSON has counts as taken too. A song with
  no file yet gets the name the Deluge fills in for a new song.
- **If saving fails, nothing is loaded.** The question stays, its title says `NOT SAVED: OVERDUBS PENDING` or
  `NOT SAVED: CHECK THE CARD` (it is full, gone or can't be written; the engine can't tell which), and CANCEL is now the choice Master
  presses. `SAVED WITHOUT A RECORDING` means the song is saved, but the card failed one of its audio clip recordings, which
  has no file, or lacks its rest. Not tried on the Push yet.
- **A hand still moving doesn't answer.** As the question opens, Master's turns are ignored until your finger lifts or
  rests for 0.3 seconds, and presses of Master for 0.4 seconds. Browse does nothing in the question. Turning stops at
  the first and last choice.
- The other Push pads, buttons and encoders do nothing while it asks. The song plays on.
- If the song browser moves to another file while the question is open, the question closes without saving or loading.
- While the engine saves, the display says `SAVING NIGHT BUS 2` and `THEN LOADING FOUR ENGINES`; while it loads,
  `LOADING FOUR ENGINES`, with `NIGHT BUS PLAYS ON` if it does. The loading screen comes for every song chosen in the
  browser, asked about or not.
- **If the new song can't be loaded** while another plays, that one plays on. A file that isn't a song at all changes
  nothing, and the browser stays open. After a damaged song you are in song view, and the song that plays is whole, with
  the work you haven't saved and your undo steps, also that of a recording that ended meanwhile. Only when memory is too
  short for both songs, as with two very big ones, do its undo steps go, and clips that weren't playing, along with their
  launch macros, and unused drums: load it again to have those back as last saved. Not tried on the Push or the board yet.
- **`SONG FILE CUT OFF`** means that the end of the song's file is missing: a copy that broke off, say. It isn't loaded, so
  that you can't save a song with tracks or notes missing over the real one. The song you had is as it was, and the file is
  left as it is: copy it onto the card again. The same goes for the next song chosen by MIDI, where a pad you hold stays held,
  and for the start song, where DeluQ then starts with an empty song. Not yet tried on the board.
- **`SONG FILE DAMAGED`** means that there are zeros in the middle of the file, as a failing card or a copy that went wrong
  leaves. It is refused as one cut off is, and the file is left as it is: use another copy of the song. `SD card error`
  means that the card itself couldn't read the file: try again, and copy what is on the card while you can. Not yet tried on
  the board.
- **`FILE MAY BE DAMAGED`** comes once a song or preset has loaded, if something in its file looks wrong: a piece of another
  file in it, say. Tracks, clips or notes may be missing. Look and listen before you save: saving over the file makes the
  loss final, so save under a new name, or load another copy. It can also be a false alarm: a name with a `<` in it looks
  wrong too, and so does one with a double quote in it, from a DX7 bank or another program, in a file that a Deluge or an
  earlier DeluQ saved: such a name came back cut short there, and what followed it in the file was lost. A file that DeluQ
  saves now keeps such a name and all after it, and a Deluge reads it as well: the name is written between single quotes.
  Only a name with both a double and a single quote in it, and a double quote in a MIDI device's JSON file, is changed:
  the double quotes become single ones. Not yet tried on the board or on a Deluge. And damage that reads like a proper song
  gives no message. If the
  song has samples that are missing as well, this is said instead of that. Not yet tried on the board.
- **`PRESET FILE CUT OFF`** is `SONG FILE CUT OFF` of a synth or kit preset. It isn't loaded, and the track, or the kit's
  row, keeps the sound it has. In the preset browser it shows as soon as you turn to such a file, and again if you choose
  it; turn on to another. Outside the browser, where Master steps through the presets, Master stops in front of it: turn
  the other way, or use the browser. A new track, or one you change from synth to kit, passes over such a file and takes the
  next preset. If the file of the preset you came from was cut off in the meantime, Back out of the browser can't always bring it back:
  the track then keeps the one you tried last. Not yet tried on the board.
- **`PRESET FILE DAMAGED`** is `SONG FILE DAMAGED` of a synth, kit or MIDI preset, and the track keeps its sound in the same
  ways; `SD card error`, too, if the card can't read the preset. One that only looks damaged loads, with `FILE MAY BE
  DAMAGED`, also when a new track takes it. Not yet tried on the board.
- **With a song playing** the new one waits for the loop's end, and the display counts: `FOUR ENGINES`, `STARTS IN 2
  LOOPS`. Turn Master for more loops or fewer. `CHANGES FROM HERE ARE LOST`: the old song can still be played with, and
  it isn't asked about again. Its volumes, [Mute and Solo](#mute-and-solo) work until the new one starts (Mute and Solo
  not yet tried on the Push).
  The position on the Push and the HDMI screen goes on meanwhile as ever, not in jumps of a second (not yet tried on
  the board).
- **What never asks:** the Deluge's MIDI command for the next or previous song in the folder, the song the engine
  starts with, and loading a preset, kit or sample.
- **Before a new song** (Shift + Browse) the same question comes, with SAVE, THEN NEW, NEW ANYWAY and CANCEL. With no
  work unsaved it is the Deluge's own: `Clear song?`, and Master for yes. A new song stops the one that plays.
  While the question is open, the MIDI command for the next song does nothing: answer first, then send it again. (Passes
  the engine's tests; not yet tried on the Push or the board.)
- The HDMI screen shows the Push's picture of the question as it shows the browser; the Deluge's own screen behind it
  still shows the song browser.

### Samples, kits and delay

Tested on a PC and on the board's processor emulated (armhf under qemu). Kits and delay are also tried on the board
(Dex j3j0pspo): a demo song (120 BPM, a TR-909 kit and four factory synths, delay on) played through the EVO 4 for
over 15 minutes with no underruns and no engine restarts, using about 27% of the audio time. The kit's samples played from the card, streamed. That run was measured, not yet listened to on the board; the
same song was rendered on a PC and listened to there (2026-12-22). Everything else below is not yet tried on the board.

- **Kits** load and their drums play their samples, as on a Deluge. A long sample isn't read whole first: it starts
  at once and the rest streams from the card as it plays, a piece (a card cluster) at a time.
  Removing an unused MIDI drum row releases a note held on it; saving also releases a still-sounding MIDI drum it removes.
  Not tried on the Push or the board yet.
- **Sampled synths** play in tune over the keyboard, with one sample or several, cut, once, looped (with loop points)
  or stretched to the note, reversed, and with speed independent of pitch or linked to it. WAV files of 8 to 96 kHz,
  8, 16, 24 and 32 bit and 32-bit float, mono and stereo are tested, also with the extensible header that ffmpeg and many
  editors give 24-bit files (a real Deluge refuses those). It can't play a WAV over 96 kHz, of 64-bit floats, compressed,
  or with more than two channels: the sample browser says "File unsupported" when you choose one, and a song or preset that uses
  one loads and is silent there, but tells you: one popup after the load, naming the first such file and how many more
  there are, for example `MISSING: Kick.wav +3` for a file that isn't on the card, or `CAN'T PLAY: Kick.wav` when the
  first one is there but refused (the count includes both kinds; a long name is cut short). It shows when the song or the
  preset has loaded, when the Deluge's own popups would show, so not after a load that failed (that shows its own error).
  It counts the samples the song's tracks, kits and audio clips use; a preset you haven't chosen isn't tried, and the
  popup in the sample browser stays the Deluge's own. A song that has no file name in a sample slot says nothing: an empty
  slot isn't a missing file. Tested on a PC; not yet tried on the Push or the board. **Loop crossfade**
  can be at most half the loop: a longer one plays as half the loop. A tiny loop, under 256 samples (about 6 ms at
  44.1 kHz), has none, since it would screech. A real Deluge with the newest firmware differs: there a loop under twice
  its crossfade has none at all, so it can click where it repeats.
- **Audio clips** play in time with the song, in the song view and in the arranger, and loop; reversed, transposed,
  muted and launched again; saved with the song. When the song isn't at the sample's own tempo, **time-stretch** keeps
  the clip's pitch and fits its length (tested from half to twice the tempo, and with the tempo changed while it
  plays); with speed linked to pitch, the pitch follows the tempo, as on tape. Not yet tried on the board.
- **A card that is late** leaves a short gap in an audio clip, which then goes on in time with the song, as soon as the card
  has caught up. Before, the clip could stay silent until its loop began again. (Passes the engine's tests; not yet tried
  on the board.)
- **Recording into an audio clip** works from another track or the mix (the clip's track set to record from it): it
  lasts the bars it was recorded for and plays back in time, rests and all: a track that is silent for a while, because it rests,
  is muted, has its clip off or waits for another that is soloed, is recorded as silence. You get what you hear of the track. With no
  tempo set yet, the time before the first note counts too: the take, and so the tempo, is as long as from one press of Play to the
  next. DeluQ has no audio input yet, so a clip that records from
  the line in, the mic or USB records silence; it does no harm. Not yet tried on the board.
- **A song saved while an audio clip records** has that recording when you load it again, all of it, as you heard it when it was
  over: as long, in its place, and at the tempo it set. That goes for a first take in song view, one that went on past the clip's bars,
  one in the arranger, one that sets the song's tempo, and an overdub into a clip that already has a recording (whose automation
  goes, as it does when you overdub); also with swing, with the tempo changed while you recorded, and to another machine's clock.
  - **Stopped early:** press Play to stop, load another song or delete the track that is recorded, and the recording ends there. If a
    song you saved has it, it stays in the clip: in time as far as it goes, and silent for the rest. So does one that the card got
    too full for, or that the card failed (each save says that it lacks some of it). Undo takes it out of the clip; the song you saved
    has it all the same, with all the rounds it went on for. A recording that no saved song has is dropped, as on the Deluge, and an overdub that
    didn't get to its end leaves the clip the recording it had.
  - **If the power goes** while you record, the song you saved has the first take up to its last 5 seconds. Its length is worked out
    from that at the song's tempo, so with swing or another machine's clock it can be a little off. An overdub that was cut off is
    not in the clip, which plays what it had, and the screen says `NOT FINISHED:` and the file's name.
  - **If an overdub's file isn't there** when you load the song, the screen says `MISSING:` and its name, and the clip plays what it had
    before. The song keeps the overdub's name when you save it again: put the file back, load the song, and the clip has it.
  - **What the song can't have** is what you did to it after the save: a knob you turned while recording, or a tempo you changed.
    Save once more for those.
  - **An overdub over several rounds:** what the clip had plays once a round, at its own speed, for as long as you record. (On the Deluge it
    gets slower with every round, and the overdub has it so.)
  - **Two audio tracks that let the same track through**, as two empty samplers or loopers set to record it do: you hear it from both, so
    louder, at its own speed. (On the Deluge it runs twice as fast.)
  - **Undo an overdub** that got to its end, and the clip has back what it had: the recording, where it starts, its automation and its
    name.
  - **Another preset, or another kind of track, while a track is recorded:** the recording goes on with whatever the track plays then. A
    MIDI or CV track makes no sound here, so it is recorded as silence.
  - If the recording couldn't be put in the song, or the card failed while recording, each save says so
    (`Song saved, but error moving temp files`, or `SAVED WITHOUT A RECORDING` in the question before a load), until you clear the
    clip. After a restart only what the card got is left: each time you load the song, the screen says `NOT FINISHED:` and the
    recording's name, and a save is as good as any again.
  - If only the note of how long the recording became couldn't be written, the screen shows a card error once. Save the song again, and it
    has that right.
  - **Collect Media** copies a recording that is over, though the card may still be busy with it. While one goes on the screen says
    `Recording goes on: collect again after it`.
  - A real Deluge that loads a song saved during a recording plays an overdub, a take in the arranger and one that set the tempo
    differently: the overdub isn't in the song, the take is one tick long, and the tempo is the one from before. Save the song once more
    in DeluQ before you take it there.

  Tested on a PC; not yet tried on the board.
- **Delay and reverb** work on a synth, and ring out after the notes end. (Delay is tried on the board; reverb is
  not yet.)
- **Wavetable and DX7 synths** load and play, in a song or as a synth preset, every DX7 algorithm and engine mode
  included. Heard once, in a song rendered by the board's build (2026-12-23); not yet played on the board. In the voice
  benchmark the board held 100 DX7 voices on the Modern engine, 68 on the more faithful MkI engine, and 140 wavetable
  voices, with filters off and without the sound card (`docs/benchmarks/voices.md`).
- **Eight bell sounds** are on the card, in `SYNTHS/BELLS`, written for DeluQ on the DX7 engine: `B01 GLASS BELL`,
  `B02 TUBE BELL`, `B03 MUSIC BOX`, `B04 KALIMBA`, `B05 MARIMBA`, `B06 BRONZE BOWL`, `B07 TINE PIANO` and
  `B08 METAL HIT` (a clang without a clear note). Load one as any synth preset. A harder hit is louder and brighter, and a
  note rings on after you let it go. Eric has heard them in clips made on a PC; not yet played on the board.
- **Choosing a sample for a synth** in the browser finds the sample's pitch and tunes the synth to it, as on a Deluge.
  Not yet tried on the board.
- **Loading or saving while a song plays:** the samples that are playing are read from the card first, and the sound
  goes on while a song, kit or synth is read or saved, as on a Deluge. Pads, buttons and encoders wait for each read or
  write of the card to end, so on a slow card they can feel late for a moment. A save waits for the card however long it
  takes. Not yet tried on the board.
- **A song file that lacks a clip's parameters,** as an old one or one another program made can, loads: the clip takes its
  track's parameters, or a new track's. A Deluge would likely freeze on it with E412. Not yet tried on the board.
- **A song, kit or preset that there isn't enough memory for** isn't loaded: the screen says "Insufficient RAM", and the file
  stays as it was. It is never loaded with a name, a sample's file or a sound missing. (Tested on a PC; not yet tried on the board.)
- **Another synth or kit for a track, a new drum, or a folder of samples made into a kit, that there isn't enough memory for** isn't
  tried: every clip of the track keeps the synth or kit it has, and the screen says "Insufficient RAM". (Tested on a PC; not yet
  tried on the board.)
- **Memory runs out as on a Deluge:** when the memory for samples is full, the engine frees pieces of samples that
  aren't playing, and reads them from the card again when they're next needed. The engine has more memory in effect
  than a Deluge (see [Known limits](#known-limits-and-quirks)), so a song that runs out on a Deluge may not here.

### Compared with a real Deluge

42 clips that a real Deluge exported were exported again by DeluQ's engine and compared, sample by sample. The
differences we could trace come from the firmware (the Deluge had 1.2.1, DeluQ follows the newest); others are random by
design, as noise is. With the older firmware's behavior put back for the test, 13 of the clips were the same in every sample. One difference
you could notice playing: the newest firmware starts each note up to 3 ms later than 1.2.1. DeluQ doesn't: it starts them
as 1.2.1 did ([How the engine renders](#how-the-engine-renders)).

This was done offline on a PC, with the board's processor emulated: it says nothing about the board, its sound card or
playing live, and nobody has listened to the clips side by side. The recordings are from
[webluge](https://github.com/tamlyn/webluge) by tamlyn. All the figures:
[docs/benchmarks/hardware-compare.md](https://github.com/ericdahl-dev/DeluQ/blob/master/docs/benchmarks/hardware-compare.md).

### Factory sounds and your own song on the card

Tried on the board: a deploy with the factory content and `SONGS/DEMO.XML` as the start song ran, and the board boots
into that song (see [Samples, kits and delay](#samples-kits-and-delay)).

The deploy can add a folder of your own to the card: Synthstrom's factory kits, synths and samples, and songs. The
folder stays outside the repo (the factory content is Synthstrom's, all rights reserved, and is never committed).

The factory kits and their samples play on the board ([Samples, kits and delay](#samples-kits-and-delay)); sampled
synths and audio clips are tested, but not yet tried there. A start song that ends the engine crash-loops: the service
starts it again every 5 s, each time loading the same song, with no sound and no Push. Only
`./hdmi-kiosk.sh desktop` gets out of that; then deploy again with another start song, or without `DELUQ_START_SONG`.
Without a deploy like this, the board starts from the repo's own song; load a kit song with Browse.

1. Make a folder laid out like a Deluge SD card, for example `~/deluq-card-extra` with `KITS`, `SYNTHS`, `SAMPLES`
   and `SONGS` in it. The factory content is on Synthstrom's site: synthstrom.com, the Deluge product page,
   Downloads. Unzip it into the folder.
2. Put your song in the folder's `SONGS`, for example `SONGS/DEMO.XML`.
3. From the development machine, in the repo:

       DELUQ_CARD_EXTRA=~/deluq-card-extra DELUQ_START_SONG=SONGS/DEMO.XML ./hdmi-kiosk.sh kiosk-only

   The song you name is written onto the card as `SONGS/HEADLESS.XML`, so it is the one the engine plays at start.
   Leave out `DELUQ_START_SONG` to keep the built-in song.

What to know:

- **Order on the card:** the repo's card first, then your folder, then the start song. A file in both the repo's card
  and your folder is your folder's. If your folder has its own `SONGS/HEADLESS.XML`, that is the start song, unless
  `DELUQ_START_SONG` names another.
- A start song or folder that isn't there stops the deploy at once, before anything is built, saying which. So does
  a start song path that starts with `/` or holds `../`, the root folder, or a folder inside the repo.
- The folder is copied to the build machine (the devvm's `~/deluq-card-extra`) with rsync, so after the first time
  only what changed is sent. Links in it are copied as the files they point to. Left out: a Mac's `.DS_Store`, `._*`
  files and `__MACOSX` folders, and a `tools` folder at the top of your folder (for your own scripts).
- **Size:** the card image is 192 MB, or as big as the folder needs with 64 MB free for saving songs. With the factory
  content (about 420 MB, 819 files) it is about 516 MB, with about 78 MB free: room for some 2,300 more songs (each
  small file takes 32 KB). The card is laid out in 32 KB pieces, as a Deluge's own is, so several long samples can
  stream from it at once without cutting out. Not yet tried on the board.
- **Deploy time, and the music meanwhile:** the engine plays on while a `kiosk-only` deploy copies the new engine and card,
  and only stops at the end, to start again as the new one. The deploy sends only what changed since the card on the
  board, and slowly. Expect about 3 minutes for a 516 MB card with small changes, and
  up to about 8 when most of it is new. It prints how long
  the copy took. **Not yet tried on the board.** A big copy over the Wi-Fi no longer makes the sound late: 640 MB at full speed
  while the song played, with nothing late ([The board's tuning](#the-boards-tuning)).
  - In a hurry: `DELUQ_COPY_SPEED=4 ./hdmi-kiosk.sh kiosk-only` copies four times as fast, and
    `DELUQ_COPY_SPEED=0` as fast as it goes.
  - It needs `rsync` on the board (`sudo apt install rsync`). Without it the deploy says so and copies the whole card at
    full speed, as before.
  - After the copy, the board compares the old card with the new one and the shared folder, file by file, while the engine plays:
    about 1 to 2 minutes more at the usual speed. The engine is then silent for its stop, a moment for the swap (well under a second
    on a PC), and its start. (Not yet tried on the board.)
- **Room on the board:** the new image is unpacked beside the old one before it replaces it, so the board's home
  folder needs the new image's size free plus 100 MB (about 620 MB with the factory content; the board has about
  15 GB). The deploy checks first and stops, copying nothing, if there isn't room. A copy that fails partway is
  cleaned up, and the old card and engine play on.
- **Each `kiosk-only` deploy replaces `~/deluq-kiosk/card.img`.** With [the shared folder](#the-shared-folder-on-your-network)
  installed, what you save on the board is already in the share, and the next start puts it back on the new card. The deploy
  makes sure of it: with the engine stopped it compares the contents of every file, also of one saved in the last
  second, and puts what only the old card has into the shared folder. If the folder has another version of it, the newer
  keeps the name and the other is beside it as `.bak`.
  The card the deploy replaced is also kept, one deploy back, as `~/deluq-kiosk/card.img.prev`. Without the shared
  folder, copy the image off first (`scp arduino@<board>:deluq-kiosk/card.img .`) and take the song out with mtools
  on a machine that has it (the devvm does: `mcopy -i card.img ::SONGS/MYSONG.XML .`).
- **The settings on the card stay** (its `SETTINGS` folder): the deploy carries them over to the new card. See
  [Where they are kept](#where-they-are-kept).
- **No deploy deletes the only copy of a file.** What is only on the old card goes into the shared folder, a folder you added to the
  card yourself and the recordings of a song not yet saved (`SAMPLES/CLIPS/TEMP`) too. Those two stay there: the engine
  doesn't copy them back to the card. If something can't go into the shared folder (there is none, or it is full),
  the deploy names it, and the next deploy doesn't delete that `card.img.prev` but sets it aside as
  `card.img.keep-<date>`, saying what only it has. Those stay until you delete them; each is as big as the card. (Not yet
  tried on the board.)
- **If a deploy goes wrong,** the old card and engine are as they were, or back in place, and the engine is started again. Once the
  engine is stopped the board does the rest by itself, so a lost connection or a closed laptop doesn't leave it silent:
  `~/deluq-kiosk/deploy.log` on the board says how it went. (Not yet tried on the board.)
- **Back to the version before:** `./hdmi-kiosk.sh back`, or over ssh alone,
  `ssh arduino@<board> sh deluq-kiosk/hdmi-kiosk-board.sh back`. The card and engine before the last deploy are in place again,
  with that card's settings, and what you saved since goes into the shared folder first. A second `back` undoes it. It goes back one
  deploy, and needs one deploy with this in it first. If even that fails, by hand on the board:
  `sudo systemctl stop deluq-engine; cd ~/deluq-kiosk; mv card.img card.img.new; mv card.img.prev card.img; mv deluq.prev deluq; sudo systemctl start deluq-engine`.
  (Not yet tried on the board.)
- Names that differ only in upper and lower case (`Songs` and `SONGS`) are the same folder on the card.

### The shared folder on your network

Not yet tried on the Push or with the engine on the board: the folder is installed on the board and a computer on
the LAN can connect, read and write it (tried as a guest from an iPhone's Files app), but the engine that syncs it (the copying described below) is built and
tested on a PC only, and waits for the next `kiosk-only` deploy. The Setup + Browse sync is not yet tried on the Push.
Not yet tried from a Windows PC.

The board shares a folder, `deluq-share`, on your home network (SMB, as a NAS does). It has the card's folders,
and `RECORDINGS`. Drop songs, sounds and samples there from your computer, and the engine copies them onto its card.
What you save on the board comes back into the folder.

| Folder | What goes in it |
|---|---|
| `SONGS`, `SAMPLES`, `KITS`, `SYNTHS` | As on a Deluge's card. |
| `PATTERNS` | Note patterns, saved from a clip. |
| `MIDI` | MIDI track presets. |
| `MIDI_DEVICES` | MIDI device definitions (in `DEFINITION`). |
| `DX7` | DX7 banks: `.syx` files of 32 voices, or of one. Folders in it are fine. |
| `RECORDINGS` | WAV takes and bounces. These stay in the folder. |

The engine makes the ones that are missing when it starts. `PATTERNS`, `MIDI`, `MIDI_DEVICES` and `DX7` are new here,
and not yet tried on the board. The first deploy with them puts what was already in those four on the card into the folder, as the engine before it
never copied them there.

**A DX7 bank:** put it in `DX7`, and sync (below) or restart the engine. Then, in the menu of a synth whose oscillator
is a DX7, open DX7 SOURCE, then LOAD DX7 .SYX FILE, and choose the file and a voice. A file that is no DX7 bank, or a
damaged one, is refused with a popup ("error: invalid length", say). A bank with a wrong checksum still opens, as on a
Deluge.

Voices from a bank sound closer to a DX7 here than on a Deluge with the same firmware, which misreads two parts of
them: vibrato (the LFO's wave and pitch sensitivity) and how the high notes fade (the right scaling depth). A song or
preset saved from a bank before this was mended, here or on a Deluge, keeps the wrong values: load the voice from the
bank again and save. Not yet tried on the board.

**DX7 sounds with a deep vibrato change with this version:** songs and presets you already have, too. Above an LFO pitch
depth of 50 the vibrato used to get weaker, down to none at 99; now it gets deeper all the way. Not yet tried on the
board.

A DX7 sound's vibrato now starts at the same place in its swing each time you load the song or the preset. It used to
start where the last sound had left it, except in the first song after the engine started. Not yet tried on the board.

**Connecting:**

- **Mac:** DELUQ shows in the Finder's sidebar under Network. Or Finder, Go, Connect to Server, and
  `smb://Q.local/deluq-share` (`Q` is the board's name; `smb://<board>/deluq-share`, with the board's address, works
  too).
- **iPhone or iPad:** Files, the three dots, Connect to Server, and `smb://<board>/deluq-share` (the board's name or
  address). Connect as Guest. Tried, with the folders it had then: it shows `SONGS`, `SAMPLES`, `KITS`, `SYNTHS`,
  `RECORDINGS` and `SYNC-LOG.TXT`.
- **Windows:** `\\<board>\deluq-share`, with the board's address, in File Explorer's address bar. DELUQ under Network, or
  `\\DELUQ\deluq-share`, should work too (not yet tried).
- **No password:** the share is open to guests, because it is meant for a trusted home network. Connect as Guest, or
  with no user name. **Caution:** anyone on your home network can read and write this folder.
- **To turn the password back on** (developers): run `DELUQ_SHARE_GUEST=0 ./hdmi-kiosk.sh share`. The share then has its
  own user name and password, in your password manager (the password is the Doppler key `DELUQ_SMB_PASSWORD`), and
  guests are turned away. Running `./hdmi-kiosk.sh share` again turns guest access back on.
- Only the home network can connect: the board's Wi-Fi address on the LAN. Not over Tailscale, not over IPv6.

**What is copied, and when:**

- **Onto the card, when the engine starts:** new and changed files in the folder (but for `RECORDINGS`)
  are copied onto the card before the start song loads. A big new folder holds the start-up while it copies;
  the log says how far it is once a second.
- **Onto the card, when you ask:** stop the song, hold **Setup** and press **Browse**. The popup says "Syncing", then
  what happened. While the song plays (or records, or a browser is open) it says "Stop to sync share" and copies
  nothing.
- **Into the folder, right away:** a song, synth, kit, note pattern, MIDI preset, device definition or
  recording you save on the board is copied into the folder a
  moment after it is saved. Saves waiting when the engine stops are copied first. If a computer has the folder's copy open
  for writing, or changed it in the last few seconds, the save is tried again after 10, 20 and 40 seconds. If it still
  isn't there then, or can't go for another reason (two folders whose names differ only in case, a newer version from the
  computer, no share folder), the popup says "Not copied to share" once; the next full sync settles it. If you delete the
  song from the card before it got into the folder, the popup says so too: the folder then has the version before that save,
  if any (tested on a PC, not yet tried on the board).
- **A slow disk under the folder**, or one that hangs, doesn't hold the instrument up while you play: the copy goes on
  once the disk answers, and saves wait for it. Only the engine's start waits for it as long as it takes. Its
  stop gives up on a disk that hangs after 10 seconds, or 45 in all; what was saved last is copied at the next start
  (tested on a PC, not yet tried on the board).
- `RECORDINGS` stays in the folder: big recordings never go onto the card. Live WAV takes (hold **Setup**, press
  **Record**; see [Recording what you hear to a WAV file](#recording-what-you-hear-to-a-wav-file)) and bounces land
  there, written straight into the folder; a take shows there once it is finished. The Deluge's own recordings
  (`SAMPLES/RECORD`, `SAMPLES/RESAMPLE`) come into the folder with `SAMPLES`.

**The rules:**

- **Nothing is ever deleted,** on either side. A file you delete in the folder comes back from the card at the next
  sync, and the other way round. To get rid of a file, delete it in both places.
- **Changed on one side only:** that side's copy goes to the other. Before replacing a file, sync checks its contents,
  not just its size and time. If the file it would replace also changed, sync keeps that version as a `.bak`.
  Whatever you save on the board counts as changed, also if the power went before it was copied into the folder, or the
  board's clock is wrong. For that the first start after this update reads the whole card once, while the song plays
  (tested on a PC, not yet tried on the board).
- **Changed on both sides:** the newer one wins, and the other is kept beside it in the folder as `NAME.XML.bak`
  (then `NAME.XML.1.bak`, ...). `.bak` files stay in the folder; they never go onto the card, and the Deluge's
  browser doesn't list them. They aren't cleaned up for you. If sync can't secure the card's backup on disk, it leaves
  the card file alone and says so in the log. If a client replaces the folder's file just as an export goes into place,
  the client's version is kept as a `.bak`. If the power goes in the middle of that, the next sync brings the folder's
  version back as a `.bak`; one whose name isn't known any more is called `RECOVERED.bak`. A version that is there already,
  as the file itself or as one of its `.bak` files, isn't kept a second time (tested on a PC, not yet tried on the board).
- **After a deploy** (a new card image): the folder's copy of a file wins over the new card's, so a deploy never rolls
  back what you saved. The exception is the start song, `SONGS/HEADLESS.XML`: the one you deployed wins, and the
  folder's old one is kept as `SONGS/HEADLESS.XML.bak`. A file that sync has to leave the first time, because the card
  is full or it is still being copied in, keeps this rule at the next one. It holds only until the engine has started on the
  card once. If that start couldn't write the sync's record (the folder's disk was full, or the folder wasn't there), the next
  one takes what differs on the card for something you may have saved: what is dated after the first start wins if it is
  the newer, the folder's copy wins over the rest, and the other is kept as a `.bak` either way. The card's start song
  still wins, also after `./hdmi-kiosk.sh back`: the card that is back starts with its own, and the folder's is kept as a
  `.bak`. (Tested on a PC, not yet
  tried on the board.)
- **Left as they are, and listed in the log:**
  - a file still being copied in (changed in the last few seconds, or still open for writing on the computer, however
    long it pauses), or changed while it syncs, even with the same size and time as before (you pressed Play during a sync,
    say, and copied another version in while the song played): the next sync takes it (the same size and time: tested on a
    PC, not yet tried on the board);
  - a song, synth, kit, note pattern, MIDI preset, device definition or sample (WAV or AIFF) whose end is missing, because a copy into the folder broke off (the computer
    went to sleep or lost its Wi-Fi): the card keeps its good one. Copy the file into the folder again, and the next sync
    takes it. A sample is told by the lengths in its header. If they are odd, as some recorders leave them, it is copied.
    A sample that has its full size, but silence where the rest should be, isn't noticed (tested on a PC, not yet tried
    on the board). A song or preset with nothing in it counts as one whose end is missing. One
    on the card, a sample too, doesn't go over the folder's good one either: it is treated as a damaged one there;
  - a song or preset that is damaged for certain, with zeros where text should be: it never replaces the other side's. One in
    the folder stays there; copy a good one in again. One on the card is copied into the folder as a `.bak`, and the next
    sync brings the folder's good one back onto the card. A song or preset that only may be damaged is copied, and if the
    one it replaces looks good, that is kept as a `.bak` (tested on a PC, not yet tried on the board);
  - a file the loaded song uses (a sample it plays, also one that Collect Media put in the song's folder): never replaced
    under the song. That holds after you save the song too, until you load it again (this last tested on a PC, not yet tried
    on the board);
  - names the card can't hold (characters such as `: * ? " < > |`, letters outside plain ASCII) and names that
    differ from another only in upper and lower case, at any folder level, on both a full sync and an export after a save;
  - links (symlinks), hidden files, and a Mac's `.DS_Store` and `._*` files.
- **A sample you replace in the folder** is the one the next song or kit you load plays, once it is on the card. No restart
  is needed (tested on a PC, not yet tried on the board).
- **The power may go at any moment of a sync:** the card's other files and folders stay whole, also while new folders are made
  on it (tested on a PC with the moments the power could go, not yet tried on the board).
- **Card full:** the copying stops, and no half-copied file is left on the card. The card has 64 MB free beyond what
  the deploy put on it; more samples than that need a bigger card image (a deploy with them in the extra folder).
- Folder names match in any case: `Songs` in the folder is the card's `SONGS`. Installing the share again keeps the names that
  are there.
- `SYNC-LOG.TXT` in the folder lists every file each sync copied, kept as .bak, or left, and why. It is cut back when
  it grows past 64 KB. The folder also holds a hidden `.deluq-sync`, the sync's record of what it last saw: leave it.

**Popups:**

| Popup | Meaning |
|---|---|
| Syncing | Copying onto the card. |
| Share: nothing new | Nothing to copy. |
| Share: 12 copied | Copied 12 files onto the card or into the folder. |
| Share: 9 copied, 3 skipped: in use | 3 files the loaded song uses were left. |
| Share: 9 copied, 3 skipped: bad name | 3 names the card can't hold were left. |
| Share: 9 copied, 3 skipped: cut off | 3 songs, synths, kits or samples whose end is missing were left: copy them into the folder again. |
| Share: 9 copied, 3 skipped: damaged | 3 songs or presets that are damaged were left (not yet tried on the board). |
| Share: 9 copied, 3 skipped: see log | Left for several reasons, or changed while syncing; `SYNC-LOG.TXT` says which. |
| Share: card full, 9 of 12 copied | The card filled up. |
| Share: 4 copied, 2 old kept as .bak | Changed on both sides: the older ones kept as .bak. |
| Stop to sync share | Asked while the song plays. |
| No share folder | The engine has no shared folder (not installed). |
| Share: sync failed, see log | A read or write failed. |
| Not copied to share | A save stayed on the card only, or was deleted there before it was copied; what is on the card is copied at the next full sync, once nothing is in its way (`SYNC-LOG.TXT` says what was). |

At start-up a popup shows only if something was copied, kept or left. Saves going into the folder show no popup
(the Deluge's own SAVING is the sign), only "Not copied to share" if one fails.

**For developers:** `./hdmi-kiosk.sh share` installs or updates the folder on the board (Samba and its Mac and
Windows discovery; open to guests by default, and with `DELUQ_SHARE_GUEST=0` the password goes from Doppler to the board
on stdin, never on disk); run it again any time.
`./hdmi-kiosk.sh share-remove` takes it away again; the packages and `~/deluq-share` with your files stay, and it
says how to delete them. `./hdmi-kiosk.sh status` shows it. The engine finds the folder through the service's
`DELUQ_SHARE` (set by `kiosk-only`); without it, nothing syncs.

## The Deluge's settings

The Deluge's settings menu works as on a Deluge: what you set there is saved when you leave the menu, and is still set
after a restart. (Not yet tried on the board or the Push; tested on a PC.)

1. In song view or a clip, hold **Shift** and press the **Master button**. The settings menu opens on the Push display
   and the HDMI screen.
2. Turn the Master encoder to an item and press the Master button to open it. Turn to change a value.
3. Press **Undo** (the Deluge's BACK) until you are out of the menu. Leaving it saves everything. The song plays on.

Global MIDI commands you learn outside the menu (Play, Record, Loop and the rest) are saved too, as on a Deluge.

### Where they are kept

- **Most settings**, those a Deluge keeps in its flash memory: in `~/deluq-kiosk/settings.flash` on the board, beside
  the card. **A deploy leaves this file alone**, though it replaces the card. It is written a moment after you leave
  the menu, away from the audio, and always whole: if the power goes during a save, you have the old settings or the new
  ones. The log says `settings: saved to ...`, or `settings: NOT saved to ...` and why (a full disk, say).
- **Community features, MIDI devices, MIDI Follow, mic velocity, the performance view's defaults and favorites:** on
  the card, in `SETTINGS`, as on a Deluge. **A deploy keeps these too:** it carries the folder over from the old card to
  the new one, with the engine stopped, all of them or none, and prints `card settings: kept ...` with the files' names. There is nothing
  for you to do. (Not yet tried on the board; tested on a PC.)
  - A file that is damaged or cut short stays behind, and the deploy says which: the engine starts with its defaults for
    it. Settings that can't be read never stop a deploy: the new card is then as built, and the old one is kept
    (`card.img.prev`, then `card.img.keep-<date>`).
  - The shared folder doesn't copy `SETTINGS`.
  - If your own folder for the card (`DELUQ_CARD_EXTRA`) has a `SETTINGS` folder, the board's files win over the same
    ones in it. To use your folder's instead, deploy once with `DELUQ_KEEP_SETTINGS=0`.

With no settings file, or a damaged one, the engine starts with the Deluge's defaults; the log says which
(`settings: no file ... yet`, `settings: ... is damaged`).

### Back to the defaults

In the settings menu: ACTIONS, RESET SETTINGS, then what to reset (the flash settings, community features, MIDI Follow,
MIDI devices, or all of them), then OK.

If the menu can't be used, delete the file and restart the engine, from the development machine:

    ssh arduino@<board> 'rm deluq-kiosk/settings.flash && sudo systemctl restart deluq-engine'

That file doesn't hold the settings on the card. To reset those without the menu, deploy once with
`DELUQ_KEEP_SETTINGS=0` in front (and `DELUQ_CARD_EXTRA` and `DELUQ_START_SONG`, if you use them):

    DELUQ_KEEP_SETTINGS=0 ./hdmi-kiosk.sh kiosk-only

### Settings that do nothing here, or need care

- **CV, gate and trigger clock** are saved but do nothing: DeluQ has no such jacks. The same goes for **USB audio** (the
  board is no computer's sound card), **pad brightness** (the Push's pads keep their own) and **mic velocity** and input
  monitoring (there is no mic or line in).
- **Startup song** does nothing: DeluQ always starts with the card's `SONGS/HEADLESS.XML`.
- **Community features, Emulated Display:** leave it at the hardware display. The others show the Deluge's
  seven-segment display, which the Push and HDMI screens can't draw: they stop changing. A restart of the engine brings
  the screen back, whatever was saved.
- **MIDI thru:** leave it off if your MIDI setup sends anything back; see [Echoes and sysex](#echoes-and-sysex).
- **Community features, LCXL Mute/Solo LEDs:** lights the mute and solo buttons of a Novation Launch Control XL (MK1 or
  MK2) from MIDI Follow, as on a Deluge. See [MIDI out](#midi-out). Built and tested on a PC with a stand-in port; not yet
  tried on the board, nor with the controller itself.
- **Fill and once colors** (in the PADS menu) don't come back as you set them: once settings have been saved, a restart
  gives fill the color once had (magenta, if you never set either), and once is magenta. That is a fault in the Deluge's
  own firmware.

## Stereo width, master glue and limiter

Three ways to finish a mix, from the Deluge's own firmware. All are off (or at 0) until you use them, and a song that
doesn't use them sounds as it did. (Tested on a PC; **not yet tried on the Push or the board.**)

### Stereo width

WIDTH narrows or widens the stereo image of a synth, a kit row, a kit, an audio clip or the whole song. At 0 it
changes nothing; at -25 both channels are the same (mono); at +25 the sides are twice as loud. What you hear in mono
stays the same at any width.

1. **For the song:** in song view press the **Master button**, turn the Master encoder to MASTER and press again.
   LEVEL, PAN and WIDTH are side by side: press **lower-row button 5** (the Deluge's MIDI), under WIDTH.
   **For a synth or a kit row:** press the Master button in its clip, open MASTER, press **Layout** for the second
   page, where WIDTH is the first item. For a whole kit, turn Affect entire on (**Shift + Device**) first; WIDTH is then
   the third item of its MASTER menu, as in the song's.
2. Turn the Master encoder.

It is saved in the song, and in a synth or kit you save. A Deluge with older firmware ignores it. Widening a sound that
is panned to one side puts some of it, inverted, in the other channel.

### Master glue and master limiter

- **Master glue** is a gentle compressor on the whole song, after the song's own
  ([The song on the Device page](#the-song-on-the-device-page)). It turns the mix down by 1 dB for each
  2 dB over -10 dBFS, and everything up by 2 dB, so quiet passages get a little louder.
- **Master limiter** keeps the mix under -0.5 dBFS, so it can't clip, with no delay. The red over boxes on the HDMI screen
  still show, since each is about one track before the limiter.

Both have fixed settings: they are only on or off. To switch one, open
[the settings menu](#the-deluges-settings) (Shift + Master button), then COMMUNITY FEATURES, near the end of the list:
turn to MASTER GLUE or MASTER LIMITER and press the Master button. Press Undo until you are out.

**They belong to the instrument, not the song:** every song you play goes through them until you switch them off. They
are kept on the card, so a restart keeps them, and so does a deploy. A WAV you record has them in it, as has
a bounce made from that card.

## Warble LFOs and envelopes 2 to 4

Parts of the Deluge's firmware that work differently from before, also in songs you already have. (Tested on a PC; **not
yet tried on the Push or the board.**)

**An LFO whose shape is WARBLER** is back to what it was before December 29, 2026: the faster it runs, the less it moves. The
Deluge's firmware had made it move as far at every rate, and has taken that back.

**A song or preset that wasn't saved since December 29, 2026** sounds as it did when you made it. (In between, DeluQ played its
WARBLER LFOs about 2 to 10 times too deep.)

**A song or preset saved in between, with a WARBLER LFO that is patched to something, is now too shallow.** It loads
without a word, and nothing makes up for it:

- **An older one that was only loaded and saved again:** loading turned its depth down, and the save kept that. Its warble
  moves about half as far as you made it at 1 to 2 times a second, a third at 5, a fifth at 15 and a tenth at 140.
- **A warble you set by ear in between:** it was set for the deeper LFO. It now moves about half as far at once every two
  seconds, a fifth at 1 to 2 times a second, a sixteenth at 5 and a fortieth at 15.

To put one right, turn up the depth of what the LFO is patched to and save. A fast one may not get as deep as it was even at the
most, as the LFO itself moves less. To find them: such a file has `warbleVersion="2"` in it. Saving it again changes that to
`warbleVersion="0"` without changing the depth, so look before you save. This is the LFO's shape; the modulation effect of
that name is next, and hasn't changed again.

**The modulation effects WARBLE and DIMENSION** are now about as loud as the others. They were up to 5 dB (WARBLE) and 2 dB
(DIMENSION) louder. A song or preset saved before this is turned up by as much when it is loaded, in the volume of the
sound, kit, audio track or song that has the effect, so its level stays within about 0.2 dB. Two exceptions:

- **A volume that is already high can't go up enough.** WARBLE with no feedback needs the volume at 37 or under, DIMENSION at 44 or
  under. From 40 WARBLE comes out about 1 dB quieter than it was, and from 50 it is 5 dB, DIMENSION 2 dB.
- **On a whole kit or the whole song,** the reverb of what is in it goes up with the volume: by up to 5 dB with WARBLE, 2 dB with DIMENSION.

**Envelopes 3 and 4 now release** when you let go of a note, as envelopes 1 and 2 do. Before, they stayed at their sustain level
until the note had faded out. And envelopes 2 to 4 now release with their RELEASE at 50 too: very slowly, where they used to
hold. A sound that has one of these patched to something, and a volume release long enough to hear it, ends differently.

**A sound whose low-pass filter is all the way open** is a hair brighter at the very top: nothing below 8 kHz changes, and the
part from 16 to 20 kHz is about 2 dB louder. The firmware no longer runs a filter that has nothing to do, and even wide
open it took off a little there.

**A track with its bass or treble turned** starts each time without what its EQ last held. While a synth, a drum, a kit or an audio track was
silent its EQ stood still, and the next note came with a thump left from the one before. You hear it where the bass frequency is turned far down.

**A mono, legato or auto synth with a ladder low-pass** (12 dB, 24 dB or drive) keeps its filter right when a new note takes over
from one that still sounds. Before, one of the filter's inner settings was lost at that moment, until the cutoff or
the resonance next moved, so a resonant sound was a few dB off in places from its second note on. A song with such a sound changes.

**A kit's drum with a compressor of its own** recovers in a rest. Before, the compressor stopped letting go about a third of the way from the end, and
a soft hit long after a loud one was still turned down for it.

**A high-pass filter with its resonance above about 26** no longer clicks at the start of each note. And a ladder
filter with some resonance now clips when it is driven past full scale, where it crackled.

**A kit or an audio track with a filter, or with DECIMATION,** starts each time without what it last held. While nothing of the
track sounded, these stood still, and the next drum, however quiet or late, let out the ring of the one before. You hear it where the
track's filter has its resonance up and the beat has gaps: the old ring is gone. A track that never falls silent sounds as it did.

**A synth, or a kit's drum, with DECIMATION of its own** starts a note after a silence without a click left from the end of the last one. You hear it
where notes are cut off short and the decimation is turned up far. The notes themselves sound as they did.

## A new synth from a list

Shift + lower-row button 3 (the Deluge's SHIFT + SYNTH), in a synth, MIDI or CV clip or an empty kit clip, used to make a new
synth at once. Now it opens a list, SYNTH MODE. (Tested on a PC; **not yet tried on the Push or the board.**)

1. Turn the Master knob to SUBTRACTIVE, DX7, FM, COMPLEX or PHYSICAL. DX7 and PHYSICAL are there while their engines are
   switched on in COMMUNITY FEATURES.
2. Press the Master button: the synth is made, in place of the one the clip had, as before. DX7 opens its menu too, to
   pick a patch.
3. Or press Undo: nothing is made.

**For one row of a kit:** hold the row's scene button while you press Shift + button 3. The list is the same, and the new synth
becomes that row's sound, with a drum's envelopes. An empty row's scene button gives it a row of its own. You can let go of it
once the list is up. This can't be undone. If there is no memory for it, the screen says "Insufficient RAM" and the kit stays as it was.

FM1-8P, 303 and DeluQ's other synths aren't in this list: make a SUBTRACTIVE synth, then choose one in its MASTER menu, or load a preset.

**A new synth is quieter than before,** so that a loud chord doesn't clip, and velocity moves its volume less. It started at
volume 40 in every mode; now at 32 (SUBTRACTIVE, 4 dB quieter), 19 (FM, 13 dB), 26 (COMPLEX, 7 dB), 35 (PHYSICAL, 2 dB) or 30
(DX7, 5 dB). Your songs and presets keep the volume they have.

## The physical synth's exciters

The Deluge's PHYSICAL synth mode (a preview, as on a Deluge) makes a sound by setting a string, bar, bell or drum
ringing with an exciter. Switch on PHYSICAL ENGINE in COMMUNITY FEATURES first; then PHYSICAL is one of the modes in a
synth's MASTER menu, and in [the list for a new synth](#a-new-synth-from-a-list). (Tested on a PC; **not yet tried on the Push or the board.**)

The exciter is the oscillator's TYPE. Besides PLUCK, STRIKE and NOISE there are now two that follow the note's pitch:

| Exciter | What it is | TIMBRE, from -25 to +25 |
|---|---|---|
| NOISE | A steady breath or bow of noise | Below 0 sparser, down to scattered ticks; at 0 a smooth hiss; above 0 coarser and darker, with a trace of the note's pitch at the top |
| PITCHED | Noise that repeats at the note's pitch: a tone, a little different each time you play it | From a simple buzz to a rich, noisy tone |
| PULSED | A buzzing pulse at the note's pitch, as from a bow or a reed | From a clean buzz to a crackle with no pitch |

**Sounds you saved before this can change:** a physical sound with NOISE sounds as it did only where its TIMBRE is 0 and
nothing moves it (switching a synth into the mode used to patch velocity to TIMBRE, so most do change). One whose oscillator
was a triangle or analog saw, carried over from another mode, played as a pluck and is now PITCHED or PULSED. PLUCK
and STRIKE sound as before, except into a STRING, where the ring differs a little at the same loudness. Every other
synth mode sounds as before.

**A new PHYSICAL synth** has velocity patched to how hard and how bright its exciters strike. Switching a synth you already have into
the mode no longer adds those cables: patch them yourself if you want them.

**Choosing another mode for a PHYSICAL synth** takes away those cables, and sets its modulators' levels back to a new
sound's. They stayed before, so an FM or COMPLEX sound made from one began with its modulators all the way up. A song
you saved like that keeps them.

## The complex synth's modulators

The Deluge's COMPLEX synth mode, one of the modes in a synth's MASTER menu, gives each oscillator a modulator that works on its
wave. In MODULATOR 1 and MODULATOR 2, TYPE says how, and the menu shows only what that type uses. (Tested on a PC; **not
yet tried on the Push or the board.** There is no Device page for them: use [the menus](#where-deeper-things-are).)

**PHASE DIST** is a new TYPE, after RINGMOD: phase distortion, which bends the wave's shape. More of it is brighter, without
the harshness of deep FM. RATIO is how many bends there are in a cycle, and the modulator's level how far they go.
SHAPE is how sharp they are, and TIMBRE makes the two halves of the cycle uneven. On a square wave it does nothing at a
whole RATIO until you turn TIMBRE.

**DETUNE,** also new, takes a modulator off its RATIO by up to 50 cents, so that a held note keeps moving. The PHYSICAL mode has it
too: there two resonators a few cents apart beat against each other.

**Complex sounds you saved before this can change:** a modulator of the FM type now goes about a sixth as deep at the
same level, so a sound that uses one is plainer. Turn its level up to get closer. At 50 it goes about as deep as 20 did,
so what was deeper than that is out of reach. A sine with SHAPE (feedback) differs a little. The other synth modes are as they were.

**RATIO goes by subharmonics below 0.50:** 1/2, 1/3, 1/4 and so on to 1/12, shown as fractions. They are exact now, here and
in the PHYSICAL mode, where a RATIO is the nearest hundredth. So a modulator you saved at 0.33, 0.17, 0.14, 0.13, 0.11, 0.09 or
0.08 plays a little off where it was, by 17 to 71 cents (0.33: 17 up; 0.13: 68 down; 0.08: 71 up), and no longer
beats against its oscillator. For another number pick a finer digit with the X knob. What moves the pitch is as before.

## The FM1-8P synth

FM1-8P is a synth mode of its own: Eric's [fm1-8p](https://github.com/ericdahl-dev/fm1-8p), a polyphonic synth inspired
by mid-80s two-oscillator polysynths with a chorus, running whole inside the engine. fm1-8p is not affiliated with or
endorsed by Roland or M-VAVE.

**Not yet played from the Push.** It has played live on the board once, in a song with all five of DeluQ's hosted
synths (2026-12-25), with no dropouts. Songs with it have been [bounced](#bounce-a-song-to-a-wav-file) on the
board and heard. What works today, in the tests on a PC:

- **Choosing it:** FM1-8P is an option of the synth mode menu (sound menu, Synth mode), after Virtual analog, as if it
  were a synth mode. In a file it is an FM synth with `hostedEngine="fm1-8p"`.
- **The 32 factory tones** are synth presets on the card, in the folder `SYNTHS/FM1-8P`: `T01 PIANO 1` to
  `T32 PSYCHMELLO`, in the original order. Load one as any synth preset. A new FM1-8P sound starts with **SOUNDTRACK**
  (`T17 SOUNDTRACK`).
- It has **6 voices** a track; with more notes than that, the synth itself takes a voice from an older note. The
  Deluge's own voices are not used, so its voice culling never cuts an FM1-8P track.
- It has its own filter, envelopes and chorus. The Deluge's own oscillators and filters are not in the sound; its effects (delay, reverb,
  EQ, sidechain, mod FX) come after, as for any synth. The arpeggiator works as for any synth.
- A note you let go rings out with the tone's own release; so does stopping the song. Changing the preset, removing
  the track or loading another song cuts it at once.
- A song or preset saved with it keeps the sound (`hostedRecord`, with `hostedSoundRevision` and `hostedVoices`) and
  loads back with the same sound, to the bit. A file whose record can't be read plays SOUNDTRACK, and keeps the
  record as it was when saved, so the sound is not lost to the default.
- **Songs saved before sound revision 6 play with the newer sound.** In our tests of the 32 factory tones, patches saved at revision 1 sound different only through the five listed changes (not yet heard on the board): (1) there is one LFO delay for all voices, which you hear with overlapping notes on tones 04, 06, 07, 08, 12, 15, 18, 20, 26, 28 and 30; (2) the mod wheel's vibrato is a triangle wave and ignores the LFO delay; (3) the first note after a sound is loaded starts at that sound's own settings; (4) a synced voice's first note has no burst (tones 02, 04, 05, 15, 21, 22, 23 and 25); (5) SYNC does nothing while oscillator 2 plays noise (tone 21).
- A song or preset whose synth is a hosted one this DeluQ doesn't have (from a later version) plays as a plain FM
  synth here and keeps that synth's sound when saved, unless you choose another synth mode for it.
- If there isn't enough memory for the synth, or for its sound, the song, kit or preset isn't loaded: the screen says
  "Insufficient RAM" and the file stays as it was, so it loads whole another time. The song that plays stays whole too: its clips that
  are off, its arrangement and its undo steps. The same goes for 303, MINI, DRUM, RXL and M24.
  Tested on a PC; not yet tried on the board.
- If there isn't enough memory for one that you choose as the synth mode, the sound is a plain FM synth and the screen says
  "Insufficient RAM". (Tested on a PC; not yet tried on the board.)
- On a real Deluge such a song or preset opens with its notes as a plain FM synth: one sine wave. (Not tried on a
  Deluge.)

- **Eight controls of the synth can be automated:** cutoff, resonance, filter envelope amount, attack, decay,
  release (those three of the loudness envelope), oscillator mix (a fade between the two oscillators) and chorus
  (off, I, II, fast). They are parameters of the track as any other: in the automation editor, turning through the
  parameters reaches them after the compressor threshold, as CUTOFF, RES, ENV AMT, ATTACK, DECAY, RELEASE, OSC MIX
  and CHORUS. Only an FM1-8P track has them. They are saved with the song and the preset.
  - A control you have never set plays the tone's own value. The 32 factory presets have none set; a preset you
    save keeps those you have set.
  - A control changes the whole track at once, every sounding note with it. So holding a step and turning one
    writes automation over that step; it is not a lock on that one note.
  - In the automation editor a control never set shows in the middle, wherever the tone has it, and the first edit
    starts from there. On the Push's Device page it shows where the tone has it, and the first turn starts from there.
- **The eight controls are on the Push's encoders**, on the Device page: press **Device** on an FM1-8P track
  ([The Device page](#the-device-page)).

The track's pan, on the Mix page, places it from left to right, as it does any other sound (not yet tried on the board). A pan
patched to an LFO or locked to a note does nothing for it.

Not there yet: the Deluge's mono, legato and unison settings do nothing for it. The other pages of the sound menu
still show the Deluge's own oscillator and FM settings, which do nothing here. The level against other tracks is a
first guess.

### Your own patch banks as FM1-8P presets

`scripts/fm18p-bank-presets.py` turns a bank of JX-8P patches (a SysEx dump, `.syx`) or an fm1-8p patch file (`.fm18p`)
into ordinary synth presets. **Not yet tried on the board.** It runs on a computer with this repository and Python 3,
and needs nothing else:

```sh
scripts/fm18p-bank-presets.py my-bank.syx "SYNTHS/MY BANK"
```

- Each patch becomes one file, such as `01 WARM PAD.XML`: its place in the bank, then its name. Characters that aren't
  letters, digits, spaces, `-` or `_` become `_`.
- Put the folder in `SYNTHS` on the card, or on the share, and load a preset as any other synth.
- A preset that exists already is never replaced: nothing is written, and the tool says so. `--force` replaces them.
- If a `.syx` file is damaged, the tool says what is wrong and writes the patches that are whole. A damaged `.fm18p`
  file is refused.
- `scripts/fm18p-bank-presets.py --check "SYNTHS/MY BANK"` reads the presets back and counts those that are whole.
- The presets have volume 40 and no Deluge effects; the chorus is the patch's own.

## The 303 synth

The 303 is a bass synth in the manner of the TB-303, an option of the synth mode menu beside FM1-8P: one voice a
track, a saw or a square through a resonant filter, with the two things that make a 303 line. It is Open303 (Robin
Schmidt) as the fm1-x0x firmware ported it. TB-303 is a trademark of Roland; DeluQ is not affiliated with or endorsed
by Roland.

**Not yet played from the Push.** It has played live on the board once, in a song with all five of DeluQ's hosted
synths (2026-12-25), with no dropouts. A song with it has been [bounced](#bounce-a-song-to-a-wav-file) on the
board and heard. What works today, in the tests on a PC:

- **Choosing it:** 303 is an option of the synth mode menu, after FM1-8P. In a file it is an FM synth with
  `hostedEngine="303"`.
- **Accent:** a note with velocity 100 or more is accented: louder, brighter, with a short filter sweep. Accents in
  a row build up. Under 100, velocity changes nothing.
- **Slide:** a note that starts while another is still held slides to its pitch and keeps the envelope going. In a
  clip, make the first note long enough to reach into the next one. Notes that do not overlap start anew.
- **Five presets** on the card, in `SYNTHS/303`: `A01 SAW LINE` (what a new 303 sound is), `A02 ACID`,
  `A03 SQUELCH`, `A04 SQUARE BASS`, `A05 DRIVEN`.
- Pitch bend moves it up to 2 semitones. The Deluge's effects (delay, reverb, EQ, sidechain, mod FX) come after it,
  as for any synth. A note you let go ends with the 303's own short release.
- A song or preset saved with it keeps the sound (`hostedRecord`) and loads back the same.

- **Eight controls can be automated:** cutoff, resonance, envelope amount, decay, accent, drive, slide time and
  waveform. In the automation editor, turning through the parameters reaches them after the compressor threshold, as
  CUTOFF, RES, ENV MOD, DECAY, ACCENT, DRIVE, SLIDE and WAVE. Only a 303 track has them. They work as the FM1-8P's
  eight do ([The FM1-8P synth](#the-fm1-8p-synth)): one never set plays the preset's own value, and in the editor
  shows in the middle. Decay takes effect at the next note. Not tried on the board or from the Push.
- **The eight are on the Push's encoders**, on the Device page: press **Device** on a 303 track
  ([The Device page](#the-device-page)).

Not there yet: the sustain pedal does nothing. With the
arpeggiator, whether its notes overlap, and so slide, has not been tried. The level against other tracks is a first
guess.

## The MINI synth

MINI is a bass and lead synth in the manner of the Minimoog, an option of the synth mode menu after the 303: one
voice a track, three oscillators and noise through a mixer that overloads and a 24 dB ladder filter that sings at
full emphasis. It is DeluQ's own small model, written from what is published about the circuit; it is not a
calibrated copy and no other project's code is in it. Minimoog is a trademark of Moog Music; DeluQ is not affiliated
with or endorsed by Moog Music.

**Not yet played from the Push.** It has played live on the board once, in a song with all five of DeluQ's hosted
synths (2026-12-25), with no dropouts. It has been heard in [bounces](#bounce-a-song-to-a-wav-file), one
of them made on the board, others beside the Deluge's own synth at the same settings (`docs/studies/mini-vs-deluge.md`).
What works today, in the tests on a
PC:

- **Choosing it:** MINI is an option of the synth mode menu, after the 303. In a file it is an FM synth with
  `hostedEngine="mini"`.
- **One note at a time, the newest:** the last note you play sounds, and letting it go returns to a note still held.
  (The original plays the lowest key; the newest suits clips and pads.)
  If two clips or keyboards play the same key on one track, the first release lets it go. The 303 does the same.
- **Legato:** a note that starts while another is held moves the pitch and leaves both contours going. Notes that do
  not overlap start the contours anew. In a clip, make a note reach into the next one to tie them.
- **Glide** slews every change of pitch, tied or not, when it is on.
- **Decay is the release:** there is no release time. With the preset's decay switch on, a note you let go dies away
  over the decay time; with it off, it stops at once.
- **Eight presets** on the card, in `SYNTHS/MINI`: `A01 FAT BASS` (what a new MINI sound is), `A02 SUB BASS`,
  `A03 PLUCK BASS`, `A04 DRIVEN BASS`, `A05 SAW LEAD`, `A06 SQUARE LEAD`, `A07 FIFTH LEAD` and `A08 WHISTLE` (the
  filter singing by itself, in tune with the keys).
- Velocity changes nothing, as on the original. Pitch bend moves it up to 2 semitones. The Deluge's effects come
  after it, as for any synth.
- A song or preset saved with it keeps the sound (`hostedRecord`) and loads back the same.
- **Eight controls can be automated:** cutoff, emphasis (the filter's resonance), contour amount, the filter
  contour's attack, decay and sustain, glide time, and drive (the mixer's level into its overload). In the automation
  editor they come after the compressor threshold, as CUTOFF, EMPHASIS, CONTOUR, ATTACK, DECAY, SUSTAIN, GLIDE and
  DRIVE. Only a MINI track has them. They work as the FM1-8P's eight do
  ([The FM1-8P synth](#the-fm1-8p-synth)): one never set plays the preset's own value. While CONTOUR is at nothing,
  ATTACK, DECAY and SUSTAIN change nothing (the contour then moves no cutoff), and the synth reports them as idle the
  way the FM1-8P does its own, and now with the reason `CONTOUR 0`, as `NO DROP` is
  given for the drum synth's DROPTIME. The Push's Device page showing it is not yet tried on the Push.
- **High notes are cleaner than they were.** From about the A above middle C up, an oscillator's edges are smoothed
  over four samples instead of two, which leaves less of the rough, out-of-tune grit a bright wave has near the top
  of the keyboard and takes a little off the very top of the treble. Oscillators below that pitch sound exactly as
  before. Not yet tried on the board.

- **The eight are on the Push's encoders**, on the Device page: press **Device** on a MINI track
  ([The Device page](#the-device-page)). Not tried on the Push.

Not there yet: the rest of a sound (the oscillators' waves, ranges,
tuning and levels, noise, the loudness contour, key tracking, the decay switch) can only be set by a preset: there is
no editor. There is no modulation (no vibrato or filter wobble from the third oscillator), and the sustain pedal does
nothing. The level against other tracks is a first guess.

## The DRUM synth

DRUM is a drum synth: one drum sound made from a tone and a noise, with no sample in it. It is an option of the synth
mode menu after MINI, and it is DeluQ's own code. In a kit each row can be a DRUM of its own, so a whole kit can be
synthesized.

**Not yet played from the Push.** It has played live on the board once, in a song with all five of DeluQ's hosted
synths (2026-12-25), with no dropouts. Its sounds have been heard in a listening clip made by the same
voice on a PC (the eight drums of the first row of the table below, which the presets match), and the kit and the
song below load and play in the tests on a PC. The DRUM clip on the project's website was rendered on the board
([bounced](#bounce-a-song-to-a-wav-file), 2026-12-26). What works today, in those tests:

- **The sound:** a tone (sine, triangle, saw or square) that starts above its pitch and drops onto it, and white
  noise through a filter (low, band or high, or between), each with its own decay; the two are mixed and driven into
  a soft limit, with the level made up. The noise can come as a clap: three or four quick bursts 11 ms apart, then
  the tail.
- **A hit is a note-on.** A drum rings out: letting the pad go does nothing. A new hit starts the sound over. The key
  moves the tone's pitch, a semitone a key, with C3 (note 60) the pitch as set; in a kit a row plays that note.
- **Velocity** sets the level, and a little of the drop and the drive: a soft hit is quieter, falls less far and is
  cleaner.
- **Eight controls**, the first eight of the sound, can be automated, and are on the Push's encoders on the Device
  page: press **Device** on a DRUM track, or in a kit with a DRUM row selected ([The Device page](#the-device-page)).
  The names and values fit its columns in a mockup. Not tried on the Push. They are:

  | Control | What it does | Range |
  |---|---|---|
  | PITCH | where the tone lands | by semitones, 8 Hz to 12.5 kHz |
  | DROP | how far above that the hit starts | 0 to 63.5 semitones |
  | DROPTIME | how fast it falls | 1 ms to 1 s |
  | T DECAY | the tone's decay | 2 ms to 2.9 s |
  | N FILTER | the noise filter's frequency | 41 Hz to 16.7 kHz |
  | N DECAY | the noise's decay | 2 ms to 2.9 s |
  | MIX | tone against noise | all tone to all noise |
  | DRIVE | how hard the mix hits the limit | none to 27 dB |

  One never set plays the preset's own value, as with the FM1-8P's eight
  ([The FM1-8P synth](#the-fm1-8p-synth)). A control changes the next hit, not the one that sounds. A control with
  nothing to do is marked idle: the tone's four with MIX at all noise, the noise's two with MIX at all tone, DROPTIME
  with DROP at 0.
- **Eighteen presets** on the card, in `SYNTHS/DRUM`:

  | | | | |
  |---|---|---|---|
  | `D01 KICK` | `D02 SNARE` | `D03 CLOSED HAT` | `D04 OPEN HAT` |
  | `D05 CLAP` | `D06 TOM` | `D07 ZAP` | `D08 METAL` |
  | `D09 DEEP KICK` | `D10 HARD KICK` | `D11 TIGHT SNARE` | `D12 RIM` |
  | `D13 LOW TOM` | `D14 SHAKER` | `D15 COWBELL` | `D16 BLIP` |
  | `D17 CLICK KICK` | `D18 SNAP SNARE` | | |

  A new DRUM sound is `D01 KICK`. `D17 CLICK KICK` is `D10 HARD KICK` with CLICK at 79 %.
  `D18 SNAP SNARE` is a short, bright snare: a driven tone that drops onto its pitch within a few milliseconds, then
  high noise, with a little CLICK. Eric picked it by ear, in a song bounced on a PC.
- **Tuning a drum to a song:** PITCH goes by semitones and shows the frequency the tone lands on, so a drum with a tone
  in it can be put on a note of the song's key. `D18 SNAP SNARE` and `D11 TIGHT SNARE` land on A (220 Hz), `D17 CLICK KICK`
  on a low A (55 Hz): for a song in C, turn PITCH up three semitones, or down nine. A drum that is all noise (MIX at
  NOISE), as the hats and the clap, has no pitch to tune.
- **A kit of the first sixteen:** `KITS/DRUM KIT`, a row a sound in the order above, the kick on the lowest row. Each row
  has its own engine, so the drums sound over each other. The two hats are in choke mode, in choke group 2: a hit of
  either ends the other within 3 ms, and nothing else is cut. With a hat's own arpeggiator on, each of its hits does.
  (Choke mode now works for a drum of any hosted engine:
  before, a choke did not reach one.)
- **A song with that kit:** `SONGS/DRUMBEAT`, the listening clip's beat at 124 BPM: one 16-bar clip in Session, the
  drums coming in one after another, with two knob moves as automation: the snare's N DECAY opens over bars 2 and 3,
  the zap's DROP over bars 8 and 9. It is an extra: the start-up song is as it was.
- A song, kit or preset saved with it keeps the sound (`hostedRecord`) and the eight controls as you turned them, and
  loads back the same.
- The Deluge's effects come after it, as for any synth or drum. In a song the hats are a little duller than the
  listening clip (2 dB down from 6 to 12 kHz, 8 dB above 12 kHz): the song's compressor does that to every sound, the
  Deluge's own too.

**Working on the kit**, as the Deluge has it (read from the firmware; not tried on the Push or the board):

1. Open `SONGS/DRUMBEAT`, or load `KITS/DRUM KIT` into a kit track. In the clip's view the scene buttons are the
   drums' audition pads: press one to hear a drum and select it. (Note view shows four drums at a time.)
2. Press **Device**: the page shows the selected drum's eight controls. The song's kit clip has Affect Entire off, so
   the page is on the drum, not on the whole kit; a kit clip you make yourself starts with it on (Shift + Device).
3. To save a drum as a preset of its own, hold its scene button and press **New** (the Deluge's SAVE): it is saved as
   a synth preset, in `SYNTHS/DRUM`, with the eight controls as you left them.
   A hat in choke mode keeps its choke group, so loaded into a kit again it cuts, and is cut by, the drums of that group.
   (Passes the engine's tests; not yet tried on the Push or the board.)
4. To put another sound on a row, with the Device page closed hold the row's scene button and press lower-row
   button 3 (SYNTH), and pick a preset. To make a hat a shaker, load `D14 SHAKER` into its row: the row then has the
   preset's own mode, which is not choke mode, so it no longer cuts or is cut by the other hat.

**To make a kick duck a pad** (tested on a PC; not tried on the Push or the board):

1. In the kit's clip, with Affect Entire off (Shift + Device), press the kick's scene button to select it. Press the
   **Master button**, open SIDECHAIN, then SEND TO SIDECHAIN, and turn it up. Only a kit's rows have this item, so the kick has to be in a kit.
2. In the pad's clip, press the **Master button**, open SIDECHAIN, then VOLUME DUCKING, and turn it up: the pad drops at each
   kick and comes back. SHAPE and RELEASE there set how.

A DRUM's hit did nothing there before; now it works as a sampled kick's does, and so do the other hosted sounds.

**Fifteen settings** are the rest of the sound, on the Device page's SHAPE and TRIM pages
([The Device page](#the-device-page)). They are kept with the sound, in a song, kit or preset; they are the same in
every clip of the track, and can't be automated. Not tried on the Push or the board.

| Page | Setting | What it does | Range |
|---|---|---|---|
| SHAPE | WAVE | the tone's wave | SINE, TRI, SAW, SQUARE |
| SHAPE | T ATTACK | the tone's attack | off, 0.5 ms to 128 ms |
| SHAPE | VIB RATE | how fast the tone's pitch wobbles | 1 Hz to 2 kHz |
| SHAPE | VIB DPTH | how far it wobbles | off, 0.1 to 12.7 semitones |
| SHAPE | FLT TYPE | the noise filter: low, band or high, or a mix of two neighbors (`BAND 39` over `HIGH 61`) | LOW through BAND to HIGH |
| SHAPE | FLT RES | the noise filter's resonance | 0.5 to 11.3 Q |
| SHAPE | N ATTACK | the noise's attack | off, 0.5 ms to 128 ms |
| SHAPE | CLAP | the noise as a clap | off, 1 to 4 bursts |
| TRIM | FINE | fine tuning | -50 to +49 cents |
| TRIM | CLICK | a click in front of a kick: a burst of 5 ms at the hit, 1 to 6 kHz, louder and brighter as you turn it up. The same at any MIX and DRIVE | off, 1 to 100 % |
| TRIM | EQ FREQ | where the EQ's peak is | 41 Hz to 16.7 kHz |
| TRIM | EQ GAIN | how far the peak goes up, or down for a dip, over the whole sound, after DRIVE and CLICK. About an octave and a half wide. At 0 dB there is none | -15 to +15 dB |
| TRIM | N WIDTH | the noise in stereo: from the same on both sides to a left and a right of their own, each as loud as before. The tone and CLICK stay in the middle. Summed to mono, a noise at 100 % is 3 dB quieter | MONO, 1 to 100 % |
| TRIM | N SLOPE | the shape of the noise's decay: from the usual curve, quick at first and with a long tail, to a straight line that is at nothing after twice N DECAY's time. Little changes in loudness | CURVE, 1 to 99 %, LINE |
| TRIM | LEVEL | the sound's volume | 0 to 127 |

EQ FREQ, EQ GAIN, N WIDTH and N SLOPE are new, and do nothing until you turn them: every preset and every song saved before them
sounds as it did. A sound that uses one of them can't be read by a DeluQ from before 2026-12-31, which plays a KICK in its place.

Not there yet: there is no pan in the voice (the row's pan does that) and no pitch bend. The level against other tracks is a first
guess, by arithmetic.

## The RXL synth

RXL is a second drum synth beside DRUM, for what DRUM doesn't have: metal hats and cymbals made from oscillators, FM,
and clicks at the hit. It is an option of the synth mode menu after DRUM. In a kit any row can be a DRUM or an RXL, so
the two mix freely.

**Not yet played from the Push.** It has played live on the board once, in a song with all five of DeluQ's hosted
synths (2026-12-25), with no dropouts. Eric has heard ten of its sounds in a listening clip made on a PC, and
the first ten presets match it. Eric has heard the last five too ("fine for now"): they may still change. The kits and the song below load and play in the
tests on a PC. The RXL clip on the project's website was rendered on the board
([bounced](#bounce-a-song-to-a-wav-file), 2026-12-26). What works today, in those tests:

- **Four types of drum**, chosen with TYPE on the VOICE page:
  - **TONE:** an oscillator that sweeps down onto its pitch, bent by a second one (FM) or mixed with it. For kicks,
    toms, zaps, wood, cowbells and bells.
  - **SNARE:** filtered noise and a sweeping oscillator.
  - **CYMBAL** and **HAT:** one oscillator bent by two others at once. The HAT goes into its filter at half the level.
- **A hit is a note-on.** A drum rings out: letting the pad go does nothing. A new hit starts the sound over. The key
  moves all the oscillators together, a semitone a key, with C3 (note 60) as set; a SNARE's noise stays.
- **Velocity** sets the level, before the drive.
- **Eight controls**, which can be automated, on the Push's encoders on the Device page. Pitch, decay and filter are
  where DRUM has them. Four of the names change with the type:

  | Encoder | TONE | SNARE | CYMBAL, HAT | Range |
  |---|---|---|---|---|
  | 1 | PITCH | PITCH | PITCH | by semitones, 8 Hz to 12.5 kHz |
  | 2 | SWEEP: how far above the pitch it starts | SWEEP | PITCH 2: the second oscillator | 0 to 60.5 semitones; a pitch |
  | 3 | SWP TIME: how fast it falls | SWP TIME | PITCH 3: the third oscillator | 5 ms to 1.3 s; a pitch |
  | 4 | DECAY | DECAY | DECAY | 10 ms to 5.1 s |
  | 5 | FILTER | FILTER: the noise's | FILTER | 41 Hz to 16.7 kHz |
  | 6 | FM PITCH: the second oscillator | N PITCH: the noise's | FM 3: how much the third bends | a pitch; 0 to 100 % |
  | 7 | FM: how much it bends | MIX: tone to noise | FM 2: how much the second bends | 0 to 100 % |
  | 8 | CLICK | CLICK | CLICK | 0 to 100 % |

  In a TONE the FM fades with the sweep's time, so SWP TIME sets how long it lasts. With FM/MIX at MIX, encoders 6 and 7
  are PITCH 2 and MIX. A control changes the next hit, not the one that sounds.
- **Eighteen settings** are the rest of the sound, on three pages after MAIN
  ([The Device page](#the-device-page)). They are the same in every clip and can't be automated:

  | Page | Setting | What it does | Range |
  |---|---|---|---|
  | VOICE | DRIVE | drives the drum into a limit: fuller and louder | 0 to 100 % |
  | VOICE | TYPE | the type of drum | TONE, SNARE, CYMBAL, HAT |
  | VOICE | WAVE, WAVE 2, WAVE 3 | each oscillator's wave | SINE, TRI, SAW, SQUARE, NOISE |
  | VOICE | FM/MIX | a TONE's second oscillator bends the first, or sounds beside it | FM, MIX |
  | VOICE | ATTACK | how fast it comes up | off, 1 to 256 ms |
  | VOICE | SLOPE | the decay's curve: to the left fast at first with a tail, to the right it holds | -64 to +63 |
  | COLOR | SWP SLOP | the same for the sweep | -64 to +63 |
  | COLOR | FLT TYPE | the filter (LOW 2 is a plainer LOW that keeps a kick's attack) | LOW, HIGH, BAND, NOTCH, PEAK, LOW 2, OFF |
  | COLOR | FLT RES, FLT DRV | its resonance, and how hard it is driven | 0 to 100 % |
  | COLOR | CLK TYPE | the click: a very fast fall of the pitch, a start in the middle of the wave, or a short noise, knock or stick | SNAP, STEP, TICK, KNOCK, STICK |
  | COLOR | CLK PIT | the click higher or lower | -24 to +23.6 semitones |
  | COLOR | REPEAT, REP TIME | so many short decays before the real one, as in a roll or a flam | off, 1 to 7; 3 to 192 ms |
  | TRIM | FINE | fine tuning of all the oscillators | -50 to +49 cents |
  | TRIM | LEVEL | the sound's volume | 0 to 127 |

  A control or setting that does nothing right now is dim and says why: `NO FM`, `MIX TONE`, `NO CLICK`, `FLT OFF`,
  `TONE ONLY` and the like.
- **Fifteen presets** on the card, in `SYNTHS/RXL`:

  | | | | |
  |---|---|---|---|
  | `R01 KICK` | `R02 SNARE` | `R03 CLOSED HAT` | `R04 OPEN HAT` |
  | `R05 FM TOM` | `R06 COWBELL` | `R07 WOOD` | `R08 RIM` |
  | `R09 RIDE` | `R10 ZAP` | `R11 SUB KICK` | `R12 HARD SNARE` |
  | `R13 BELL` | `R14 ROLL` | `R15 GROWL` | |

  A new RXL sound is `R01 KICK`.
- **Two kits:** `KITS/RXL KIT` has all fifteen, a row each, the kick on the lowest row. `KITS/DRUM RXL KIT` mixes the
  two drum synths: kick, snare and clap from DRUM; closed hat, open hat, ride, cowbell and rim from RXL. In both, a hit
  of either hat fades the other out within 12 ms.
- **A song:** `SONGS/RXLBEAT`, the listening clip's beat on `RXL KIT` at 124 BPM: one 16-bar clip in Session, the sounds
  coming in one after another, with two knob moves as automation: the closed hat's FM 3 comes up over bars 3 and 4, the
  FM tom's FM over bars 6 and 7. The kit clip has Affect Entire off, so **Device** shows the selected drum.
- A song, kit or preset saved with it keeps the sound and the controls as you turned them.

Working on a kit goes as in [The DRUM synth](#the-drum-synth); a drum saved from one of these rows goes to `SYNTHS/RXL`.

RXL's voices come from the LXR-02 firmware published by Erica Synths, modified for DeluQ in December 2026. RXL isn't made
or approved by Erica Synths. It has none of that instrument's samples or sounds.

Not there yet: pan in the voice (the row's pan does that), pitch bend, and an LFO. There is no crash cymbal among the presets.

## The M24 synth

M24 is a synth of many sound models: one knob walks through them, from filtered saws to bells, vowels, strings and drums, and
each comes in with a sound of its own. It is an option of the synth mode menu after RXL. The name says 24 because 24 models are
planned. **There are 21 for now:** the three FM sets, FM BASS, FM KEYS and FM PADS, still need sounds that are ours to give
away. Songs you make now will not change when they come.

**On the board, but not yet played there or from the Push**, nor has its page been seen there. Eight voices take 7 to 22 % of one
of the board's four cores, depending on the model. Eric has heard the presets, and a piece played on M24
alone, in clips made on a PC ("sound good"). What works today, in the tests on a PC:

- **MODEL**, the first control, chooses the model: one every 12 steps of its encoder. The next three and the eighth are the
  model's own and have its names (the table is below).
- **Turn MODEL and the page becomes a map of all models** in words, a column for each group, with a line that says what the
  chosen one is. The box in the track's color is the model that plays; the outline is the one it was when you touched the
  encoder. The map comes with the first step, before any model changes; a touch alone doesn't bring it. It goes when you lift
  your finger or turn another encoder, or 1.5 seconds after the last step if the Push felt no touch.
- **The top line says what Undo brings back** once you have chosen another model: `UNDO: FILTER`, or `UNDO: FILTER + KNOBS` if
  controls you had set by hand were let go of.
- The models, and what their own controls are called:

| Group | Model | What it is | 2 | 3 | 4 | 8 |
|---|---|---|---|---|---|---|
| ANALOG | **FILTER** | Saw or square through a filter | RES | CUTOFF | WAVE | HIGHS |
| ANALOG | **DUO** | Two oscillators, from unison to octaves | DETUNE | SQUARE | SAW | SYNC |
| ANALOG | **FOLD** | A simple wave folded until it rings | SHAPE | FOLD | SKEW | SINE |
| DIGITAL | **PHASE** | A sine bent out of shape, hard and buzzy | RATIO | BEND | SKEW | FREE |
| DIGITAL | **WAVES** | A map of single waves to walk across | BANK | WAVE X | WAVE Y | LO-FI |
| DIGITAL | **PARTIALS** | 24 sines, soft and clear like an organ | PEAKS | CENTER | FOCUS | ORGAN |
| DIGITAL | **TERRAIN** | An orbit over a landscape, glassy | LAND | SIZE | PLACE | BITE |
| FM | **FM** | Two sines: bells, basses, clang | RATIO | FM | FEEDBACK | SUB |
| HARMONY | **STRINGS** | A string machine: one key, one chord, stereo | CHORD | TONE | REGISTER |  |
| HARMONY | **CHORDS** | One key plays a chord | CHORD | INVERT | WAVE | ROOT |
| HARMONY | **CHIP** | A game console's arpeggio | CHORD | ARP | PULSE | BASS |
| VOICE | **FORMANT** | Two resonances, like a throat | SPREAD | FORMANT | WIDTH | FILTERED |
| VOICE | **VOWELS** | A machine that sings A, E, I, O, U | VOICE | SIZE | VOWEL | BUZZ |
| STRUCK | **PLUCK** | A plucked string | MATERIAL | BRIGHT | LENGTH | PICK |
| STRUCK | **BELL** | A struck bar, plate or bell | MATERIAL | BRIGHT | LENGTH | STRIKE |
| TEXTURE | **SWARM** | Eight saws drifting apart | SPREAD | RATE | OVERLAP | SINES |
| TEXTURE | **NOISE** | Noise you can play in tune | FILTER | RATE | RES | SPLIT |
| TEXTURE | **DUST** | Droplets, crackle and rain | SCATTER | DENSITY | RING | CLICKS |
| DRUMS | **KICK** | A kick, from round to driven | PUNCH | TONE | DECAY | KICK 2 |
| DRUMS | **SNARE** | A snare: drum against rattle | NOISE | TONE | DECAY | SNARE 2 |
| DRUMS | **HAT** | A hi-hat: metal against noise | NOISE | BRIGHT | DECAY | HAT 2 |

- **A model comes with a home sound.** The controls and settings nobody has set go to values that suit it. When you turn MODEL,
  the controls you had set by hand in this clip are let go of, since 40 % CUTOFF means nothing as 40 % of a bell's MATERIAL.
  **Undo** brings the model and those controls back in one step, and so does turning back before you lift your finger. Settings
  you set by hand stay.
- **A new model is heard from the next note.** A note that is held keeps the one it began with.
- **Encoders 5 to 7** are the same for most models: **ENV AMT**, how far each note's envelope moves knob 3, to either side;
  **DECAY**, how a note dies, also after you let the key go (the time shown is to 30 dB down); **SUSTAIN**, from 0 % for a struck
  sound to 100 % for an organ. PLUCK and BELL have envelopes of their own, so the three are idle and say `OWN ENV`; CHIP has no
  ENV AMT. The drums have **PITCH** on 5, in semitones, and nothing on 6 and 7.
- **PLUCK** can ring for minutes after you let go. Even at full **LENGTH**, the string dies away.
- **Encoder 8** brings in the model's second output: OFF is the first alone, 100 % the second alone. STRINGS is in stereo
  instead.
- **All eight can be automated**, MODEL too. Give MODEL steps, not slopes: automation that glides from one model to another
  passes through others on its way. If you turn MODEL by hand while it has automation, yours plays until the automation's next
  one. Automation of any other control stays with its knob when the model changes: what moved CUTOFF then moves knob 3 of the
  new model, and the top line says `AUTO STAYS` for a moment after the map has gone. While MODEL's own automation plays, the
  model's controls are called KNOB 2, KNOB 3, KNOB 4 and KNOB 8, in percent, since their names would flicker; stop, or hold a
  step, to see the names. Turned with Record on, or for a held step, MODEL writes only itself.
- **Eight settings** on the SHAPE page, the same in every clip and not automatable:

  | Setting | What it does | Range |
  |---|---|---|
  | ATTACK | how fast a note comes up | OFF, 1 ms to 4 s |
  | RELEASE | how it dies once the key is let go | DECAY (as that), or 10 ms to 8 s |
  | DARKEN | how much of its highs a sound loses as it fades; 0 % only gets quieter | 0 to 100 % |
  | VEL TONE | how much a harder hit moves knob 3; velocity always sets the level | 0 to 100 % |
  | VOICES | how many notes at once; with 1, overlapping notes are tied | 1 to 8 |
  | GLIDE | how long a tied note slides | OFF, 1 ms to 4 s |
  | FINE | fine tuning | -50 to +49 cents |
  | LEVEL | the sound's volume | 0 to 127 |

- **STRINGS, CHORDS and CHIP play a chord from one key.** CHIP plays it as an arpeggio, one step for each note you play,
  whichever keys they are.
- **Thirty-two presets** on the card, in `SYNTHS/M24`, all about as loud as each other:

  | | | | |
  |---|---|---|---|
  | `M01 RUBBER BASS` (FILTER) | `M02 SOFT BRASS` (FILTER) | `M03 SQUARE LEAD` (FILTER) | `M04 WIDE DUO` (DUO) |
  | `M05 SYNC LEAD` (DUO) | `M06 FOLDED TIN` (FOLD) | `M07 BUZZ CLAV` (PHASE) | `M08 WAVE WALK` (WAVES) |
  | `M09 SLOW GLASS` (WAVES) | `M10 SOFT KEYS` (PARTIALS) | `M11 PIPES` (PARTIALS) | `M12 GLASS ORBIT` (TERRAIN) |
  | `M13 TWO SINES` (FM) | `M14 DEEP SUB` (FM) | `M15 TUBE BELL` (FM) | `M16 STRING SHEET` (STRINGS) |
  | `M17 OCTAVE STRINGS` (STRINGS) | `M18 HOUSE STAB` (CHORDS) | `M19 MAJOR ORGAN` (CHORDS) | `M20 ARCADE` (CHIP) |
  | `M21 THROAT` (FORMANT) | `M22 SMALL CHOIR` (VOWELS) | `M23 NYLON` (PLUCK) | `M24 STEEL WIRE` (PLUCK) |
  | `M25 SMALL BELL` (BELL) | `M26 WOOD BAR` (BELL) | `M27 SAW SWARM` (SWARM) | `M28 TUNED WIND` (NOISE) |
  | `M29 RAIN` (DUST) | `M30 ROUND KICK` (KICK) | `M31 DRY SNARE` (SNARE) | `M32 CLOSED HAT` (HAT) |

  A new M24 sound is `M01 RUBBER BASS`.
- **In a kit** a row can be an M24. A drum model plays at its own pitch on the row's note, C3. A choke fades it out in 3 ms.
- The sustain pedal holds notes, and pitch bend moves them up to 2 semitones. The Deluge's effects and its sidechain work as for
  any synth.
- A song, kit or preset saved with it keeps the sound and the controls. A model a later DeluQ adds, opened in this one, plays
  as another model and is saved as it was.

M24's models are open source by Emilie Gillet, from Mutable Instruments Plaits, under the MIT license, changed for DeluQ in
December 2026. M24 isn't made or approved by Mutable Instruments.

Not there yet: the three FM sets, and spoken words.

## HAZE, a texture effect

HAZE is one effect for the whole song, which tracks send to as they do to the reverb. It keeps the last second of what is
sent and plays it again, as a cloud of short grains (GRANULAR) or as echoes in time with the song (DELAY). **FREEZE** holds
that second for as long as you like, and the tracks play on over it. (It passes the engine's and the surface's tests, and its
pictures are checked pixel for pixel against the design's on a PC. **Not yet tried on the Push or the board, and nobody has
played it yet.**)

**To hear it:** play the song, press **Mix**, then **HAZE**, the third button above the display, and turn up a track or two.
Then press **Convert**.

### Who sends

- **On the Mix page, HAZE** makes the eight encoders the tracks' sends: OFF, then 1 to 50, numbered as volumes are. MIDI and
  CV tracks have none. Every send is OFF until you turn it, so a song without HAZE sounds and saves as it always did.
- **A send can't be automated:** with Record on the Mix page says NO AUTO. With a step held it says NOT PER STEP, and no send turns.
- **The send comes after the track's volume:** a track turned down or muted sends less or nothing.
- **In a kit each drum has a share.** With the kit selected, HAZE's page has **DRUMS** over the last button. It shows the
  drums eight at a time, each with its SHARE of what the kit sends, OUT or 1 to 100 %: turn the kit up on the Mix page, and the
  kick to OUT here. Press the button again for the next eight, and after the last for HAZE's own controls. The buttons below are
  the drums, as on the Device page. With the kit's own send at OFF the shares say KIT OFF. A drum
  with no sound of its own (MIDI, gate) says NO SEND. Once one share isn't 100 % the
  kit's own effects aren't in what is sent.

### HAZE's page

**Shift + Convert** opens it from any page or view, and closes it again, back to where you were. It is also a page of the
song: **Device**, **SONG**, then **HAZE**, the third button above the display. The first two buttons choose GRANULAR or DELAY. Each has
its own eight values, so the two are two whole sounds, and the one you leave stays as it is.

| Encoder | GRANULAR | DELAY |
|---|---|---|
| 1 | **POSITION:** how far back the grains are taken, in ms | **TIME:** the echo, 1/32 to 1/2 |
| 2 | **SIZE:** how long a grain is, 32 to 338 ms | **LOOP:** how much of the second FREEZE repeats |
| 3 | **PITCH:** two octaves down to two up, in semitones | **PITCH** of the echoes |
| 4 | **DENSITY:** from a grain now and then to a solid sheet of them | **BLUR:** smears the echoes |
| 5 | **SMOOTH:** hard edges to soft; from 75 % also a smear | **TONE:** left darker, right thinner, OPEN in the middle |
| 6 | **FEEDBACK** | **FEEDBACK:** the repeats |
| 7 | **REVERB,** HAZE's own | **REVERB** |
| 8 | **RETURN:** how loud it all comes back | **RETURN** |

- **Turning, undo and Delete** are as on the song's compressor page: a touch is an undo step; hold Delete and touch an encoder to
  put it back as the song was loaded; a solid bar with a small mark is one you have changed. A turn is work that isn't saved.
- **The numbers are what you hear.** A high PITCH makes grains shorter, and SIZE says so while its bar stays.
- **TIME and LOOP are note values,** up to the longest that fits in the second: 1/2 from 119 BPM, 1/4 from 60. A point is a dotted
  note (`1/8.`), a T a triplet (`1/8T`). If the tempo falls so that yours no longer fits, half of it plays, and FOR 1/2 under it says
  what comes back with the tempo. At a very fast tempo a value too short to play gives way to the next longer in the same way. The
  song keeps the value you chose. MAX, at a very slow tempo, is the whole second; MIN, at a very fast one, the shortest there can be.
- **AT FREEZE** under LOOP: you can set it beforehand, and hear it once HAZE is frozen.
- **With RETURN at OFF** HAZE isn't run at all, and the other seven say NO RETURN. Frozen, it stays frozen and silent: turn RETURN up and
  the same second is back.
- **NO TRACK SENDS:** no track is turned up yet, and the page says how. You can set everything all the same.
- **LIMITED,** in amber under DENSITY: the engine is short of time, and plays fewer grains rather than drop a voice.
- **None of it can be automated.** With Record on the page says NO AUTO; with a step held, NOT PER STEP, and nothing turns.
- **Other ways out:** SONG, the seventh button, goes to the song's other pages; a button below the display to that track's sound; Device
  closes the page. Session, Clip and Note leave it open.

### FREEZE

**Convert**, the button under Stop Clip at the far left, is FREEZE on every page and in every view, with a menu open or pads held too.

- **Tap it** (let go within 0.4 s) and the last second stays until you press Convert again. It is held from the press on.
- **Hold it** and it is held only until you let go. After 0.4 s the display says **LET GO: ENDS**.
- **Ending a freeze loses that second.** Undo doesn't bring it back.
- **What you hear:** the tracks play on; nothing new goes into HAZE. In GRANULAR, turn POSITION through the held second. In DELAY it repeats
  the last LOOP of it, and encoder 1 becomes POSITION too: NEWEST, or so many sixteenths further back.
  NO ROOM there means that LOOP is so long that nothing is further back: make LOOP shorter. FEEDBACK does nothing and says FROZEN.
- **Stop the song and it plays on,** which can end a song or bridge two. Press Convert to end it.
- **It isn't saved,** is no undo step and no unsaved work. A song you load starts unfrozen, and the old song's sound is gone in a moment.
- **The light:** dark, there is nothing to freeze; dim, ready; bright, you hold it; blinking, it stays frozen by itself.
- **Pressed with nothing to hold,** the display says why: NOTHING TO FREEZE: NO TRACK SENDS, or HAZE'S RETURN IS OFF.

**While it is frozen every page says so** in a white box, FROZEN: on the Mix and Device pages over the seventh button above the display, which opens
HAZE's page, where the same button, BACK, goes back; round the Deluge's screen at the lower left, HAZE FROZEN; and on the
[HDMI screen](#the-hdmi-screen).

**While songs change:** as a loaded song waits for its start, all of this works on the song that still plays, and goes with it. While the question
[before a load](#loading-a-song-over-work-that-isnt-saved) is up, Convert does nothing, but a FREEZE you were holding ends when you let go.

### What else to know

- **What comes back** joins the tracks ahead of the song's volume, effects and compressor. A recording, a bounce and exported
  stems with the song's effects have it too.
- **The song's file** has it only if a track sends or a setting was changed. A Deluge, or an older DeluQ, opens such a song and plays it without
  HAZE; saved there, the song has lost it.

HAZE's grains, delay and reverb are open source by Emilie Gillet, from Mutable Instruments Clouds, under the MIT license, changed for
DeluQ in December 2026. HAZE isn't made or approved by Mutable Instruments.

## Recording what you hear to a WAV file

DeluQ can record exactly what it sends to your audio interface, the master after the song's effects, to a WAV file on the board.
(Built and tested in the engine's own tests on a PC; **not yet tried on the Push or the board.**)

- **Start:** hold **Setup** and press **Record**. The Push display shows a red-outlined `WAV 0:00` tag at the top
  left, counting up, and the banner `WAV STARTED: NIGHT BUS-20261221-213405.WAV`. The Setup button pulses. On the HDMI
  screen, `WAV` and the time replace the mode and SELECTED lines, with the file's name under them, and a red line runs
  under the header.
- **Stop:** hold **Setup** and press **Record** again. The tag says `WAV SAVING` while the last of the audio goes to
  the disk (usually too briefly to see; Setup is steady bright meanwhile). If the file is finished, the banner says
  `WAV SAVED: <name>.WAV <time>`, and Setup goes back to dim. A press less
  than a second after the start is ignored (`WAV JUST STARTED: PRESS AGAIN TO STOP`), so a double hit can't start and
  stop at once.
- It runs whatever the transport does: it doesn't wait for Play or stop with the song, so tails and silences are kept.
  Stopping the engine service saves a take that is running.
- **Record alone** is still the Deluge's RECORD, and Shift + Record its resample. Pedals never start a take.

**The file** is a 44.1 kHz, stereo, 24-bit WAV (the top 24 bits of what the card is sent). Its name starts with
the song you were playing when you started the take, followed by the board's local date and time,
`<SONG>-YYYYMMDD-HHMMSS.WAV`. Changing songs during a take leaves its name alone.

DeluQ trims spaces and periods from both ends and keeps up to 12 characters in uppercase. It replaces characters
outside printable ASCII and those forbidden in FAT or Windows file names with underscores. An unnamed song gets
`DELUQ`. If the board's clock still says a year before 2026, recording starts right away with the seconds since
boot instead, as in `NIGHT BUS-UNDATED-42.WAV`. If the name is taken, DeluQ adds `-2`, `-3` and so on before `.WAV`.

While DeluQ writes the take, it hides it as `.<name>.WAV.part` and renames it when finished, so a shared folder
never offers half a file. DeluQ updates the header and writes the file through to the card every 2 seconds
and once more before renaming it.
So a crash or power cut loses at most the last 2 seconds or so: the next time the engine starts, it turns a `.part`
file it finds there into a WAV under its own name (`-RECOVERED` after it if that name is taken), and logs
`master record: recovered <path>, <length> ...`.

**Where:** `~/deluq-share/RECORDINGS` on the board (made if missing), beside the bounces. The engine service sets
`DELUQ_SHARE=~/deluq-share` (the board user's home, on the board's own storage; `/tmp` there is in memory). Elsewhere:
`$DELUQ_SHARE/RECORDINGS`, else `$HOME/deluq-share/RECORDINGS`; `DELUQ_RECORDINGS` names another folder outright. Takes
show in `RECORDINGS` of [the shared folder on your network](#the-shared-folder-on-your-network), or copy them off the
board with `scp`. The board's storage had about
750 MB free at the last look: about 47 minutes of takes. The log has a line for each file:
`master record: <path>, <m:ss.mmm> (<frames> frames), <n> dropped`.

**Limits:**

- **No file:** if the folder or the file can't be made (a share that isn't there, no permission), nothing records; the
  Push shows a red `WAV FAILED` tag and `WAV FAILED: CAN'T MAKE THE FILE` for a few seconds. Try again once it's fixed.
- **The disk gets low:** DeluQ keeps 32 MB of the disk that holds the takes free, so that your songs and settings can still be
  saved, and tells you when there are 10 minutes or less of WAV left before that. All of this is tested on a PC only: **not yet
  tried on the Push or the board.**
  - **With no take running,** the Push says `DISK LOW` once at the top left, for 4 seconds, when nothing else is going on
    there. After that, hold **Setup** to see what is left (`LEFT 9:12`). The HDMI screen says `DISK LOW: 9 MIN OF WAV` in the
    session line's place for as long as it is low.
  - **During a take,** `DISK LOW` comes for 4 seconds, and from then on the tag counts down (`LEFT 9:41`) instead of up. The HDMI screen
    shows both, the time left and the take's length under it. In the last minute the tag is filled amber. With a gap in the
    take it is amber too, and the HDMI screen says `GAP` beside the time.
  - **A take you start while it is low** says so in its banner: `WAV STARTED. DISK LOW: 8 MIN LEFT`.
  - **At the 32 MB the take stops and is saved whole;** the song plays on. The tag says `DISK FULL`, then `SAVED 22:34`, on red, and
    the HDMI screen `WAV DISK FULL` and `WAV SAVED 22:34`.
  - **With under 10 seconds left no take starts:** `DISK FULL: DELETE OLD WAV TAKES ON A COMPUTER` (HDMI: `NO WAV STARTED`, and
    `DISK FULL: NO WAV` for as long as it is full).
  - Delete takes to 12 minutes or more, and all of it goes by itself. The log says `disk low: 10:00 of WAV left` and
    `disk low: room again`.
- **A write that fails** (a bad disk, or another program filling it): if the file can still be finished, the take is saved with
  what was written, and
  the Push shows a red `WAV FULL` tag and `DISK FULL OR WRITE ERROR: WAV SAVED <time>` (HDMI: `WAV DISK FULL`).
- **4 GB:** the WAV format's limit, about 4 h 30 min. The take is saved there and stops (`WAV LIMIT`, HDMI
  `WAV 4 GB LIMIT`); it doesn't go on in a second file.
- **Can't finish the file:** the Push shows a red `WAV PART` tag and `WAV NOT SAVED WHOLE` (HDMI: `WAV PART`,
  `NOT SAVED WHOLE`). The hidden `.part` is kept, playable if its header could be written; the engine tries to
  recover it the next time it starts.
- **A disk too slow:** the audio never waits for the disk. If the disk falls more than 4 seconds behind, the audio it
  couldn't take is written as silence in its place, so the file keeps its length and stays in time. The tag turns
  amber (`GAP` and the time), the banner says `DISK TOO SLOW: WAV GAP AT <time>`, and the log counts the frames.
- The time on the tag is the audio in the file: while the audio interface is unplugged nothing plays, so nothing is recorded
  and the time stands still.

## MIDI out

Status: built and tested on a PC with stand-in MIDI ports. The board has found a Blokas Midihub and opened its four ports.
**Not yet played through it:** none of this section has been heard on real gear yet.

DeluQ sends MIDI out of USB MIDI interfaces plugged into the board, as a Deluge does out of the devices on its USB host
port: MIDI tracks and MIDI clock. For playing and recording from a keyboard, see [MIDI in](#midi-in).

### Which ports show up

Every USB MIDI port with an output that the board has, except the Push 2's own two, is a MIDI output, 6 at a time. Each
port is a device of its own, named as the board names it (`amidi -l` on the board lists them). The Blokas Midihub shows
up as four:

| Port | Name in DeluQ |
|---|---|
| A | Midihub MH-24V00BD A |
| B | Midihub MH-24V00BD B |
| C | Midihub MH-24V00BD C |
| D | Midihub MH-24V00BD D |

The names don't change when the Midihub is unplugged and plugged back, or plugged into another USB socket, so the
engine knows each port as the same device every time (the Deluge keeps a device's settings by its name). With 6 ports
in use, another isn't used (the log says `<name>: not used`) until one of the 6 is unplugged, which frees its place.
Two ports of the same name (two Midihubs of one model) aren't told apart: only the first is used, and the log says
`<name>: another port of this name, at <address>, not used`. A port another program has open is tried again every
second; the log says `<name>: can't open` once.

The Deluge has code of its own for two controllers, and DeluQ recognizes both by their USB IDs, on the controller's first
port (tested on a PC with stand-in ports, not yet with the controllers):

- **Novation Launch Control XL** (MK1 or MK2): its mute and solo buttons can light with the tracks', with the community
  feature LCXL Mute/Solo LEDs on.
- **ROLI LUMI Keys Block:** set up as it is plugged in, and its keys follow the song's root note, scale and colors.

What you learned to one of them before DeluQ recognized it stays learned.

### Where a MIDI track's notes go

As on a Deluge, a MIDI track has a channel but no port: **every MIDI track plays out of every port at once**, on its own
channel. To play different synths from different tracks, set each synth (or each Midihub port's pipe) to listen on its
own channel.

To make a MIDI track and set its channel (not yet tried on the Push):

1. In clip view, press lower-row button 5 (the Deluge's MIDI button) to make the clip's track a MIDI track.
2. Hold Shift and turn the Master encoder to change the channel. The Deluge's screen shows it as MIDI 1 to
   MIDI 16 (and the MPE zones past them).

### MIDI clock out

Clock out is **on** by default: while the song plays, every port gets MIDI clock at 24 per quarter note, at the song's
tempo, with Start when the song starts and Stop when it stops. Synths and drum machines set to follow MIDI clock follow
DeluQ's tempo.

The Deluge's switches for it are in its [settings menu](#the-deluges-settings): MIDI, CLOCK, OUTPUT for every port, and
MIDI, DEVICES, the port's name, CLOCK OUT for one. Not yet tried on the board.

The engine's MIDI timer runs about every half millisecond, and the MIDI writer, which hands what it sends to the USB
ports, wakes every half millisecond too (and sleeps while no port is plugged in). The writer runs real-time, just
below the engine, while the engine itself runs real-time and the board allows it; the log says
`MIDI writer: real-time (SCHED_FIFO 30)`, or `MIDI writer: not real-time (...)` and why, each time that changes (at
start-up it says "not real-time" until the engine has started). Looking for ports, once a second, is another thread's,
so it doesn't hold the clock up. How steady the clock is on the board **hasn't been measured yet**.

### Plugging in, unplugging

DeluQ looks for USB MIDI ports every second. Plug the Midihub in, or back, and within a second or two its ports are
outputs again: the log says `Midihub MH-24V00BD A: found` for each port, and the Deluge's screen shows
`Midihub MH-24V00BD A attached`. Unplugged, the log says `Midihub MH-24V00BD A: gone` for each.

What DeluQ does so that no note is left sounding. Each of these is All Notes Off (CC 123), which most synths obey;
**a synth that ignores CC 123 can still be left with a note sounding** (stop it on the synth).

- When a port is found (at start-up, or plugged back), it first gets All Notes Off on all 16 channels, so anything left
  sounding from before stops.
- When the song stops, each port gets All Notes Off on each channel that still has a note held, besides the Deluge's own
  note offs.
- A note off that couldn't be sent because the port was too far behind (a flood of MIDI) is made good with All Notes
  Off on its channel as soon as there is room, ahead of anything else to that port.
- A note that was playing when the cable was pulled is let go when the port comes back, by the first point above.

To turn MIDI out off altogether (for a developer): `HEADLESS_USB_MIDI=0` in the engine service's environment. That
also stops the engine's MIDI timer, which nothing else uses.

## MIDI in

Status: built and tested on a PC with stand-in MIDI ports. The board has found a Blokas Midihub and opened its four ports.
**Not yet played through it, or with a real keyboard:** none of this section has been tried on real gear yet.

DeluQ takes MIDI in from the same USB MIDI ports as [MIDI out](#midi-out), as a Deluge takes it from the devices on its
USB host port: notes, CCs, the sustain pedal, pitch bend and MIDI clock. A keyboard plugged into the Midihub can play a
track, be recorded into a clip, turn a knob it has learned, and run the song on its clock. The Deluge's own MIDI
handling does all of it: what works on a Deluge with a USB keyboard should work the same here.

### Which ports

Every USB MIDI port with an input is read, except the Push 2's: the Midihub's four (A to D), and also a device that only
sends, with no MIDI out of its own (some keyboards, pedals and controllers; not yet tried on the board). **Any of A to D
works**: route the keyboard to whichever one your Midihub preset sends it to. Each port is a device of its own in the
engine, named as in [Which ports show up](#which-ports-show-up). It counts as one of the 6 ports; where more
are found at once, those with an output get a place first. A port whose input won't open is used for MIDI out alone; the log says `<name>: opened for output only, no MIDI in from it` once.

The Push 2 is never MIDI in. Its pads, buttons and encoders play the Deluge's front panel, as before, and never reach the
engine as notes or CCs from a MIDI device.

### Playing a track from the keyboard

On a Deluge, notes from a MIDI device play nothing until something listens to them. There are two ways (neither yet
tried on the Push):

- **Learn a track's input:** in song view (Session), hold Automate (the Deluge's LEARN) and press
  one of the track's clip pads, then play a note on the keyboard. That track now plays from that port and channel, in
  every view.
- **MIDI Follow:** the track you have selected plays from a channel you set (MIDI, LEARN, FOLLOW in the
  [settings menu](#the-deluges-settings)). It is off by default, as on a Deluge; once on, it stays on, over a deploy too.

### Recording from the keyboard

With a track's input learned (or MIDI Follow on), record as on the Deluge: press Record, then Play, and play. Notes go
into the track's clip with the lengths you held them. If the Midihub is unplugged while a key is down, the note ends
there (below).

### MIDI learn: a knob on your controller

Learn a CC to a parameter with the Deluge's MIDI learn steps (the Deluge manual, "MIDI learn"), with Automate as the
Deluge's LEARN button and the Push's pads as the Deluge's: hold LEARN and the parameter, then move the knob on your
controller. Not yet tried on the Push.

The Deluge's MIDI input device differentiation setting (off by default, and in the settings menu) decides whether a
learned knob listens only to the port it was learned from. Off, the same CC from any port turns it.

### Following MIDI clock in

Clock in is **on** by default, as on a Deluge: Start from the port starts the song on the outside clock, each MIDI clock
moves it, Stop stops it, and the HDMI screen's BPM tile shows EXT. Song position pointer is followed too.

How steady DeluQ follows an outside clock on the board hasn't been measured. A clock is timed when the engine's MIDI task
reads it (that task runs every half millisecond to 2 ms), not when it arrived at the board (a Deluge times it to the USB
interrupt). Clocks that pile up while the engine is held up (a stall) all come out stamped with the time they are read,
so the tempo can wobble after one.

DeluQ also sends clock out of every port (see [MIDI clock out](#midi-clock-out)). If the Midihub sends DeluQ's own clock
back in, the Deluge ignores the echo at the start, but route the Midihub so that it doesn't.

### Echoes and sysex

- **MIDI thru:** the Deluge's MIDI thru setting (off by default, in the settings menu) sends what comes in back out of
  every port. Leave it off: with the Midihub routing a port's out back to its in, or to a device that echoes, the
  notes go round and round.
- **Sysex** longer than 256 bytes is dropped whole; shorter sysex reaches the engine.

### Unplugging with a key held

When a port goes (the Midihub unplugged), the engine is given a note off for each key still down on it, and the sustain
pedal up, before the port is let go. Nothing stays held, and a note being recorded ends where the cable was pulled. A
Deluge leaves such a note held.

The same happens when the engine service stops (a restart, a deploy, a shutdown) while you hold a key, the pedal or a pad
of the Push: a synth that you play through a MIDI track gets the note's own note off and the pedal up, and then All Notes
Off as before. So it goes quiet even if it ignores All Notes Off. Tested on a PC, not yet tried on the board.

## Bounce: a song to a WAV file

Status: works on the board (2026-12-25): a song of 110.7 s was written in 19.8 s. **But a song that plays meanwhile can
suffer:** in ten minutes with six rounds of copying and bouncing, the live engine played 70 late periods. Which step does it
isn't known yet, so for now don't bounce while you listen or record. Nothing installs it on the board yet (see
[Coming](#coming)).

A bounce renders a song to a WAV file without playing it: faster than real time, with an engine of its own
(`deluq-bounce`), beside the live engine. On a PC, four bars took about a twentieth of their length; on the board that one
song took about a sixth of its own. It depends on the song.

```
scripts/bounce.sh [--tail <seconds>] [--card <card.img>] <song> [<out.WAV>] [<bars>]
```

For example, `bounce.sh HEADLESS` bounces the card's `SONGS/HEADLESS.XML` (one bar, 2.4 s) to
`~/deluq-share/RECORDINGS/HEADLESS-bounce-20261221-231500.WAV`, and `bounce.sh --tail 3 MYSONG mysong.wav 16` bounces
16 bars of `SONGS/MYSONG.XML` and 3 seconds of reverb and delay after them to `~/deluq-share/RECORDINGS/mysong.wav`.

- **The song:** a name (`MYSONG` or `MYSONG.XML`, in the card's `SONGS` folder), a path on the card
  (`SONGS/MYSONG.XML`), or a song file on the board (e.g. one copied into `~/deluq-share`), which the bounce puts into
  its own copy of the card first. The synths, kits and samples a song uses must be on the card either way.
  **Samples** play in full: the bounce waits for each to be read from the card, however far ahead of real time it
  renders.
- **The WAV:** 44.1 kHz, stereo, 24-bit PCM: exactly what the engine would send to your audio interface (its 24 bits), master
  volume included. A bare file name goes in `~/deluq-share/RECORDINGS` (`DELUQ_SHARE` sets another share folder);
  a path goes where it says; left out, the name is `<song>-bounce-YYYYMMDD-HHMMSS.WAV`. The
  folder is made if needed. As a take, it is a hidden `.<name>.part` until it's finished, then renamed over any WAV
  already at that path.
- **How long:**
  1. `<bars>` given (any number above 0 up to 10000, e.g. `2.5`): that many bars of the song's time signature, from the top, as
     it plays when you press Play right after loading it (the arrangement, if the song was saved in the arranger,
     else its clips).
  2. Otherwise, if the song has an arrangement: from the start of the arrangement to the end of its last clip, played
     as the arrangement.
  3. Otherwise, its longest clip's loop: one pass of its clips, as they play after loading the song. A clip that is on counts for as
     many rounds as it takes until all its notes have been heard, 64 bars at most: notes that play every so many rounds, rows with
     lengths of their own, there and back. So such a song's bounce is longer than before this was so, and has notes that were missing.
  Bars and loops are counted at the song's saved tempo. An arrangement that changes the tempo ends where its last clip does (or
  the bars given), to within a few hundredths of a second.
- **The tail:** `--tail <seconds>` (up to 600) renders that much more after the end with the song stopped (as the Play
  button stops it), so reverb and delay ring out. Without it, the file ends exactly at the song's end.
- **The length is exact:** the number of frames is the song's length to the sample, however busy the board is. A busy
  board only makes the bounce take longer.

What it leaves alone, meant to let the live engine play on (it isn't enough yet: see the status above):

- **The card:** the engine writes to its card even when it only loads a song (its settings files, the song
  favorites), so the bounce never runs on the card itself: it copies the card image (192 MB, about 516 MB with the
  factory content, into `/tmp`, a RAM disk) and works on the copy, which it deletes again. The card image is only read, so it can even be read-only. If the
  live engine saves while the copy is made, the copy is made again (up to 5 times). That catches a save that changes
  the image during the copy, not one the engine has only half written to the image when the copy starts and
  finishes after it: a bounce made while you save a song may then not find that song. Bounce when you aren't saving.
- **Nothing else is opened:** no sound card, Push 2, MIDI port or HDMI screen, and it doesn't take the board's lock
  (so it doesn't wait for the engine service to stop, and a run script doesn't wait for it).
- **The CPU:** it runs at the lowest priority (`nice 19`, idle disk priority, never real-time), on the board's
  first core only (`BOUNCE_CPUS` picks others). The live engine's audio threads are real-time, so they take the CPU
  from the bounce whenever they need it. A second engine needs little memory next to the board's 3 GB free.

It prints one line when done, with the length, the peak level and how fast it rendered, and exits 0. If it fails (a
song not on the card, the disk full, longer than the WAV format's 4 GB, also if only a tempo that slows down makes it so), it says why, removes its `.part` without
changing any older WAV at that path, and exits 1.

### Every track as a file of its own

Built and tested on a PC, in the board's build too (emulated); **not yet tried on the board,** and nobody has listened to it.
The rule above goes for it too: not while you listen or record.

```
scripts/bounce.sh --tracks [--tail <seconds>] [--card <card.img>] <song> [<folder>] [<bars>]
```

`bounce.sh --tracks MYSONG` makes the folder `~/deluq-share/EXPORTS/MYSONG-20261230-101500`, with a WAV for each track of
the song. `EXPORTS` isn't synced: its files stay in the shared folder and never go onto the card.

- **The files:** `01 BASS.WAV`, `02 DRUMS.WAV` and so on, numbered as the columns of the song view. A track that makes no
  sound has none, and neither has a MIDI or CV track, so those numbers are missing. What the song's reverb gives back is `REVERB.WAV`, and HAZE's sound `HAZE.WAV`.
- **A kit** is a file for each of its drums that sounds: `02 DRUMS 01 KICK.WAV`, by the kit's number and name and the drum's place in the kit. Drums that choke each
  other do so in their files. The kit's volume, pan and ducking are on each drum. What the kit does to all its drums together, with a filter, a delay or a compressor of
  its own, can't be split: the drums' files are without it, and the whole kit is there too, as `02 DRUMS.WAV`. Use that or the drums, not both.
- **What is in a track's file:** what the track adds to the mix, with its own effects, delay, volume, pan and ducking. Without
  reverb, HAZE, and the song's effects, volume, compressor, master glue and master limiter.
- **They fit together:** all begin with the song's first beat and are equally long. The tracks and `HAZE.WAV` add up to the mix as it is ahead
  of the reverb and the song's effects, exactly, but for a few rounding steps of 24 bits from a kit's drums or a track with a compressor of its own. A kit with effects
  over all its drums does so with its own file, not its drums'. `REVERB.WAV` is as loud against them as the reverb is in the song. If the arrangement
  moves the song's volume, a fade-out for instance, the reverb's file doesn't have that either, as the tracks' haven't: it is as if the volume had stood still. So together they aren't the
  sound of a bounce of the mix, which has the song's effects.
- **How long:** as above, but for a song without an arrangement: the clips that are on in the song view play until all
  their loops start together again, 64 bars at most (it says so if they haven't met by then). Notes that play every so many rounds
  are waited for too.
- **The tail:** the files go on until everything has died away (nothing above -72 dB for 5 seconds), 60 seconds at
  most. A track that still sounds then is named, with `CUT OFF`. `--tail` sets the seconds yourself.
- **The format:** 44.1 kHz and 24 bits. One channel where left and right are the same in every bit, else two.
- **Room:** a minute takes 16 MB for a track in stereo, 8 MB in mono. Silence takes none on the board's disk, but it does once the
  files are copied elsewhere. There is no check beforehand whether they will fit.
- **While it runs** the folder is hidden (`.<name>.deluq-tracks`). It gets its name once every file is on the disk. A
  folder of that name that is there already is never touched: it says so and stops. What a power cut leaves is removed by the
  next export.
- **Samples that are missing** from the card, or that the engine can't play, are named, and the exit status is 1: the files are there, and silent
  where those samples would sound.
- **When a file fails,** a full disk for instance, the line says which track is `MISSING` and why, the other files are there, and the exit
  status is 1. A track too loud for its file is marked `CLIPPED`: turn it down and export again.
- **When the disk is full after the WAVs** of an export with loops (below), they are kept: the folder's name then ends in `INCOMPLETE`, the message says which of
  the lists, the set and the report are missing, and the exit status is 1.

### Every clip as a loop

Built and tested on a PC; **not yet tried on the board.**

```
scripts/bounce.sh --clips [--notes] [--tail <seconds>] [--card <card.img>] <song> [<folder>] [<bars>]
```

This makes the folder that `--tracks` makes, with all that is in it, and more:

- **`Clips/01 BASS - SECTION 1.WAV`** and so on: a WAV for every clip of the song view, by its track's number and name and its section, which counts
  from 1 as the [Master knob](#the-master-knob) does. A second clip of the track in that section ends in `CLIP 2`. The names stay the same from one
  export to the next, unless you move, add or rename tracks, or move the clip to another section. It doesn't matter whether a clip is on, off,
  soloed or waiting to start. Clips that are only in the arrangement aren't here: the tracks' own files have those.
- **`Clips/02 DRUMS 01 KICK - SECTION 1.WAV`:** each drum of a kit has a loop of its own, all as long as the kit's clip. A drum that makes no sound in a section has none
  there, and the list names it. A kit with effects over all its drums has its whole loops too, as for the tracks.
- **`Clips/REVERB AND HAZE - SECTION 1.WAV`:** what the song's reverb and HAZE give back of all the section's clips together, as a loop.
- **`CLIPS.TXT`:** the list of them, with what isn't in a loop as the clip plays it. The command prints the same.
- **`CLIPS.JSON`:** the same for other programs, with each file's exact length in beats and the song's tempo.
- **`MYSONG.als`** and **`REPORT.TXT`:** [a set for Ableton Live](#a-set-for-ableton-live) that has the loops in place.

**What a loop is.** The clip as it sounds once it has gone round before: the echoes and the release of its last notes are in its start. It has
what a track's file has: the track's effects, not reverb, HAZE or the song's effects. The last 5 ms fade into what the clip played just before
the loop starts. A click already in the song when a sample restarts stays in the loop. A free-running oscillator held across the end changes its phase there.

**How long.** As long as the clip, at the song's saved tempo. Longer, in whole rounds, if it takes more until everything in it comes round together, 64 bars at most: rows with lengths of their own, there and
back, notes that play every so many rounds, samples that take turns (round robin), swing, an LFO in time with the song, and what ducks it. A clip shorter than a beat is in its file
several times. The list says how many times round.

**Its length in samples** is the exact one to the nearest sample. In a program that plays loops by the beat nothing adds up. One that repeats the file as it is, sample after sample,
drifts by up to half a sample each time round: for a bar at 97 BPM that is 13 ms in an hour.

**The clips of a section play together** while they are rendered, so a kick ducks the bass as it does in the song. Tracks without a clip in the section are
silent: what isn't ducked for that reason is told of.

**The reverb and HAZE** loop is as long as it takes until all the section's clips come round together, 64 bars at most, and the reverb of its end is in its start. It belongs to
the section as a whole. A second clip of a track in a section has one of its own, with the section's other clips.

**What a loop can't hold** is in the list, clip by clip: notes that play by chance, or wait for Fill, or for the first or last time round;
an LFO, chorus, flanger or phaser that runs at a speed of its own; random LFOs and arpeggios, and samples picked by chance; rows that don't meet within 64 bars; and a sound that hasn't died away after a
minute. The loop then has one round of it as it fell. For a kit's drum the list says only what goes for that drum.

**Time and room.** Each section is rendered by itself, at least twice through, and each clip more of one track in a section takes another
render. A minute of loops takes the room that a minute of a track does.

### A set for Ableton Live

A small set in this form, with one track and one loop, has been opened and played in Live 12.4.16 on a Mac. A whole song, FIVE ENGINES with `--notes`, opens and plays in Live 12.4.17: 4 tracks as notes with the plugin, 16 as audio. **Not yet tried:** a kit's group, the muted track, timing over
minutes, a tempo change, moving the folder, and the board. Older Lives than 12.4 won't open it.

`bounce.sh --clips` puts it in the folder with the loops. Open `MYSONG.als`: the song is in the Session view as in DeluQ's song view.

**Audio, or notes too.** All tracks are audio, so the set needs no plugin. With `--notes`, `bounce.sh --clips --notes MYSONG`, a synth track that a plugin plays as DeluQ
does comes as notes: a MIDI track with looping MIDI clips and the plugin on it, set to the track's sound, so you can change both. Every other track is audio. The loops of the tracks with notes are in `Clips` in either case. Which
plugin a track needs depends on its synth, and `REPORT.TXT` says it for each track:

| The track plays | Plugin, as VST3 on that computer | Tried in Live |
|---|---|---|
| FM1-8P, 303, MINI, DRUM, RXL or M24 | **DeluQ**, 0.1.82 or later. It isn't released yet, so there is nothing to install | One song (January 1, 2027) |
| One of the Deluge's own synths: subtractive, FM (DX7 too) or ring modulation | **DelugeSynth**, 0.3.0 or later: another developer's plugin, from the project deluge-vst. 0.2.0 plays the same sounds, but each note up to 1.5 ms late | **Not yet** |

Since so little has been tried in Live, you have to ask for notes.

With `--notes`, a track is notes only if all of this is so, and else `REPORT.TXT` says what stands against it:

- It is a synth track. Kits and recordings are audio.
- On DRUM, N SLOPE, EQ FREQ, EQ GAIN and N WIDTH are at their defaults. Even a change to EQ FREQ alone with EQ GAIN at 0 dB makes the track audio. The plugin would play a KICK in its place.
- All its clips have the very same sound, since there is one plugin on the track. A clip with a knob set differently makes the track audio.
- Nothing in its sound moves in a clip, and there are no bends or pressure. How much goes to the reverb may differ and move: that is audio in any case.
- Its notes are the same every time round, or every so many rounds: no chance, Fill, or first or last time only, no sounds locked to notes, not backwards, and no note that sounds on over the end of
  the loop. Swing is in the places of the notes, but an arpeggiator that swings is audio.
- No other track ducks it.
- Its sound has nothing that the plugin lacks or may play otherwise. On DeluQ's own synths, any of these makes the track audio:
  - pan away from the middle, or a modulation (a patch cable) to pan;
  - a modulation effect (chorus, flanger, phaser, trio and so on), the compressor, a stereo width, or bitcrush or decimation of the smooth kind. The Deluge's old kind is fine;
  - an LFO that is patched to something and warbles or is in time with the song;
  - LFO 1, LFO 3 or the sidechain patched as unipolar to the track's volume, delay, arpeggiator rate or an LFO's rate, or patched there with its depth set by another modulation;
  - envelope 1 with no sustain and a decay no longer than its release, except on DRUM and RXL or with the arpeggiator on. DeluQ then never lets go of a note, and Live does;
  - an envelope of one of the newer forms, portamento, smooth saturation or the lowpass gate. Most of these aren't heard on DeluQ's own synths, but the track is audio all the same.

  Settings at their defaults don't count, nor does a modulation turned down to nothing. What only the Deluge's own synths have (oscillators, samples, FM modulators) doesn't either.
- **On the Deluge's own synths** it is stricter: what isn't known to sound the same in DelugeSynth is audio. That plugin has the engine of the Deluge's firmware 1.3. These stay audio:
  - **samples and wavetables:** the export can't put the files into the plugin yet;
  - a supersaw, the complex and physical synth modes, the lowpass gate, a stereo width, smooth distortion, a lowered sample rate of either kind, and the newer envelope forms;
  - a modulation effect, unless it is a chorus with no depth;
  - a unipolar modulation, one whose depth is modulated, and one of a filter's morph when nothing else brings that filter in. How hard a key is pressed may be
    unipolar, as it usually is;
  - an analog square whose pulse width is modulated or all the way down;
  - a 12 dB or 24 dB low-pass filter that is modulated and can open all the way with it, and a ladder high-pass filter with its resonance above 25 or modulated;
  - LFO 1 or 3 in time with the song, if it is patched to something. LFO 2 and 4 may be;
  - whatever plays by chance: random modulations, a sample-and-hold, random walk or warbling LFO that is patched, and chances in the arpeggiator. Also an arpeggiator that isn't in time with the
    song, or has a rhythm, a sequence length, chords or repeated steps;
  - envelope 1 with no sustain and a decay no longer than its release, with the arpeggiator off, as above;
  - any setting that nobody has compared yet. The report names it.

- **A track for each track,** in the same order, with its name and the nearest of Live's colors. A track without a loop is there too, empty: a MIDI or
  CV track, or one that is silent.
- **A kit is a group** of its name, with a track for each of its drums that sounds in the song view. If the kit has effects over all its drums, the drums are without
  them, and the group has one more track, `WHOLE KIT`, muted. To hear the kit as on DeluQ, unmute that and mute the drums.
- **`REVERB AND HAZE`,** the last track, has what both add, with a clip for each scene that sends to them. It goes with the scene as a whole: a track that you mute or
  change goes on sounding in it, as does the reverb of the round before as you launch a scene. Mute it to put a reverb of your own on. A song that sends nothing to
  either has no such track.
- **A scene for each section,** `SECTION 1` and so on, in its color. Launching one stops the tracks that have no clip in it.
- **A looping clip where they cross,** with the clip's own name if it has one, and as long as the clip to the beat. Audio is warped. Clips of different lengths in a scene
  go on looping against each other.
- **A second clip of a track in one section** is in a scene of its own after it, `SECTION 1 CLIP 2`. Launched there it takes the first one's
  place, and the section's other clips play on. If the kick changes and the bass plays on, the bass keeps the first scene's ducking.
  It can't follow the new kick. `REPORT.TXT` names the scene and the tracks.
- **Tempo and time signature** are the song's. If a section has a time signature of its own, each scene sets one. Live's tempo goes from 20 to 999 BPM: a song outside that gets the
  nearest, and the report says so.
- **Levels:** every fader is at 0 dB and every pan in the middle, as volume and pan are in the audio already, and in the plugin's sound.
- **A scene adds up** to the same section on DeluQ ahead of the song's own effects, to within 66 dB under full scale (tested with a song made for it, with the kit's
  `WHOLE KIT` where it has effects). What plays by chance or at a speed of its own is off by more, and the report names it. In a song whose own volume is turned far
  down, the reverb's faint noise comes up with it.
- **`REPORT.TXT`** says for each track what became of it, clip by clip where something is missing or isn't as on DeluQ, and what the set leaves
  out.
- **Before you pass a set on,** look at the report's last part. It lists the samples and wavetables the song names, by column, track and drum.
  Each is marked `played`, `not played` or `missing or can't be played`. A file counts as played if the engine selected it while rendering a loop
  or a full-length track that was kept. A sample for a silent drum or a note outside the range you played can be on the card and still be marked
  `not played`. Recordings are listed separately by folder. Check the terms before sharing factory samples or samples from a pack. A drum in
  a file of its own can be close to the original sample.

**Not in the set:** the song's own effects and master, and the arrangement. The tracks' full-length files, with `REVERB.WAV` and
`HAZE.WAV`, are beside the set: all begin together, so you can drag them into Live's Arrangement. Those are all audio.

**Move the whole folder,** not the set alone: it finds its files by their place in the folder, `Ableton Project Info` (empty) included.

### Export from the Push

**Not yet tried on the Push or the board.** Tested on a PC: the Push's own messages open the page, start an export and cancel
it against a stand-in for the exporter, and one export runs with the exporter itself beside the playing engine. How long it
takes on the board, and whether the instrument stays free of late periods while it runs, nobody has measured.

The same export as `bounce.sh --tracks MYSONG --clips`, started on the Push: the tracks' full-length files, the clips'
loops and the set, in a folder of its own in the shared folder's `EXPORTS`, named by the song and the date and time. It is
of **the song as it is now**, with work you haven't saved; the song isn't saved by it, and Undo's history stays.

**The way in:** hold **New** and press **Record**, in any view. Or on the song's page of the Device page (COMP or KNOBS),
**upper button 8**, lit dim, under its key `EXPORT`. The page opens over what was there. Both need an exporter beside the
engine (`deluq-bounce`, which a deploy installs with it) and a shared folder.

**New and Record were the Deluge's own shortcut** (SAVE held and RECORD): in song view and the arranger they start its stem
export, to `SAMPLES/EXPORTS` on the card. With an exporter that shortcut is gone from the Push, for those two buttons open
this page instead; the Deluge's own export stays in its menu (Export Audio). Without an exporter there is no key and no
page, and the two buttons are the Deluge's shortcut as before.

**Ready.** The page says what will be exported, the room it takes as a range (`202-403 MB`, since nobody knows beforehand
which files come out in one channel), what is free in the shared folder, and how long it will take. Free is less than a
computer shows: the 200 MB that always stay free are off it, and so is the room for the exporter's copy of the card, as big
as the card, which it needs on that disk while it works. Room and time are reckoned from the song without rendering it, and
are rough: a file's tail is counted as 10 s for the room.

| Control | What it does |
|---|---|
| **Encoder 1** | TRACKS: the full-length files are of the `ARRANGEMENT`, of the `SONG VIEW` (the clips that are on, until their loops meet, 64 bars at most), or `NONE`: the loops alone |
| **Lower buttons 1 and 2** | `EXPORT`. While the song plays it says `STOP AND EXPORT`: it stops the song as Play does, then exports |
| **Lower buttons 4 and 5** | `LOOPS ONLY`, offered when there is no room for the full-length files |
| **Lower buttons 7 and 8**, **Undo** | `CLOSE` |
| **Master** | Turned, it moves between the keys; pressed, it presses the one that is filled. While the song plays that is `CLOSE`, so a press by habit never stops the music |
| **Session, Clip, Note, Mix, Device** | Close the page and do what they do |
| **Play** | As ever |

The pads don't play while the page is open. In place of the export key the page says what is in the way: recording is on
(Record works there, to end it), a WAV take runs, another export is running, the shared folder can't be written, a song
loads, or there is no room. A press means what the display said: if the song has begun to play since, nothing starts and the
page shows the new words.

**Working.** A bar, the percent, the step (`SONG`, `TRACKS`, `LOOPS`, `SET`) and, once it can be told, the time left. **The
song stays stopped and the Push is held:** only `CANCEL` (lower buttons 7 and 8) works, and MIDI Start and Continue from
outside do nothing. Nor do the learned MIDI commands that would start, record or change the song: play, restart, record,
both loops, undo, redo and next song. Keys on a MIDI keyboard play as ever. `CANCEL` keeps nothing. Stopping the engine
service cancels the export first. The exporter runs at the lowest priority, on the one processor that isn't the engine's
(`DELUQ_EXPORT_CORES` in the engine's environment names others, by their numbers with commas: `0,1`, not `0-1`). Its copy of
the card is in `deluq-export-temp` beside the shared folder while it works (`DELUQ_EXPORT_TEMP` names another place).

**The end.** The page stays until you close it: the folder's name, the files and their size, or `EXPORTED, BUT CHECK n
THINGS` with the list (the folder's `REPORT.TXT` has it all), or `EXPORT FAILED` with what to do; then nothing was kept. The
folder shows up in `EXPORTS` only when it is whole. What a power cut left of one, and of its copy of the card, is cleared
when the engine starts, and the Push says so once, for 3 s: `THE LAST EXPORT WAS CUT OFF AND CLEARED`. The page says it too
the first time it opens after that.

**The HDMI screen** has `EXPORT` with the percent and a bar in the place of the mode's line while it works, then
`EXPORT DONE`, `EXPORT: CHECK n` or `EXPORT FAILED` for as long as the Push's page shows the end.

**Not there yet:** New and Record left alone while a menu or a browser is up: they open the page there as well; SYNTHS,
tracks as notes with a plugin.

## Known limits and quirks

| What happens | Ticket |
|---|---|
| A monitor plugged in after boot, or plugged back, should come on by itself within a few seconds; not yet tried on the board. Only in the kiosk-only session (the one DeluQ boots into), not the desktop. | x2wc6nsg |
| After a firmware freeze ([If the engine freezes with an error](#if-the-engine-freezes-with-an-error)), a pad or button let go while it was frozen still counts as held: press and release it again. The Deluge's screen can stay blank until you change the view or turn something. Both as on a Deluge. A crash (not a freeze) still ends the engine and loses unsaved changes; the service starts it again. | 1xh6b3ca |
| The engine has more memory than a Deluge: its own objects use the board's memory, not the Deluge's 64 MB, so samples are freed later than a Deluge would (a song that runs out on a Deluge may not here). | j3j0pspo |
| Unplugging the Push 2 while holding pads or buttons releases them all for the firmware, but only pads held in Note view with Repeat on have been tried on the board. Everything else (Shift and the other buttons, the scene and upper-row buttons, pads in other views) is covered by the engine's own tests and not yet tried on the real Push. If one ever stays held, press and release it again. | cvkp2qx6 |
| Repeat outside Note view is still TRIPLETS; stutter isn't built. | xgxt6g5o |
| While recording over existing notes, a repeat that falls on a note already in the clip is neither heard nor recorded until that note ends. | xgxt6g5o |
| Two pads on the same note each retrigger it. | (from PR #41) |
| The first run after power-up can have a few underruns while the board finishes booting. | 56ex2n4t |
| Many notes at once: the engine should cut notes and make voices cheaper only when it is really short of time, as a Deluge does, not at 8 held notes with the board nearly idle. Tested on a PC (8 held notes, none cut); not yet tried on the board. | 469ya8a6 |
| A developer's test run on the board stops the engine: the song starts afresh afterwards. | |
| A deploy replaces the card. What is only there goes into the shared folder first ([what a deploy keeps](#factory-sounds-and-your-own-song-on-the-card)). Songs, sounds, samples, note patterns, MIDI presets, device definitions and DX7 banks come back from the shared folder, and the [settings](#the-deluges-settings) stay. | zrpaae49 |
| A MIDI track plays out of every USB MIDI port at once: there is no choosing a port per track, only a channel (as on a Deluge). | exz8vwb8 |
| MIDI clock in is timed when the engine's MIDI task reads it (every half millisecond to 2 ms), not when it reached the board; clocks piled up after a stall come out stamped "now", which wobbles the tempo. Not measured. | v6gzc943 |
| A USB MIDI device that only sends (no MIDI out of its own) is read too, but that hasn't been tried on the board with a real one. | r7x3v8iq |

## Troubleshooting

To read the engine's log, from the development machine:

    ssh arduino@<board> journalctl -u deluq-engine -n 60

What to look for:

- `engine up ... s: song playing, 0 underruns (0 new), worst audio call ... us, audio load ... %; engine late ...;
  longest gap between audio calls ... us (... us on CPU); output latency ... ms ...`: the status line, one every 300 s. `song stopped` means the
  song isn't playing; `no sound card` means your audio interface isn't there. The figures after `engine late` are explained in
  [It plays until it is stopped](#it-plays-until-it-is-stopped).
- `first late moment: ...`: when the engine first played a glitch, and what it was doing. Explained in the same place. No
  such line: none so far.
- `sound card (any USB interface) not there (...)`, `gone`, `still not there after ... s`, `found after ... s`:
  [your audio interface](#your-audio-interface). The reason is in brackets. `host_audio: hw:EVO4 at 44100 Hz ...`
  names the one that plays, and `passed over: ...` one that couldn't.
- `Push 2 colors: ...`: whether DeluQ knows the Push's factory colors. See
  [The Push's own colors](#the-pushs-own-colors).
- `Push 2 display: gone`, `Push 2 MIDI: gone`, then `found`: the Push 2 unplugged and plugged back.
- `Push 2 MIDI: messages for it were dropped while its port was full: shown everything again`: the Push stopped taking
  messages for a while, so some lights would have been wrong. DeluQ starts it afresh, which lets go of any pad or button
  you were holding. (Passes the tests with a pretend Push; not yet seen on the real one.)
- `Midihub MH-24V00BD A: found`, `gone`: a USB MIDI port (here the Midihub's port A) plugged in or unplugged. See
  [MIDI out](#midi-out).
- When the service stops, summary lines: whether the Push 2 was ever found (`push 2 display: found` or `NOT found`,
  `push 2 midi: User Port open` or `NOT found`) and how many times it was opened, the underruns and the peak level,
  then `engine late: ...` and `culls: ...`, the engine-late figures for the whole run.

### No sound

1. Look at the HDMI screen. ENGINE STARTING: wait 20 s. ENGINE NOT RUNNING: go to step 3.
2. If the HDMI screen shows the song playing (BAR.BEAT moving) and OUT shows a level, the engine is playing: check
   your audio interface's volume, its headphone or speaker output, and its cables. On a mixer, check that the USB channels 1 and 2 are
   what you hear, and that they are up.
3. Check your audio interface is plugged into the board. Without it the engine runs silent and tries the card every 5 s: the
   HDMI screen shows STOP, and the log says `sound card (any USB interface) not there`. Plug it in; the song starts by itself.
4. If BAR.BEAT says STOP, press Play.
5. Still nothing: restart the service, `ssh arduino@<board> sudo systemctl restart deluq-engine`, or power-cycle
   the board.

### The sound card plays slow or fast

The HDMI screen says `EVO4 PLAYS 9.8 % SLOW: REPLUG IT` over the track strips (with your interface's name and figure), and so do the log and
the status line. The interface takes the sound more than 0.3 % too slowly or too fast, though nothing else looks wrong: the song drags, with small
holes in it. It takes the engine 20 to 30 s to be sure, and as long to take the message away once it is right.

1. Unplug the interface and plug it back in. The song goes on by itself.
2. If it comes back, try another socket of the USB hub, or another hub.
3. Still there: that interface doesn't keep its rate on this board. Use another, and tell us its name.

`XR18 AT 96 KHZ: SET 44.1 OR 48` is another message: see [Your audio interface](#your-audio-interface).

(Passes the tests with a pretend card; not yet seen on the board since. It did happen there, with a shorter buffer: 39,757 samples a second for a day,
and only the clock's figure showed it.)

### A blank HDMI screen

- **Monitor plugged in after boot, or plugged back** (x2wc6nsg): wait 5 s. The kiosk-only session looks for a
  monitor every 2 s, turns its output on, and the HDMI screen starts again at the monitor's size; `kiosk.log` on the
  board says `monitor watch: DP-1 is plugged in: turning it on`, then `the screen is now 1920x1080: starting again`;
  for a monitor plugged back, `monitor watch: DP-1 is plugged back: setting its mode again`. Not yet tried on the
  board; a board gets it with `./hdmi-kiosk.sh kiosk-only`. If it stays blank, power-cycle the board with the monitor
  connected, or, from the development machine, turn the output on and restart the kiosk by hand:

      ssh arduino@<board> 'DISPLAY=:0 xrandr --output DP-1 --auto; pkill -x HdmiKiosk'

  (The kiosk-only session starts the kiosk again by itself. This is the fix that worked by hand in x2wc6nsg.)
- **ENGINE STARTING or ENGINE NOT RUNNING in the middle:** no engine. See ENGINE STARTING and ENGINE NOT RUNNING, above.
- **Nothing at all, monitor on before boot:** check the monitor's input and cable, then power-cycle the board.

### The Push 2 shows nothing

1. Check the Push's power supply is connected and switched on, and its USB cable goes to the board.
2. Wait a few seconds: the engine looks for the Push every second. Unplug its USB cable and plug it back.
3. Check the log for `Push 2 display: found` and `Push 2 MIDI: found`. If they never come, restart the service
   (`ssh arduino@<board> sudo systemctl restart deluq-engine`; this loads the song afresh).
4. **Strange colors on the pads in another program**, after DeluQ: DeluQ's colors are still in the Push. Switch the Push
   off and on: its own come back. To have DeluQ put them back by itself at every stop, teach it once: see
   [The Push's own colors](#the-pushs-own-colors).

## Coming

Planned and not built yet (from `docs/push2-ux-spec.md` and the Dex task list), grouped by where it shows up. Nothing
here works today. The features for later have no plan or date yet.

### M24

- **FM BASS, FM KEYS and FM PADS,** with sounds of our own.
- **Still to hear on the board:** the presets, with the controls and the map of models to try on the Push.

### HAZE

- **Still to try on the Push and hear on the board,** with its cost there to measure
  ([HAZE, a texture effect](#haze-a-texture-effect) is built).
- **STRETCH,** a third mode that reads the held second slower.

### MINI

- **The rest of a sound:** a way to set the oscillators, the mixer and the loudness contour without a preset file.

### FM1-8P

- **Bank import on the share:** `.syx` and `.fm18p` files dropped there become presets by themselves. Until then, make
  them on a computer ([Your own patch banks](#your-own-patch-banks-as-fm1-8p-presets)).
- **A cleaner output:** the synth's sound taken before its soft clip, when fm1-8p offers it.

### Push 2

- **Native Push pages:** per-view soft keys on the buttons above and below the display, named parameters on all 8
  track encoders, Device banks, the Deluge's parameter buttons (Dex ue7ubxax).
- **Device page, more:** the eight buttons above the display choosing which pair of parameters the gold knobs turn,
  on tracks without an FM1-8P, 303, MINI, DRUM, RXL or M24 sound (the page is built: [The Device page](#the-device-page)).
- **Song on the Device page:** its filters, delay, reverb, level and width, beside its compressor (built:
  [The song on the Device page](#the-song-on-the-device-page)).
- **Mix page, more:** reverb, delay and sidechain sends on the encoders, Stop Clip, TRACK n headings over the
  Deluge's own names as on the HDMI screen (the page is built, with meters, volumes, pans, track select, Mute and Solo:
  [The Mix page](#the-mix-page)).
- **Saving a drum or a kit from the Device page** (the third build).
- **Popups drawn natively** on the Push display, not as the OLED picture (Dex iw2tgroa).
- **Name entry** on the Push for songs, sounds and kits (Dex g1vm7tm1).
- **Note repeat follow-ups:** stutter in other views (Dex xgxt6g5o).
- **Setup view:** a Sync share key there, beside the Setup + Browse shortcut.
- **Browse blinking** while Setup is held, as a hint for the shared folder's sync.

### HDMI screen features

- **HDMI screen, more:** the Deluge's OLED screen docked on its own in place of the whole Push picture for menus;
  the playing section in the header; each track's volume as a number and its pan in its strip; a bar over the 8 strips the Push's Mix
  page shows. Each needs data the engine doesn't give the screen yet (the screen itself is built:
  [The HDMI screen](#the-hdmi-screen)).

### Sound and engine

- **Bounce on the board:** a bounce that doesn't disturb the song that plays, and `bounce.sh` installed in
  `~/deluq-kiosk` with the engine (`deluq-bounce` is, from the next deploy on, for the export from the Push; [Bounce](#bounce-a-song-to-a-wav-file) itself works there; Dex do48d05c).
- **Still to try on the board:** the [export from the Push](#export-from-the-push). Its time and its cost there are to be measured,
  and playing on while it exports is to be built.
- **Synth tracks as notes in an export from the Push:** for now all is audio there. With a command, `--notes` asks for them:
  [every track as a file of its own](#every-track-as-a-file-of-its-own), [every clip as a loop](#every-clip-as-a-loop) and [a set that has the loops](#a-set-for-ableton-live).
- **Lifting the Deluge's voice and CPU limits,** as a setting, off by default (Dex jgxd6vmf, yl3gthpd).

### Features for later

- **HDMI stage 3:** a big-screen editor view (Dex dfz2pbc5).
- **Ableton Link tempo sync** (Dex 9dfi8ggz).
- **More FM-1 synth engines:** others from FM-1 custom firmwares, as synth types inside the engine, the way FM1-8P,
  the 303 and MINI already are (Dex sxaamdpx).

## Keeping this manual current

This manual describes `master`. Every pull request that changes what Eric can see
or do (the Push mapping, the Push or HDMI screens, the engine service, the songs on the card, the engine patches)
updates this file in the same pull request, or says why not on a line of its body: `no manual change: <reason>`.
CI's `manual` check enforces it (`scripts/manual-check.sh` lists exactly which files count). Describe only what is
merged and works; mark what has not been tried on the hardware; move items out of [Coming](#coming) when they land.
