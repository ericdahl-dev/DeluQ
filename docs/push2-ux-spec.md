# Push 2 interaction design spec

How DeluQ is played from an Ableton Push 2: what every Push control does in every view, what the Push display and
the optional HDMI screen show, and how each piece is built. For Dex ticket quut810b ("Surface: play the Deluge from
the real Push 2"), under the Push 2 surface adapter (7t1js4ih). It replaces nothing in docs/push2-mapping.md, which
stays the inventory of controls; this doc is the design built on it.

Date: 2026-12-12. Status: accepted by Eric, 2026-12-12 (section 12). It follows Eric's decision of 2026-12-12, 21:07: "I am not trying
to interface with a real Deluge. If we can be better, be better." That decision is recorded in ADR 0006
(docs/adr/0006-engine-patch-layer.md), which lets DeluQ carry a marked series of engine patches. Section 12 records
Eric's decisions: the changes to his earlier answers and his answers to the design questions. Section 14 lists
follow-ups for the PM.

## Contents

1. [Purpose, scope, inputs and principles](#1-purpose-scope-inputs-and-principles)
2. [How it is built: tags, sizes, the surface API and the staged plan](#2-how-it-is-built-tags-sizes-the-surface-api-and-the-staged-plan)
3. [Views and how to move between them](#3-views-and-how-to-move-between-them)
4. [The Push display](#4-the-push-display)
5. [Soft keys](#5-soft-keys)
6. [Encoders](#6-encoders)
7. [Pads and the scene buttons](#7-pads-and-the-scene-buttons)
8. [Every Push button](#8-every-push-button)
9. [LEDs and feedback](#9-leds-and-feedback)
10. [HDMI views](#10-hdmi-views)
11. [Walkthroughs with no HDMI](#11-walkthroughs-with-no-hdmi)
12. [Decisions (Eric 2026-12-12)](#12-decisions-eric-2026-12-12)
13. [Implementation map](#13-implementation-map)
14. [Follow-ups](#14-follow-ups)

## 1. Purpose, scope, inputs and principles

### Purpose

The Push 2 is DeluQ's front panel. The Deluge was designed around its own panel: a 16x8 grid with 2 sidebar columns,
20 buttons, 8 mod buttons, 2 gold knobs, 4 detented encoders and a 128x48 OLED. The Push 2 has an 8x8 grid with
velocity and pressure, about 50 labeled buttons, 11 encoders with touch, a touch strip and a 960x160 color display.
This spec designs the best Push and HDMI instrument on top of the Deluge engine, and changes the engine where that
makes the instrument better.

### Scope

In scope: every Push 2 control, the Push display, the HDMI screen's role, how each design element is built (host code
or engine patch), its size, and what it adds to saved files. Out of scope: encoder acceleration tuning and pad
palette details already decided in 7t1js4ih, the patch mechanism itself (ADR 0006, ticket 9mn33zse), and the hardware
I/O (USB, threads), which belongs to the architecture tickets in section 2.4.

### Inputs

- docs/push2-mapping.md: the inventory of Deluge and Push controls, the current code's mapping, and Eric's answers
  to Q1-Q7 (2026-12-12). Its citation style is used here: Push doc section names, firmware paths relative to
  `deluge/src/deluge` unless they start with `deluge/` or `OSLikeStuff/` (relative to `deluge/src`).
- docs/adr/0006-engine-patch-layer.md: the engine patch layer. It is cited wherever an element needs an engine
  patch. Its rules for markers, headers, keeping patches few and saved files apply to every patch named here.
- docs/adr/0004-a-deluge-first.md and [GLOSSARY.md](../GLOSSARY.md). Terms used as defined there: PIC link, surface
  link, half-grid paging, Deluge limits, encoders' pins, host layer, serial port item, Plug.
- The surface code as it is: `deluge/tests/unit/surface/` (`surface_mapping`, `surface_core`, `surface_link`,
  `surface_runner`, `push2_display`), and `deluge/tests/unit/firmware/host_main.cpp`.
- The firmware, `deluge/src` (nightly DelugeFirmware `main`). Every firmware claim cites the file and function it was
  read from.
- Ableton, "Ableton Push 2 MIDI and Display Interface Manual" (*Push doc*), as cited in docs/push2-mapping.md.
- Eric's direction, 2026-12-12: a good Push-native UX, not a copy of the Deluge panel; Push labels do what they say;
  the display and the two button rows are soft keys; the HDMI screen becomes a full view, but the Push alone must do
  most things. And at 21:07: be better than a Deluge where we can.

### Design principles

1. **Push-native.** A Push label does what it says on a Push (Play, Record, Undo, Delete, Duplicate, Mute, Solo,
   Stop Clip, Metronome, Browse, Device, Mix, Clip, Note, Session, Scale, Repeat, Accent, Double Loop, Fixed Length,
   Quantize, New). Navigation uses the arrows and Page buttons. The 8 track encoders are named parameters, never
   scroll wheels and never stand-ins for the Deluge's 2 gold knobs.
2. **Better, not equal.** Where the Push can do more than a Deluge panel (8 parameters at once, velocity, pressure,
   a color display), it does more. DeluQ is not built to interoperate with a real Deluge's hardware.
3. **The files stay compatible.** DeluQ loads any real Deluge song, kit and synth XML, and it loads and sounds the
   same (ADR 0006, "File format"). DeluQ's saves may add `deluq`-prefixed fields that a real Deluge ignores. Section
   2.6 lists the fields each feature writes.
4. **Push alone first.** Everything in the walkthroughs (section 11) works with only the Push and its display.
5. **HDMI is optional and follows.** The HDMI screen shows a bigger view of what the Push is doing. It never holds
   state, never needs input, and nothing requires it.
6. **Host first, patches as seams.** An element is built in host code when the host can do it, including by calling
   the engine's public functions from a task on the firmware's scheduler. An engine patch is added only where the
   engine has no public way in, and then as a small seam (ADR 0006, "Keeping engine changes minimal").
7. **Never lose the Deluge.** Any firmware screen the Push does not draw natively is still reachable: the Deluge's
   own OLED image appears on the Push display whenever the firmware shows a UI without a native page (section 4.3).

## 2. How it is built: tags, sizes, the surface API and the staged plan

### 2.1 The two tags and the size scale

Every design element in this spec carries one tag and one size. "host" means host-only; "patch" means it needs an
engine patch.

| Tag | Meaning |
|---|---|
| **host** | Host-only. No change to `deluge/src`. The code lives in `deluge/tests/unit/surface` (soft keys, display, layouts, macros) or `deluge/tests/unit/firmware` (the snapshot and the command path, section 2.3). It may call the engine's public functions, but only from a task on the firmware's scheduler. |
| **patch** | Needs an engine patch: a marked, described patch in `deluge/patches/`, applied at sync time and committed (ADR 0006, "Decision"). Each one follows ADR 0006's rules: one purpose, a seam where possible, a `DeluQ patch NNNN` marker on every hunk, a header with `Why not host-side`, `Upstream`, `Files`, `Ticket` and `Test`. |

| Size | Meaning |
|---|---|
| **S** | Under a day, with its test. |
| **M** | A few days. |
| **L** | A week or more. |

Sizes are for one person who knows the code, including tests, excluding board runs. In tables an element is written
as for example "host, M" or "patch, S".

### 2.2 How it is built

- **Host-only elements in the surface layer** live in `deluge/tests/unit/surface`: the button map, soft-key pages and
  labels, the display layout, LED schemes, the view model, macros and host settings. They are split across the
  architecture modules in section 2.4.
- **Elements that read or change engine state** go through one named engine interface, the **surface API**
  (section 2.3). It is the backbone: the 8 named encoders, native sound editing, the Mix view, velocity, pressure and
  every HDMI view above the mirror depend on it. Most of it is host code that calls public engine functions. A few
  parts need small engine patches (section 2.5).
- **Macros** (a timed sequence of virtual Deluge presses for one Push action) are a fallback and an early-stage path
  only: before the surface API exists, and afterwards only where the Deluge's own gesture is the only public way to do
  a thing (for example deleting a kit row). Their rules are in section 2.7.
- **One input queue.** The front panel module (p2ds0jle) puts PIC bytes, encoder pin turns and command-path commands
  into one ordered queue, so a command never overtakes a press sent before it.

### 2.3 The surface API

Two terms first:

- **Card routine.** While the firmware loads or saves from the SD card, its loading loop lets other work run
  re-entrantly. Input handlers called during that time get `inCardRoutine` true and answer
  `ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE`, meaning "try again after the card work". The flag `sdRoutineLock`
  (`extern.h:22`) marks it.
- **Model stack.** The chain of pointers (song, clip, output, parameter set, parameter) that the firmware passes to
  every parameter and note function, so the function knows exactly what it edits.

**Threading.** The firmware runs one thread with a cooperative scheduler; the audio routine is one of its tasks
(`addRepeatingTask(&(AudioEngine::routine_task), ...)`, `deluge.cpp:742`). The surface API is one new host task on
that scheduler, registered with `addRepeatingTask()` (`OSLikeStuff/scheduler_api.h`). `host_main.cpp` today only
re-registers the audio routine (`host_main.cpp:175`) and has no host task yet; this is the first. The task is
registered with the `RESOURCE_SD_ROUTINE` resource (`OSLikeStuff/scheduler_api.h:38`, checked in
`OSLikeStuff/task_scheduler/resource_checker.h:44`), so the scheduler does not run it while the card routine is
active, and it also checks `sdRoutineLock` and defers every queued command until the card routine ends. Each run is
bounded (a fixed number of commands and snapshot parts per run).

**Read side: the engine-state snapshot (Dex j0qwaow4).** The task copies what the surface and HDMI need into a
double-buffered snapshot. The Push screen thread (3m7kc3yg) and the HDMI writer read the latest complete copy. There
is one snapshot, not one for the Push and another for HDMI.

| Part | Contents | Engine source | Tag, size |
|---|---|---|---|
| View | Root and current UI, current clip and its output type, the sound editor's current menu item | `getRootUI()`, `getCurrentUI()` (`gui/ui/ui.h`), `getCurrentOutputType()` (`model/song/song.h`), `soundEditor.getCurrentMenuItem()` | host, S |
| Transport | Tempo, swing, play and record state, playhead position | `PlaybackHandler` | host, S |
| Engine load | CPU load and active voice count, for the dashboard | the audio engine's voice list and render timing (exact members to confirm when built) | host, S |
| Tracks | For each output: name, color, type, mute and solo state, its playing clip, the clip grid (clips per section) | `Song` outputs and clips, `Clip::section`, `Song::sections` | host, M |
| Parameters | For the current target (sound, drum, kit, audio clip or song): the page's parameter ids, display names, values, knob positions, and whether each is automated | `params::getParamDisplayName()` (`modulation/params/param.h`), `ModControllable::getParamFromModEncoder()`, the param manager's `AutoParam` values | host, M |
| Automation | The nodes of the automated parameters of the current clip, for curves | `AutoParam` nodes (`modulation/automation/auto_param.h`) | host, M |
| Settings | Non-parameter settings on a page (oscillator type, filter mode, arp mode, polyphony, unison) with their option names | The sound editor's menu items (`gui/menu_item/*`) read with a sound editor context set | host, L (risk below) |
| Notes | Note rows and notes in a window around what the Push shows, plus the whole clip for HDMI: pitch or drum, position, length, velocity, probability, iterance, fill | `InstrumentClip` note rows (`model/clip/instrument_clip.h`), `NoteRow` | host, M |
| Waveform | A min and max summary of the current audio clip's sample, in columns | `WaveformRenderer` (`gui/waveform/waveform_renderer.h`) and its sample cache | host, M |
| Levels | Master level; per-output levels | Master: `AudioEngine::approxRMSLevel` (`processing/engines/audio_engine.h:266`). Per output: the "per-output meters" patch (section 2.5, 0007, Dex 26g8ewx9), read through `output_meters::meters()` (`deluge/tests/unit/firmware/output_meters.h`). Its peaks have one reader, the HDMI dashboard's publisher today (bypuh0jq); the Mix view shares that or reads the smoothed level | host, S (master); patch, M (per output) |
| Popups | The text of the firmware's current popup, so the screen draws it natively | the display text hook (section 2.5, built, Dex 5vwxh1vv): the host's own OLED display, read through `popup_text::slot()` (`deluge/tests/unit/firmware/popup_text.h`) | host, S |

**Write side: the command path (Dex p2ds0jle).** The front panel module owns every input into the engine: PIC bytes,
the encoders' pins, and commands that the same task executes in queue order:

| Command | What it calls | Tag, size |
|---|---|---|
| Set parameter (relative or absolute) | The parameter-edit seam (below), which runs the same code as a gold-knob turn | patch, S (seam); host, M (caller) |
| Set setting | The setting's menu item's write path, with the sound editor context set | host, L (risk below) |
| Pad press with velocity | `MatrixDriver::padAction(x, y, velocity)` (`hid/matrix/matrix_driver.h:33`), as `sendPadOrButton()` in `deluge.cpp` does. The engine uses the velocity only where `padUsesVelocity()` says so (`deluge.cpp:301-315`: keyboard screen and audition pads); section 7.3 covers steps | host, S |
| Pressure and bend | `MelodicInstrument::polyphonicExpressionEventPossiblyToRecord(modelStack, ...)` (`model/instrument/melodic_instrument.h:76`), with `Z_PRESSURE` per note and `X_PITCH_BEND` (`definitions_cxx.hpp`, `kNumExpressionDimensions`), so recording captures them | host, M |
| Sustain | `SoundInstrument::ccReceivedFromInputMIDIChannel(64, value, modelStack)` (`processing/sound/sound_instrument.cpp:94`); synth and sample tracks only | host, S |
| Clip launch, mute, stop | `Session::toggleClipStatus(clip, ..., doInstant, ...)` (`playback/mode/session.h:52`): Mute with `doInstant` true, Stop Clip with `doInstant` false (quantized to the launch boundary) | host, S |
| Solo | `Session::soloClipAction()` (`playback/mode/session.h:53`) | host, S |
| Select track or clip | `Song::setCurrentClip()` (`model/song/song.h:297`), then the current view re-renders for the new clip | host, M |
| Scroll and zoom | The view's scroll and zoom state (`Song::songGridScrollX`, `model/song/song.h:267`; the clip's x scroll and zoom), then a re-render | host, M |
| Stutter begin and end | `ModControllableAudio::beginStutter()` (`model/mod_controllable/mod_controllable_audio.h:85`) and its end | host, S |
| Double clip | `InstrumentClipView::doubleClipLengthAction()` | host, S |
| Note edit (velocity, length, nudge, probability, iterance, fill of held notes) | `NoteRow` edits with an undo action, as the clip view's own note edits record one | host, L |

**Setting a parameter.** `AutoParam::setCurrentValueInResponseToUserInput()` (`modulation/automation/auto_param.h:50`)
covers automation recording and undo. A gold-knob turn also does more, in the private
`View::modEncoderAction_existentParam()` (`gui/views/view.cpp:841-925`): per-step parameter locks while steps are held
(`instrumentClipView.noteLocks`, view.cpp:852-862 and 909), step automation at the held position, MIDI follow
feedback, and the stutter exclusion. Redoing all of that in host code would copy engine logic that upstream changes.
So set-parameter goes through a small **parameter-edit seam** patch (patch, S): a public function that takes a model
stack and an offset and calls `modEncoderAction_existentParam()`. It is generic and can be proposed upstream. Without
it, a direct call to `setCurrentValueInResponseToUserInput()` would lose step locks, step automation and MIDI follow
feedback, so stage 2 waits for the seam rather than shipping that.

**Risk: settings.** Oscillator type, filter mode and the other non-parameter settings live behind the sound editor's
menu items, which assume the sound editor is open on the right sound. Reading and writing them from the task needs
the sound editor context set without opening its UI. If that proves fragile, settings stay in the Deluge menu view
(section 4.3) and a later "setting accessors" patch (patch, M) makes them native.

**Risk: coupling.** The surface API calls engine internals that upstream may change. Every upstream sync re-runs its
headless tests, so a change shows up as a failing sync pull request, as a patch conflict does (ADR 0006, "What the
nightly sync does").

Size of the whole surface API: the snapshot is L (all parts), the command path is L (all commands). The first useful
slice (view, transport, tracks, parameters, set parameter, pad velocity) is M plus M.

### 2.4 Architecture modules

| Dex | Module | Owns |
|---|---|---|
| p2ds0jle | Front panel module, plus a mirror | Every input into the engine, in one ordered queue: PIC bytes, encoders' pins, and the command path. The mirror is its record of what the firmware sent back (pad colors, LEDs, OLED frames). It also fixes dropped Push encoder turns in `Link::route()` (`deluge/tests/unit/surface/surface_link.h:50`), which matters once 8 encoders carry parameters. The boot guard (section 2.8) lives here. |
| 3m7kc3yg | Push screen module, on its own thread | Draws the 960x160 frame from the layout module's page and the snapshot, and sends it to the Push over USB, repeats included (`push_screen.h`). Draws the OLED dock when the layout asks for it. |
| ue7ubxax | Push layout module | Per-view pages: soft-key labels and actions, encoder pages and banks, pad layouts, the palette and LED schemes. Pure host data and logic over the snapshot and the mirror. |
| j0qwaow4 | Engine-state snapshot | The read side of the surface API, shared by the Push screen and HDMI. |

### 2.5 Engine patches

Numbers are assigned when each patch is made (`engine-patches.sh new`); 0001 is the trivial patch-level patch of ADR
0006 slice 2. Each is one purpose, written as a seam.

| Patch | Purpose | Seam | Upstream | Files | Tag, size |
|---|---|---|---|---|---|
| Parameter-edit seam (0002, built) | Set-parameter with everything a gold-knob turn does (section 2.3) | `View::modEncoderActionForParam(modelStackWithParam, offset)`, a public wrapper of `View::modEncoderAction_existentParam()`, as no gold knob (`View::kNoModEncoder`: no knob indicator or center hold) | proposed | none | patch, S |
| Limits as settings | The Deluge limits become runtime values the host sets (Q7) | `numSamplesLimit` (a file-local `constexpr`, `processing/engines/audio_engine.cpp:133`, used by `cullVoices()`) and `kMaxVoiceStartsPerRender` (`audio_engine.cpp:933`) become variables with the same defaults and a setter | proposed | none | patch, M |
| Per-output meters (0007, built) | A level per track for the Mix view and HDMI | `deluq::outputRenderedTap`, called in `Song::renderAudio()` after each output renders with the mix before and after; the host's `output_meters` turns each output's contribution into a peak and a smoothed level that a drawing thread takes | proposed | none | patch, M |
| More sections | More than 24 sections (scenes) in Session | `kMaxNumSections` (`definitions_cxx.hpp:456`, sizes `Song::sections[]`) is raised to 64 | local-only | `deluqSection` on a clip whose section is 24 or higher (section 2.6) | patch, M |
| Encoder pages in files | A sound's own encoder pages saved with it (section 6.4) | The sound loader and writer call a host-filled callback for a `deluqEncoderPages` child element | local-only | `deluqEncoderPages` in `<sound>` and in a kit drum's sound | patch, M |
| Display text hook (built, no patch needed) | Popup text reaches the snapshot so the Push draws it natively | None: the host makes the firmware's `display` object itself, a subclass of its OLED (`popup_display.h`), and a task catches what the firmware shows or takes away past it | host | none | host, S |

Generic patches go upstream as pull requests in upstream's style (ADR 0006, "Generic first goes upstream"); the series
carries them until they merge.

**Risk: more sections and existing songs.** ADR 0006 keeps "a song from a real Deluge loads and sounds the same".
Raising `kMaxNumSections` does not change playback, but it changes two editing behaviors: cloning a clip moves it to
the next section modulo the limit (`newClip->section = (newClip->section + 1) % kMaxNumSections`,
`gui/views/session_view.cpp:2222`), so a clone of a section-23 clip lands in section 24 instead of 0; and the grid's
scroll clamp (`session_view.cpp:1104`) allows more rows. The patch's test checks that upstream's test songs play the
same, and its header names these two changes.

Not patches, because the host can do them: pad velocity, pressure and bend, sustain, clip launch and mute, reading
notes, names and values.

Considered and rejected: a native 8-column engine grid (making `kDisplayWidth` 8). It is used across every view's
rendering and pad handling, so the patch would be L, would conflict on most syncs, and would change how existing
songs scroll. Section 7.1 gets 8-column navigation from host code instead.

### 2.6 Saved files

Rules, from ADR 0006 "File format":

- DeluQ loads every real Deluge song, kit and synth file unchanged, and it plays the same.
- DeluQ's own fields are elements or attributes with a `deluq` prefix. A real Deluge skips them: the song loader's
  last branch calls `exitTag` (`Song::readFromFile()`, `model/song/song.cpp:2158`; its "unknown tag" log line prints
  only in ALPHA_OR_BETA builds), and the sound loader `Sound::readTagFromFileOrError()`
  (`processing/sound/sound.cpp:478`) falls through to `reader.exitTag()` (`sound.cpp:1405-1420`).
- DeluQ's loader ignores fields it does not know, by the same branches, so a file from a newer DeluQ still loads.
- No standard field changes meaning. Where a DeluQ value has no Deluge equivalent, the standard field keeps a value a
  Deluge accepts and the full value goes in the `deluq` field.
- No patch raises `earliestCompatibleFirmware`.

What each feature writes:

| Feature | Writes | On a real Deluge |
|---|---|---|
| Named encoder pages (default host banks) | nothing | not applicable |
| A sound's own encoder pages (section 6.4) | `deluqEncoderPages` in the sound | ignored; the Deluge's gold knobs are unchanged |
| More than 24 sections | `deluqSection` on clips past 23; the standard `section` keeps 23 | the clip loads in section 23. `Clip::readTagFromFile()` reads `section` and clamps it to the limit (`model/clip/clip.cpp:728-730`); the patch applies `deluqSection` after the whole clip is read, so it wins whatever the attribute order |
| Session layout switched on the Push (Layout button) | the standard `Song::sessionLayout` field | the song opens in that layout |
| Limits | nothing in songs; a machine setting in the host settings file | not applicable |
| Velocity, pressure, bend | nothing new: the Deluge's own note and expression fields | plays the same |
| Note repeat | nothing new: repeated notes are ordinary notes | plays the same |
| Host settings (Setup) | the host settings file beside the card image | not applicable |

### 2.7 Macro rules

A macro mixes PIC bytes (read by the buttons-and-pads task every 5 ms, `registerTasks()` in `deluge.cpp`) and encoder
pins (read every 1 ms, `host_encoder_pins`). Since 2026-12-24 a turn sent through the front panel is in order with the
presses and releases around it (`turns_in_order.h`), which covers rules 1 and 2 for turns:

1. Wait for the firmware to take a press before turning: an LED it sets in response where there is one, else the PIC
   RX queue drained plus one 5 ms period. Timeout 100 ms; on timeout the macro stops and the display says so.
2. Wait for a turn's walk to finish before the release that ends a press and turn.
3. Never leave a Deluge button held. Virtual presses are reference-counted with the real ones.
4. The Push Shift is the real Shift. No macro presses the X encoder or SAVE while the user holds Shift unless the
   Shift gesture is wanted (with Shift held, an X push doubles the clip, `InstrumentClipView::buttonAction()`). Page
   Left/Right do nothing while the firmware's Shift is on, held or sticky, because Shift + X turn changes the clip's
   length (`ClipView::horizontalEncoderAction()`): the scroll command reads the firmware's own shift state
   (`Buttons::isShiftButtonPressed()`), not the SHIFT LED.
5. Space horizontal-menu presses by 140 ms (`HorizontalMenu::buttonAction()`, `gui/menu_item/horizontal_menu.cpp`).

Macros that remain after stage 2: Delete (clip, kit row), Duplicate (copy and paste notes, clone a clip), Fixed
Length, Convert, Browse targets, Save, Quantize, and the Deluge's settings menu. Each is host, S. Each becomes a
command when the surface API grows one for it.

### 2.8 The boot guard (factory-reset trap)

The select encoder's press is PIC byte 175 (`selectEncButtonCoord` {4, 3}, byte 9 x (3 + 16) + 4), which is also
`PIC::Response::RESET_SETTINGS` (`deluge/drivers/pic/pic.h`). At start-up, `host_main.cpp` asks the PIC for its
firmware version and to re-send its button states (`PIC::requestFirmwareVersion()`, `PIC::resendButtonStates()`,
`host_main.cpp:97-98`), and only then runs the read loop that factory-resets on `RESET_SETTINGS`
(`host_main.cpp:127`); `deluge.cpp` does the same. A guard that opened on the first PIC message would open too early.

So the guard opens only after that read loop has finished: on a flag `host_main.cpp` sets after the loop (preferred),
or else on the first LED or pad message after `setupBlankSong()` (`host_main.cpp:159`). Until then the front panel
module forwards no button or pad press, runs no macro and executes no command. Presses held when the guard opens are
dropped until released. host, S; p2ds0jle. Test: the Master button held from link start, across
`resendButtonStates()`, never sends byte 175 before the guard opens.

### 2.9 Staged plan

| Stage | Ships | Tags and sizes | Modules |
|---|---|---|---|
| 1. Push panel | The button map of section 8 with macros; the display layout with soft-key strips, the OLED dock and the mini-map; per-view soft keys; the view inferred from LEDs, with an "uncertain" mark; the boot guard; encoder turns never dropped; the Deluge's 2 gold knobs on encoders 1-2 and the mod buttons on the upper row as a stopgap | host: M (button map and macros), M (layout and screen), S (boot guard), S (`Link::route` fix) | p2ds0jle, 3m7kc3yg, ue7ubxax |
| 2. Snapshot and parameters | View, transport, engine load, tracks and parameters in the snapshot; set parameter through the parameter-edit seam; the 8 named encoders in every view; step locks; native Device banks for parameters; Mix volumes and pans; the Session track grid and track select; exact view tracking; HDMI dashboard (bypuh0jq) | host: M (snapshot first slice), M (set parameter caller), M (pages and banks), M (Session grid and Mix); patch: S (seam) | j0qwaow4, p2ds0jle, ue7ubxax |
| 3. Playing | Pad velocity on keyboard and audition pads; polyphonic pressure (with the Push's aftertouch-mode sysex) and touch strip bend; Accent; note repeat; sustain pedal; Push pad curve | host: S (velocity), M (pressure and bend), M (note repeat), S (Accent, pedal) | p2ds0jle, ue7ubxax |
| 4. Editing | Native settings on Device pages; held-note editing (Note page) and struck velocity for sequencer steps; notes, automation and waveform in the snapshot; native file list and name entry; HDMI stage 3 (dfz2pbc5) | host: L (settings), L (note edit), M (notes), M (waveform), M (file list), M (name entry) | j0qwaow4, p2ds0jle, ue7ubxax |
| 5. Engine patches | Limits as settings; per-output meters; more sections; encoder pages in files; display text hook (host, no patch) | patch: M, M, M, M; host: S | `deluge/patches/` |

Stage 2 needs ADR 0006's mechanism (9mn33zse slice 2) for the seam. Stage 5's patches are independent of each other
and of stages 3-4; limits and meters can start as soon as the mechanism exists. The Push is playable after stage 1 and
becomes the full instrument at stage 2. HDMI stage 1 (fz63lskj) runs on stage 1 data, stage 2 (bypuh0jq) on stage 2
data, stage 3 (dfz2pbc5) on stage 4 data.

## 3. Views and how to move between them

"Deluge UI" names the firmware's root UI underneath (`gui/views/*`, `gui/ui/*`). From stage 2 the layout module knows
the view exactly from the snapshot. In stage 1 it infers it from LEDs (the CLIP_VIEW, KEYBOARD and type LEDs,
`View::setModLedStates()`, `InstrumentClipMinder::setLedStates()`); when the guess is uncertain (for example after a
firmware popup changed the view), the view name in the display gets a "?" mark and soft keys that depend on the view
are drawn dim until the next LED change settles it.

| View | Enter | Leave | Deluge UI underneath | Tag, size |
|---|---|---|---|---|
| Session | Session (CC 51) | Clip, Note; Session again goes to Arranger | `SessionView` (`gui/views/session_view.cpp`), grid layout by default on the Push (section 7.2) | host, M |
| Arranger | Session while in Session | Session | `ArrangerView` (`gui/views/arranger_view.cpp`) | host, S |
| Clip, synth, MIDI or CV | Clip (CC 113) for the selected clip; in Session grid, double-tap a clip; in Session rows, tap a clip | Session, Note, Automate | `InstrumentClipView` (`gui/views/instrument_clip_view.cpp`) | host, S |
| Clip, kit | As above, on a kit clip | As above | `InstrumentClipView`, kit rows | host, S |
| Note (play) | Note (CC 50) from any clip or Session view | Note again, or Clip | `KeyboardScreen` (`gui/ui/keyboard/keyboard_screen.cpp`) | host, S |
| Audio clip | As Clip, on an audio clip | Session | `AudioClipView` (`gui/views/audio_clip_view.cpp`) | host, S |
| Automation | Automate (CC 89) in a clip view or Arranger | Automate again or Clip | `AutomationView` (`gui/views/automation_view.cpp`) | host, S |
| Device | Device (CC 110) | Device again, or any view button | A host page over the current view, drawing the target's banks natively (section 6.3). The Deluge's sound editor opens only for a setting with no native control yet (section 4.3) | host, M (parameters); host, L (settings) |
| Mix | Mix (CC 112) | Mix again, or any view button | A host page over Session or Arranger | host, M; per-track meters patch, M |
| Browse (load and save) | Browse (CC 111) | Undo, or a load or save finishing | `LoadSongUI`, `LoadInstrumentPresetUI`, `SampleBrowser`, `SaveSongUI` (`gui/ui/load`, `gui/ui/save`, `gui/ui/browser`) in the OLED dock in stages 1-3; a native list from stage 4 | host, S (dock); host, M (native list) |
| Setup | Setup (CC 30) | Setup again or Undo | A host page; the Deluge's settings menu is one soft key in it, shown in the OLED dock | host, M |
| Deluge menu | Opens by itself whenever the firmware shows a UI that has no native page | When that UI closes | Any firmware UI | host, S |
| Performance | Shift + Session | Session | `PerformanceView` (`gui/views/performance_view.cpp`) | host, S |

In Session grid layout a single tap on a clip launches it (section 7.2); a double-tap (two taps within 300 ms) selects
it and opens its clip view. In rows layout a tap enters the clip, as on a Deluge (`SessionView::padAction()`).

Mix, Device and Setup are latched: tap in, tap out. Holding a view button passes the hold to the Deluge where the
Deluge has a gesture for it (Record + Session starts arrangement recording, `SessionView::buttonAction()`).

## 4. The Push display

The display is 960x160 pixels (*Push doc*, "3 Display Interface"). From the top of the Push: the 8 track encoders,
the upper button row (CC 102-109), the display, the lower button row (CC 20-27), the pads. Each encoder and the two
buttons in its column share a 120-pixel column of the display: x 0-119, 120-239, and so on to 840-959.

### 4.1 The common layout

![Display grid](ux/display-layout-grid.svg)

| Band | Pixels (y) | Contents |
|---|---|---|
| Upper strip | 0-19 | 8 labels, one per upper-row key, 120 px each. A selected key is drawn filled in its key color; others outlined. |
| Encoder header | 20-43 | Per column: the parameter name (y 21-31, small type) and its value as text (y 32-41, left) with a value bar (y 32-41, right half, 52 px). |
| Content | 44-139 | 960 x 96, the view's own content. |
| Lower strip | 140-159 | 8 labels, one per lower-row key. |

host, M for the layout as a whole (3m7kc3yg draws, ue7ubxax decides).

**Encoder header.** Every view that puts parameters on the encoders draws all 8 cells: name, value with its unit
("1.2 kHz", "-6.0 dB", "35%", "Saw"), and a bar. Bipolar parameters (pan, pitch) draw the bar from the center. A
setting draws no bar. A cell with no parameter is empty. An automated parameter gets a small dot after its name.
host, S once the snapshot carries parameters.

**Encoder touch.** While an encoder is touched (touch notes 0-10, *Push doc* "2.9 Encoders"), its header cell is
drawn inverted and the touch overlay fills the content band's left half, x 0-479, in every view: the name large
(24 px type), the value large, and a wide bar; for a setting, its options as a row with the current one filled. The
right half (x 480-959) keeps the view's own content. This one rule holds everywhere, including Device and Note edit.
The one exception is Setup, where the touched setting's help text (x 0-719) takes the overlay's place.
host, S.

**The grid mini-map.** In the step views (clip, kit, Note, audio clip, automation), at x 8-151, y 52-131: the visible
16 x 8 Deluge window plus the 2 sidebar columns at 8 x 10 pixels a pad, from the colors the mirror already holds
(`Core::padColor_`, `Core::sidebarColor_`). The 8 columns now on the pads have a white frame. While a touch overlay
is shown, the mini-map is hidden under it. host, S.

**Popups.** The firmware's popups are drawn natively as a banner at the top of the content band (y 44-71, full
width), from the snapshot's popup text (the display text hook, section 2.5, built; the drawing isn't yet). Until it's
drawn, a popup opens the OLED dock for as long as the OLED image differs from before the popup. A popup whose text is
empty in the snapshot opens the dock too: the firmware drew it past the host's display. The surface's own short
messages ("not available here", "not yet", a macro that timed out) use the same banner for 1.5 s. host, S.

### 4.2 Colors

Track and clip colors come from the Deluge's own colors (the pad colors, and from stage 2 each output's color in the
snapshot). Text is white on black; dim text is 50% gray. The selected bank or track key is filled in its color. The
palette is the layout module's (ue7ubxax). The theme is dark only: the Push display is read on stage. host, S.

### 4.3 The OLED dock

The Deluge's 128x48 OLED image, drawn at 2x (256 x 96) in the content band at x 352-607, y 44-139, with a one-pixel
frame. It appears in three cases only:

1. **The Deluge menu view**: the firmware shows a UI with no native page (the settings menu, a menu not yet ported, a
   setting with no native control yet, the file browser before stage 4, a rename keyboard before stage 4). The
   snapshot's view part tells the layout module which UIs are native. In stage 1, before the snapshot, the dock is
   always shown, at the right (x 704-959).
2. **A popup** until the screen draws the snapshot's popup text, and after that one with no text there (section 4.1).
3. **Debug**: a Setup toggle shows the OLED at 1x (128 x 48) in the content band's top-right corner (x 824-951,
   y 48-95) in every view.

It earns its place as the fallback that keeps every Deluge function reachable, and as a debugging aid. It is not part
of normal play from stage 2. host, S.

### 4.4 Per view

The mockups are under `docs/ux/`. Labels in brackets are soft keys; a dash is an empty key. The layout of section 4.1
applies unless the view says otherwise. The Session and Mix mockups show level meters, which need the per-output
meters patch (stage 5); before it, Session track cells have no meter and Mix strips show values only. Files:

| File | State |
|---|---|
| `display-layout-grid.svg` | The bands, the touch overlay, the popup banner, the mini-map, the OLED dock and the debug OLED |
| `display-session.svg` | Session, track select |
| `display-session-mute.svg` | Session with Mute held |
| `display-arranger.svg` | Arranger |
| `display-clip-synth.svg` | Synth clip |
| `display-clip-kit.svg` | Kit clip, a drum's banks |
| `display-clip-kit-affect.svg` | Kit clip with Affect lit, the kit's banks |
| `display-note.svg` | Note view |
| `display-note-edit.svg` | Clip view with steps held, Note page |
| `display-audio-clip.svg` | Audio clip |
| `display-automation.svg` | Automation |
| `display-device.svg` | Device, bars |
| `display-device-touch.svg` | Device with an encoder touched |
| `display-mix.svg` | Mix |
| `display-browse.svg` | Browse, native list (stage 4) |
| `display-browse-dock.svg` | Browse in the OLED dock (stages 1-3) |
| `display-setup.svg` | Setup |
| `display-scale.svg` | Scale overlay |
| `display-deluge-menu.svg` | Deluge menu view |

The examples use a subtractive synth named LEAD. Its upper strip is the same in every view that shows its banks:
[Osc 1] [Osc 2] [Filter] [Env] [LFO] [FX] [Voice] [More ▸] (section 6.3). It has no [FM] bank, because it is not an
FM synth.

#### Session: `docs/ux/display-session.svg`

![Session display](ux/display-session.svg)

```
| [Osc 1]     | [Osc 2]     | [Filter]    | [Env]       | [LFO]       | [FX]        | [Voice]     | [More ▸]    |
| Type   Saw  | Volume ▮▮▮▯ | Transpose 0 | Fine    +0  | Pulse w ▮▯▯ | Wave idx    | Retrig  off | Noise ▮▯▯▯  |
| tracks: KICK  SNARE  BASS  LEAD  PAD  FX  VOX  KEYS   section 3/12   120.0 BPM  ▶ 9.2.1                  |
| KICK        | SNARE       | BASS        | LEAD        | PAD         | FX          | VOX         | KEYS        |
```

Upper strip: the banks of the selected track's sound (section 6.3). Encoder header: the selected bank's 8 controls, in
the order of the bank table (here Osc 1). Content: a strip of 8 track cells (y 44-91), one per column, each with the
track name, its color as a bar along the top, a level meter (needs the per-output meters patch; before it, no meter),
and a play-state glyph; under it (y 92-139) the song position, tempo, the current section of the total, and the
selected track's playing clip. Lower strip: the 8 visible tracks by name in their colors; the selected one filled.
While a clip pad is held, the lower strip is the clip-held keys (section 5.3). host, M (stage 2).

![Session with Mute held](ux/display-session-mute.svg)

`display-session-mute.svg`: while Mute, Solo or Stop Clip is held, each lower key shows that track's state: muted
tracks dim with "M", soloed tracks with "S", stopping clips with a square. The upper strip and header stay as they
are; the content's track cells show the same states. host, S.

#### Arranger: `docs/ux/display-arranger.svg`

![Arranger display](ux/display-arranger.svg)

Upper strip and header: the selected track's banks, as in Session. Content: the 8 visible rows' names at the left
(x 0-151) and their clip instances as colored bars across the visible time (x 152-959), with the playhead as a white
line. Lower strip: [Affect] [Auto-scroll] - - - - - -. Auto-scroll is the Deluge's cross-screen button in Arranger
(`ArrangerView::buttonAction()`, `arrangerAutoScrollModeActive`). Tracks are rows here, so a track is selected by
pressing its row's scene button (audition), not from the lower row. host, M (stage 2 data).

#### Clip, synth: `docs/ux/display-clip-synth.svg`

![Clip display, synth](ux/display-clip-synth.svg)

```
| [Osc 1]     | [Osc 2]     | [Filter]    | [Env]       | [LFO]       | [FX]        | [Voice]     | [More ▸]    |
| LPF freq    | LPF res     | LPF morph   | LPF mode    | HPF freq    | HPF res     | HPF morph   | Route       |
| [mini-map 18x8]  LEAD  synth   bar 2 of 4   zoom 1/16   scale: C minor                                     |
| [Clip]      |  -          | [X-Screen]  | [Triplets]  | [Fill]      | [Y knob]    | [◂ Row]     | [Row ▸]     |
```

Upper strip: the sound's banks (here [Filter] selected). Header: the selected bank. Content: the mini-map at the left;
to its right (x 168-959) the clip name, type, position of the Push's window in the clip, zoom and scale. Lower strip
as in section 5.4; key 2 is empty in synth clips ([Affect] exists only in kit clips). While step pads are held, the
encoders write step locks or show the Note page (section 6.6). host, S (stage 1 labels); host, M (stage 2 values).

#### Clip, kit: `docs/ux/display-clip-kit.svg` and `display-clip-kit-affect.svg`

![Clip display, kit](ux/display-clip-kit.svg)

As the synth clip, with the 8 visible rows' drum names in a column at x 160-279, beside the mini-map. Upper strip:
the selected drum's banks. For a sample drum: [Sample] [Filter] [Env] [FX] [Drive/EQ] [Voice] [Knobs] -. A synth drum
shows the synth banks. Lower strip: [Clip] [Affect] [X-Screen] [Triplets] [Fill] [Y knob] [◂ Drum] [Drum ▸].

![Clip display, kit, Affect lit](ux/display-clip-kit-affect.svg)

`display-clip-kit-affect.svg`: with [Affect] lit, the upper strip is the kit's banks: [Mix] [Filter] [Mod FX]
[Dly/Rev] [Drive/EQ] [Comp] [Knobs] -, and [Affect] is drawn filled. host, M (stage 2).

#### Note (play): `docs/ux/display-note.svg`

![Note display](ux/display-note.svg)

Upper strip and header: the sound's banks, as in the clip view. Content: the mini-map, the layout's name, the root and
scale, the octave, and the note names of the 8 visible rows. While Repeat is on, the content shows the repeat rate.
Lower strip: [◂ Layout] [Layout ▸] - - [Velocity] [Accent] [◂ Oct] [Oct ▸]. [Velocity] opens the pad curve choice
(section 5.6). host, S (stage 1); host, M (stage 2 note names).

#### Note edit: `docs/ux/display-note-edit.svg`

![Note edit display](ux/display-note-edit.svg)

Shown in a clip view while one or more step pads are held and the Note page is chosen (section 6.6). Upper strip:
[Locks] [Note] - - - - - -, the active one filled. Header: Velocity, Length, Nudge, Probability, Iterance, Fill over
encoders 1-6, with the held notes' values (a range when they differ, for example "80-112"). Content: the touched
property large at x 0-479 (the common touch overlay); the held notes as a small piano-roll excerpt at x 480-959.
Lower strip: unchanged from the clip view. host, L (stage 4).

#### Audio clip: `docs/ux/display-audio-clip.svg`

![Audio clip display](ux/display-audio-clip.svg)

Upper strip: [Sample] [Filter] [Mod FX] [Dly/Rev] [Drive/EQ] [Comp] [Knobs] -. Header: the selected bank. Content: the
whole sample's waveform at x 0-959, y 52-131, with the start and end markers, the Push's visible 8 columns framed, and
the playhead. Lower strip: [Clip] - [X-Screen] - - [Y knob] - -. host, M (stage 4 waveform).

#### Automation: `docs/ux/display-automation.svg`

![Automation display](ux/display-automation.svg)

Upper strip: the banks of the target, as in the clip view; touching an encoder selects that parameter's lane. Header:
the bank, with automated parameters marked. Content: the mini-map at the left, the selected lane's name and its curve
across the visible window (x 160-959). Lower strip: [Overview] - [X-Screen] - - - - -. host, M (stage 4 automation
nodes).

#### Device: `docs/ux/display-device.svg` and `display-device-touch.svg`

![Device display](ux/display-device.svg)

```
| [Osc 1]     | [Osc 2]     | [Filter]    | [Env]       | [LFO]       | [FX]        | [Voice]     | [More ▸]    |
| Type   Saw  | Volume ▮▮▮▯ | Transpose 0 | Fine    +0  | Pulse w ▮▯▯ | Wave idx    | Retrig  off | Noise ▮▯▯▯  |
| LEAD (synth) · Osc 1                                                                                       |
|   Saw         bar           0             bar           bar           bar           off           bar      |
|  -          |  -          |  -          |  -          |  -          |  -          |  -          |  -          |
```

The Device view is the sound's full editor. Upper strip: the banks (section 6.3). Header: the bank's 8 controls.
Content: a title line at y 44-59 across the full width (target name, type, bank), then 8 vertical value bars at
y 64-135, one per 120 px column, each 40 px wide and centered in its column (x 40-79, 160-199, and so on), so each
bar sits under its encoder. A setting shows its current option as text in its column instead of a bar. Lower strip:
the bank's sub-pages or toggles only (Env: [Env 1] [Env 2] [Env 3] [Env 4]; Mod mx: [◂ Cables] [Cables ▸];
Knobs: [Upper] [Lower]); empty for banks without them, as Osc 1 here. The lower strip never repeats the upper strip.
host, M (parameters); host, L (settings).

![Device display, encoder touched](ux/display-device-touch.svg)

`display-device-touch.svg`: encoder 2 touched. The common touch overlay covers x 0-479 (the title and bars 1-4
hidden), bars 5-8 stay at the right, and header cell 2 is inverted. host, S.

#### Mix: `docs/ux/display-mix.svg`

![Mix display](ux/display-mix.svg)

```
| [Volume]    | [Pan]       | [Reverb]    | [Delay]     | [Sidechain] |  -          |  -          | [Master]    |
| KICK -3.0dB | SNARE -6 dB | BASS  0 dB  | LEAD -2 dB  | PAD -9 dB   | FX -12 dB   | VOX  -4 dB  | KEYS -5 dB  |
|  8 track strips: color bar, name, level meter (tall, y 48-135), value, mute / solo state                 |
| KICK        | SNARE       | BASS        | LEAD        | PAD         | FX          | VOX         | KEYS        |
```

Upper strip: what the encoders control for all 8 tracks: volume, pan, reverb send, delay amount, sidechain send;
[Master] puts the master volume, pan and the song's FX on the encoders. Header: per track, the name and the value.
Content: 8 strips, one per column, with a tall level meter (per-output meters patch; before it, the strips show values
without meters). Lower strip: the 8 tracks; a press selects one, and with Mute, Solo or Stop Clip held it toggles
that state (section 5.2). host, M; meters patch, M.

#### Browse: `docs/ux/display-browse.svg` and `display-browse-dock.svg`

![Browse display, native list](ux/display-browse.svg)

```
| [Load]      | [Save]      |  -          |  -          |  -          |  -          |  -          | [Close]     |
| Folder      |                                                                                 |             |
|  path: /SYNTHS/LEADS       list of 6 names, the current one filled                                        |
| [Song]      | [Synth]     | [Kit]       | [MIDI]      | [Sample]    | [Pattern]   |  -          |  -          |
```

Stage 4: a native list (host, M) built from the browser's current folder. The master encoder (or encoder 1, which
does the same) scrolls; the master button opens. The lit lower key is the target; the lit upper key is load or save.

![Browse display, OLED dock](ux/display-browse-dock.svg)

`display-browse-dock.svg`: stages 1-3. The same strips; the content is the firmware's browser in the OLED dock,
centered (x 352-607), with "master: scroll, push: open" at the right. host, S.

#### Setup: `docs/ux/display-setup.svg`

![Setup display](ux/display-setup.svg)

Upper strip: [Engine] [Pads] [Display] [Encoders] [HDMI] [Debug] [Pedals] [Close]. Header: the selected group's
settings, one per column, name and value (for Engine: "Voices 80 (Deluge)", "Starts 4", "Velocity Push", the rest
empty; the full lists are in section 5.9). Content: the touched setting's help text in two lines at x 0-719 and its
default value at x 720-959; with nothing touched, the group's name and a one-line summary. Lower strip: the group's
on/off settings as toggles (for Pads: [Aftertouch] [Poly AT]), and [Deluge] at key 8 in every group, which opens the
firmware's own settings menu in the OLED dock (Shift + select, `View::buttonAction()`). host, M.

#### Scale overlay: `docs/ux/display-scale.svg`

![Scale overlay](ux/display-scale.svg)

While Scale is held. Upper strip: blank. Header: encoder 1 "Scale" with the scale's name, encoder 2 "Root" with the
root note; the other cells empty. Content: the 12 roots as cells 40 px wide at x 0-479, the current one filled; the
scale list at x 480-959, 5 names visible, the current one filled. Lower strip: the underlying view's keys, dimmed.
Turning the master encoder or encoder 2 changes the root, encoder 1 the scale. Scale mode on or off is the SCALE LED.
host, M (stage 2; the root and scale come from the snapshot).

#### Deluge menu: `docs/ux/display-deluge-menu.svg`

![Deluge menu display](ux/display-deluge-menu.svg)

The OLED dock at 2x in the center (x 352-607, y 44-139). Header: blank. Upper strip, for the sound editor's
horizontal menus: [Item 1] [Item 2] [Item 3] [Item 4] [◂ Page] [Page ▸] [◂ Menu] [Menu ▸] (section 5.7); blank for
other UIs. Content left (x 0-343): the name of the firmware UI; right (x 616-959): "master: scroll, push: select,
Undo: back". Lower strip: [Back] and [Exit] at keys 7 and 8. host, S.

## 5. Soft keys

### 5.1 Rules for every view

- The **upper row** (CC 102-109) chooses **what the encoders control**: banks in Device, clip, Note, Session and
  Arranger views, the property in Mix.
- The **lower row** (CC 20-27) is **the view's own options**. In Session and Mix it is **track select**, because
  there tracks are the Push's columns. In Arranger tracks are rows, so the lower row is options there.
- Both rows are RGB (*Push doc*, "2.3 MIDI Mapping" figure). Off = no function; dim white = available; white = on or
  selected; the track's color = a track key; amber = a key that opens a page; red = destructive while armed.
- A key with "▸" opens a page of keys on the same row; that page's key 8 is [◂ Back].
- Shift is forwarded to the firmware, so a soft key with Shift held is the Deluge gesture with Shift where the key
  sends a Deluge button.

### 5.2 Session and Mix: track select and state

The lower row shows the 8 tracks in the Push's window (the columns of the Session grid, section 7.2). A press selects
the track: its current clip becomes the song's current clip (`Song::setCurrentClip()`) and the encoders show its
banks. The key is lit in the track's color, full when selected. host, M.

While **Mute** is held, each lower key toggles its track's mute at once (`Session::toggleClipStatus()` on the
track's playing clip with `doInstant` true; lit dim when muted). **Solo** held: toggles solo
(`Session::soloClipAction()`). **Stop Clip** held: stops the track's playing clip at the launch boundary
(`toggleClipStatus()` with `doInstant` false). Shift + Mute latches the mute state on the lower row until Mute is
pressed again. host, S each. Stage 1, before track select exists, uses the sidebar's clip status column through PIC
presses (rows layout).

In Arranger, Mute held makes the scene buttons the mute column (x 16), and Solo held does the same with the X push
held, which turns a status press into solo (`View::clipStatusPadAction()`), as in section 7.2.

### 5.3 Session lower row while a clip pad is held

[Synth] [Kit] [MIDI] [CV] [Audio] - - [Delete]. The type keys are the Deluge's SYNTH, KIT, MIDI, CV presses with the
pad held (`SessionView::buttonAction()`, `changeOutputType`). [Audio] is the select press, which turns an instrument
clip into an audio clip in rows layout only (`replaceInstrumentClipWithAudioClip()`); in grid layout the same press
opens the clip's settings (`session_view.cpp:530-537`), so [Audio] is hidden in grid layout. [Delete] is SAVE with the
pad held (`SessionView::buttonAction()`, `UI_MODE_CLIP_PRESSED_IN_SONG_VIEW`). host, S (Deluge presses).

### 5.4 Clip, kit and audio clip views

| View | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Clip (synth, MIDI, CV) | Clip | - | X-Screen (CROSS_SCREEN_EDIT) | Triplets (TRIPLETS) | Fill (SYNC_SCALING) | Y knob (Y push) | ◂ Row | Row ▸ |
| Clip (kit) | Clip | Affect (AFFECT_ENTIRE) | X-Screen | Triplets | Fill | Y knob | ◂ Drum | Drum ▸ |
| Audio clip | Clip | - | X-Screen | - | - | Y knob | - | - |
| Type ▸ page (from Shift + Clip) | Synth | Kit | MIDI | CV | - | - | - | ◂ Back |

- **Clip** switches the encoders between the sound's banks and the Clip page (section 6.5), the main place for
  length and zoom. host, S.
- **◂ Row / Row ▸** in synth clips move the row highlight that the Up/Down buttons also move; **◂ Drum / Drum ▸** in
  kit clips select the drum, whose banks the encoders show when Affect is off. host, S.
- **Fill** is SYNC_SCALING; its label follows the community setting that makes it Fill or Sync scaling
  (`runtime_feature_settings.cpp`), read from the snapshot. host, S.
- **Type ▸** changes the clip's type, as the Deluge's type buttons do (`InstrumentClipMinder::buttonAction()`).
  host, S.

### 5.5 Device view

Upper row: banks (section 6.3), with [More ▸] at key 8 when there are more than 8. Lower row: the selected bank's
sub-pages and toggles only. host, M.

### 5.6 Note view

[◂ Layout] [Layout ▸] change the keyboard layout (stage 1: hold KEYBOARD and turn select, `KeyboardScreen::
selectEncoderAction()`; stage 2: a command). [Velocity] opens a page of pad curves: [Linear] [Soft] [Hard] [Fixed]
and the fixed value on encoder 1. [Accent] is the same as the Accent button. [◂ Oct] [Oct ▸] move by an octave.
host, S each.

### 5.7 Deluge menu view

When the firmware's sound editor shows its horizontal menus in the Deluge menu view (section 4.4), the upper keys
drive them: keys 1-4 select item 1-4 (SYNTH, KIT, MIDI, CV presses, `HorizontalMenu::buttonAction()`), 5 and 6 the
page (SCALE_MODE, CROSS_SCREEN_EDIT), 7 and 8 the menu in the chain (Shift + those). The menu chains are in
`gui/ui/menus.cpp`. host, S.

### 5.8 Browse view

| From | Browse opens | Deluge gesture (stages 1-3) |
|---|---|---|
| Session, Arranger | Load song | LOAD tap |
| Clip (synth, kit, MIDI) | Load a preset of the clip's type | LOAD held + SYNTH / KIT / MIDI |
| Clip, a drum selected (kit) | Load a sample or sound for that drum | LOAD with the audition pad held (`InstrumentClipView::buttonAction()`) |
| Audio clip | Load a sample | the clip's file selector shortcut, Shift + pad (0, 5) (`paramShortcutsForAudioClips`) |

[Load] and [Save] switch between loading and saving the same target (BACK, then the gesture; SAVE held + type opens
`saveInstrumentPresetUI`). Lower keys change the target. [Close] is BACK. The master encoder (or encoder 1) scrolls.
Shift + Browse is new song (Shift + LOAD, `context_menu::clearSong`). Built 2026-12-25 as a command (`command_path::BrowseTrack`),
but for a drum selected with no pad held: a kit clip opens the kits. host, S (macros); host, M for the native list of
stage 4.

**Name entry** (stage 4, host, M): when saving, the name is edited natively: encoders 1-8 each choose the letter at
one position of the visible 8 characters, Left/Right move that window, and the lower row has [Space] [Delete]
[Case] - - - - [Done]. Before stage 4, the Deluge's QWERTY keyboard on the pads is used, 8 columns at a time.

### 5.9 Setup view

Host settings, in a host settings file beside the card image (its location is quut810b's detail):

| Group | Settings |
|---|---|
| Engine | The Deluge limits: voices (culling limit) and voice starts per render, with "Deluge defaults" as one choice (needs the limits patch; shown unavailable before it). Velocity source: Push pads or fixed. |
| Pads | Push pad curve and threshold (Push sysex, *Push doc* "2.8 Pads"); pad brightness; aftertouch on or off; polyphonic aftertouch on or off (the Push sends channel pressure by default; polyphonic needs its aftertouch-mode sysex, *Push doc* "2.8 Pads") |
| Display | Display brightness |
| Encoders | Steps per value change for the track encoders, master, swing; fine mode with Shift |
| HDMI | Follow the Push view on or off; the fixed view when follow is off (default: Session clip grid with the dashboard) |
| Debug | OLED at 1x in every view; show the snapshot's age and the command queue depth |
| Pedals | Pedal 2 function: Record (default), Play, Tap Tempo, Undo |
| (every group) | Lower key 8 [Deluge]: the firmware's settings menu in the OLED dock |

host, M.

## 6. Encoders

Push encoders (*Push doc*, "2.9 Encoders"): 8 track encoders CC 71-78, master CC 79, tempo CC 14 (detented, 18 steps
a turn), swing CC 15; touch notes 0-7 (track), 8 (master), 9 (swing), 10 (tempo).

### 6.1 Track encoders: a named parameter page in every view

Each of the 8 encoders controls one named parameter of its own. A turn becomes a set-parameter command (section 2.3)
for that parameter, relative, with the Push's delta scaled by the encoder setting. Touching an encoder shows its name
and value (section 4.1); touch has no other effect, except with the Master button for settings (below). The page
depends on the view:

| View | Encoders show | Upper row chooses |
|---|---|---|
| Session, Arranger | The selected track's banks | The bank |
| Clip, Note, Audio clip | The current sound's banks (the drum's in a kit clip, the kit's with Affect lit) | The bank |
| Clip, [Clip] lit | The Clip page (section 6.5) | nothing |
| Clip, step pads held | Step locks on the current bank, or the Note page (section 6.6) | [Locks] or [Note] |
| Device | The target's banks, full set | The bank |
| Mix | One property for 8 tracks | The property |
| Automation | The target's banks; touching an encoder opens its lane | The bank |
| Browse | Encoder 1 scrolls, as the master encoder does; the rest off | nothing |
| Setup | Host settings | The group |
| Deluge menu | Encoders 1-4 edit items 1-4 of the visible horizontal menu page (an item press, then select turns) | nothing |

The bank last used is remembered per track while DeluQ runs. host, M for the paging; the values need stage 2.

**Settings: one entry point.** A setting (marked (s) in section 6.3) is changed by turning its encoder once the
settings path exists (stage 4). Before that, its cell shows the current option, and touching its encoder and pressing
the Master button opens that setting in the Deluge menu view (the sound editor at that menu item). The lower row is
never used to open settings. host, S (fallback); host, L (native).

Stage 1 stopgap, before set-parameter exists: encoders 1 and 2 turn the Deluge's gold knobs directly for whatever
pair is selected, and the mod buttons sit on the upper row in play views. host, S. This is dropped at stage 2.

### 6.2 Feel

Parameters have 128 knob positions in the Deluge's param model (`paramValueToKnobPos()`). Proposal: 2 Push steps per
position for the track encoders (about 210 steps a turn, so a full sweep is a little over one turn), with Shift held
for fine steps (one position per 8 steps). Settings are one option per 12 steps, to stop overshoot. A host setting
holds the values. These are starting values to check on hardware. host, S.

### 6.3 Device banks

A bank is 8 controls: parameters (continuous) and settings (lists or toggles). Banks are host tables in the layout
module (ue7ubxax), keyed by the target's type, and filled from the snapshot's parameter list, so the names and values
are the engine's (`params::getParamDisplayName()`). A bank whose controls do not exist for this sound (FM on a
subtractive synth) is hidden in every view. Settings are marked (s).

**Reaching more than 8 banks.** The upper row shows 7 banks and [More ▸] at key 8; [More ▸] opens the next set on the
same row, whose key 8 is [◂ Back] (the rule of section 5.1). The order puts the most used banks first.

**Synth** (a `Sound`; parameter ids from `modulation/params/param.h`). Subtractive synth: page 1 [Osc 1] [Osc 2]
[Filter] [Env] [LFO] [FX] [Voice] [More ▸], page 2 [Drive/EQ] [Arp] [Mod mx] [Knobs] - - - [◂ Back]. An FM synth
inserts [FM] after [Osc 2], which moves [Voice] to the start of page 2.

| Bank | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Osc 1 | Type (s) | Volume (`LOCAL_OSC_A_VOLUME`) | Transpose (s) | Fine (`LOCAL_OSC_A_PITCH_ADJUST`) | Pulse width (`LOCAL_OSC_A_PHASE_WIDTH`) | Wave index (`LOCAL_OSC_A_WAVE_INDEX`) | Retrigger phase (s) | Noise (`LOCAL_NOISE_VOLUME`) |
| Osc 2 | Type (s) | Volume (`LOCAL_OSC_B_VOLUME`) | Transpose (s) | Fine (`LOCAL_OSC_B_PITCH_ADJUST`) | Pulse width (`LOCAL_OSC_B_PHASE_WIDTH`) | Wave index (`LOCAL_OSC_B_WAVE_INDEX`) | Retrigger phase (s) | Osc sync (s) |
| FM (FM mode only) | Mod 1 level (`LOCAL_MODULATOR_0_VOLUME`) | Mod 1 pitch (`LOCAL_MODULATOR_0_PITCH_ADJUST`) | Mod 1 feedback | Mod 2 level (`LOCAL_MODULATOR_1_VOLUME`) | Mod 2 pitch (`LOCAL_MODULATOR_1_PITCH_ADJUST`) | Mod 2 feedback (`LOCAL_MODULATOR_1_FEEDBACK`) | Carrier 1 feedback (`LOCAL_CARRIER_0_FEEDBACK`) | Carrier 2 feedback (`LOCAL_CARRIER_1_FEEDBACK`) |
| Filter | LPF freq | LPF res (`LOCAL_LPF_RESONANCE`) | LPF morph (`LOCAL_LPF_MORPH`) | LPF mode (s) | HPF freq (`LOCAL_HPF_FREQ`) | HPF res (`LOCAL_HPF_RESONANCE`) | HPF morph (`LOCAL_HPF_MORPH`) | Route (s) |
| Env | Attack | Decay | Sustain | Release | - | - | - | - |
| LFO | LFO 1 rate (`LOCAL_LFO_LOCAL_FREQ_1`) | LFO 1 shape (s) | LFO 1 sync (s) | LFO 2 rate (`LOCAL_LFO_LOCAL_FREQ_2`) | LFO 2 shape (s) | LFO 2 sync (s) | Global LFO rate | Global LFO shape (s) |
| FX | Mod FX type (s) | Mod FX rate | Mod FX depth | Mod FX feedback | Delay rate | Delay feedback | Reverb send | Ping-pong (s) |
| Voice | Volume (`LOCAL_VOLUME`) | Pan (`LOCAL_PAN`) | Portamento | Polyphony mode (s) | Voices (s, `Sound::maxVoiceCount`, `processing/sound/sound.h:139`) | Unison count (s) | Unison detune (s) | Unison spread (s) |
| Drive/EQ | Bitcrush | Sample rate reduction | Wavefold (`LOCAL_FOLD`) | Saturation (s) | Bass | Treble | Bass freq | Treble freq |
| Arp | Mode (s) | Rate | Gate | Octaves (s) | Sync (s) | Note mode (s) | Rhythm (s) | Sequence length (s) |
| Mod mx | Up to 8 patch cables of the sound, each an amount | | | | | | | |
| Knobs | The sound's 8 gold-knob upper assignments (`Sound::modKnobs[m][1]`), or the lower ones (`[m][0]`), including knobs learned with `Sound::learnKnob()` | | | | | | | |

Lower rows: Env [Env 1] [Env 2] [Env 3] [Env 4] choose which envelope's `LOCAL_ENV_n_ATTACK`, `_DECAY`, `_SUSTAIN`,
`_RELEASE` (n = 0-3) are on encoders 1-4; Mod mx [◂ Cables] [Cables ▸] page through cables; Knobs [Upper] [Lower].
Other banks have an empty lower row.

The Knobs bank keeps songs with learned gold knobs playable as their author set them up. Adding a patch cable stays in
the Deluge menu view until a later command exists.

**Kit with Affect lit, song** (a `GlobalEffectable`, `model/global_effectable/global_effectable.cpp`): [Mix] volume,
pan, sidechain send, reverb send; [Filter] LPF and HPF freq, res, morph, mode (s); [Mod FX] type (s), rate, depth,
feedback, offset; [Dly/Rev] delay rate, amount, ping-pong (s), analog (s), reverb send; [Drive/EQ] bitcrush, sample
rate reduction, bass, treble, bass freq, treble freq; [Comp] threshold, ratio, attack, release, sidechain HPF, blend;
[Knobs] the global gold-knob pairs.

**Audio clip**: [Sample] start, end, transpose, speed or time stretch (s), reverse (s), mode (s); then [Filter]
[Mod FX] [Dly/Rev] [Drive/EQ] [Comp] [Knobs] as for a kit.

**Kit drum** (a `SoundDrum`): a synth drum has the synth banks. A sample drum has [Sample] start, end, transpose,
fine, reverse (s), mode (s), time stretch (s), speed; then [Filter] [Env] [FX] [Drive/EQ] [Voice] [Knobs] as for a
synth. There is no separate pitch bank: transpose and fine are in [Sample].

**MIDI clip**: [CC] 8 CCs of the clip (the learned ones first, `MIDIInstrument`, `model/instrument/midi_instrument.cpp`),
with lower keys [◂ CCs] [CCs ▸]; [Expr] pitch bend range and aftertouch.

**CV clip**: [CV] transpose, pitch bend range, gate mode (s).

Each bank table entry is host, S; the full set is host, M for parameters, host, L with all settings native.

### 6.4 A sound's own pages

A sound can carry its own pages: holding a bank key for one second enters edit mode for that bank's 8 slots, where
the master encoder chooses any parameter of the sound for the touched slot. The pages are saved with the sound in
`deluqEncoderPages` (section 2.6), so a preset brings its own controls. Needs the "encoder pages in files" patch
(patch, M) for saving; the editing UI is host, M. Stage 5.

### 6.5 The Clip page

In a clip view with [Clip] lit: 1 Length (steps), 2 Zoom, 3 Transpose (all notes, in scale steps when scale mode is
on), 4 Direction (s, the clip's play direction), 5 Swing (the song's), 6 Velocity (all notes, relative), 7 Color,
8 MIDI channel or output (MIDI and CV clips). This is the main path for length and zoom; Fixed Length + Page and
Select + Page are secondary shortcuts. Length and Zoom are host, S through the Deluge's own X encoder gestures until
commands exist; the rest are host, M.

### 6.6 Holding steps: step locks and the Note page

While one or more step pads are held in a clip view, the upper strip shows [Locks] [Note]:

- **[Locks]** (the default): the encoders keep the current bank, and a turn writes a per-step parameter lock on the
  held steps, as a gold-knob turn does on a Deluge (`instrumentClipView.noteLocks`,
  `View::modEncoderAction_existentParam()`, view.cpp:852-862 and 909). This goes through the parameter-edit seam
  (section 2.3), so it exists from stage 2. The header marks locked values. Banks are chosen before holding, since the
  upper strip shows [Locks] [Note] while steps are held. host, S on top of the seam.
- **[Note]**: the encoders edit the held notes: 1 Velocity, 2 Length, 3 Nudge, 4 Probability, 5 Iterance, 6 Fill.
  A turn applies to every held note, keeping their differences. One undo step covers one hold. host, L (stage 4).
  Until then the Deluge's own held-note gestures with the select encoder still work.

### 6.7 Master, tempo and swing encoders

| Encoder | Function | Tag, size |
|---|---|---|
| Master (CC 79) | The song's volume; the Deluge's select encoder in lists and menus and with something held (with Scale held, the root note), and with Shift outside them (docs/ux/push-everyday.md, section 2). Its push is the Master button (CC 28), behind the boot guard (section 2.8). | host, S |
| Tempo (CC 14) | The tempo encoder, 1 step a detent. Shift + turn: fine tempo. With Quantize held: quantize (section 8). | host, S |
| Swing (CC 15) | Swing amount. Stage 1: each turn is sent as a virtual Shift held only around that turn's tempo pin walk (`PlaybackHandler::tempoEncoderAction()`), never on touch; stage 2: set directly, with the value in the header. | host, S |

## 7. Pads and the scene buttons

### 7.1 Eight columns, moved eight at a time

The engine keeps its 16-column views. The Push shows 8 columns of them. Left and Right make one continuous motion:

- **Left / Right** (CC 44, 45) move the Push's window by 8 columns. Moving right from the right half scrolls the
  engine one screen forward (16 columns) and shows its left half; moving left from the left half does the reverse.
  The player sees steps 1-8, 9-16, 17-24, and so on, with no halves to think about. Held, an arrow moves on by
  itself (after 0.4 s, then every 0.15 s). The engine scroll is the scroll command's screen (the view's own X
  encoder detent), in the clip views, a clip's automation editor, Session's rows layout and the Arranger; elsewhere
  (the Arranger's automation, Session's grid, menus) the window stops at the Deluge screen's edge. A screen the
  firmware doesn't scroll puts the window back. host, S.
- **Shift + Left / Right** move by one column in Session (the track window) and by one step in the step views. host,
  M (needs the scroll command, stage 2).
- **Page Left / Right** (CC 62, 63) move by one bar at any zoom (a column, where a column is longer than a bar),
  through the scroll command (`scroll_command.h`), in the clip views, a clip's automation editor, Session's rows
  layout and the Arranger. A bar is the clip's time signature's; where the grid lays bars out a page each
  (`BarPageLayout`), a press goes to the next bar's page, as the X encoder does. It stops where the X encoder's
  scrolling does. What is pressed after it waits until the firmware has taken it (given up after 0.5 s). With a pad, an audition pad or an encoder's push
  held, a press is one X encoder detent, as a turn of it is (in a clip view with a step held: that note's velocity).
  Where time doesn't scroll (Session's grid, menus) a press is also one X encoder detent, as in stage 1. With the
  firmware's Shift on (held or sticky) a press does nothing: Shift + X turn would change the clip's length.
  host, M.
- **Up / Down** (CC 46, 47) move by one row. **Octave Up / Down** by an octave (12 rows chromatic, 7 in scale mode;
  in kits, 8 rows). host, S.
- The mini-map on the display shows the Push's window inside the engine's screen.

Pad colors are the Deluge's, through the reprogrammed palette (`paletteIndex()`).

### 7.2 Per view

| View | Pads | Scene buttons | Tag, size |
|---|---|---|---|
| Session (grid, the Push default) | Columns are tracks, rows are sections, as the Deluge's grid layout has them (`SessionView::gridHandlePads()`); the Push shows 8 tracks and 8 sections. Tap a clip to launch it; double-tap to open it; hold it to select it and show the clip-held keys; tap an empty pad to make a clip on that track. | Launch the section of that row (`gridHandlePadsLaunch()`). | host, S (presses); host, M (track window, double-tap) |
| Session (rows) | Each row is a clip (`SessionView::padAction()`): tap to enter, hold to select, press an empty row to make a clip | x 17: sections. With Mute held: x 16, clip status | host, S |
| Arranger | The arrangement rows (`ArrangerView::padAction()`) | x 17: audition and select the row's track; Mute held: x 16 | host, S |
| Clip, synth | Step sequencer: rows are pitches, columns are steps | x 17: audition; Mute held: x 16 mute (`InstrumentClipView::mutePadPress()`) | host, S |
| Clip, kit | One row per drum | x 17: audition the drum and select it for the encoders; Mute held: mute the row | host, S |
| Note | The keyboard layout (`gui/ui/keyboard/layout/`), 8 of its 16 columns; for a kit, the drums layout; velocity and pressure from stage 3 | Repeat on: the repeat rate (1/4, 1/4t, 1/8, 1/8t, 1/16, 1/16t, 1/32, 1/32t); else x 17 as the keyboard screen uses it | host, S; host, M (repeat) |
| Audio clip | The waveform across the clip | as the view uses x 16-17 | host, S |
| Automation | Overview: a pad per parameter; editor: columns are time, rows are value | as the view uses x 16-17 | host, S |
| Deluge menu | The Deluge's shortcut grid or QWERTY keyboard, 8 columns at a time | as the UI uses them | host, S |

In clip views Solo has no function: the firmware has no row solo, and muting the other rows from the host would change
saved mute states. Solo's LED is off there.

In Session grid layout on a Deluge, the right sidebar's mode pads pick launch, edit, loop and layer modes (`GridMode`,
`definitions_cxx.hpp:1121`). On the Push the grid stays in launch mode; edit mode's functions are the Push's own
buttons (Duplicate, Delete, the clip-held keys). host, S.

### 7.3 Velocity, pressure and the touch strip

- **Velocity** (stage 3, host, S). Every pad press goes to the engine with the Push's velocity through
  `MatrixDriver::padAction(x, y, velocity)`. The engine uses it where `padUsesVelocity()` says so
  (`deluge.cpp:301-315`): keyboard screen pads and audition pads. So notes played in Note view and auditioned drums
  sound and record at the struck velocity. The pad curve is a Setup choice; "Fixed" restores the Deluge's behavior.
- **Sequencer steps** (stage 4, host, M). A step placed in the sequencer gets the instrument's default velocity:
  `InstrumentClipView::editPadAction()` (`instrument_clip_view.cpp:2326`) drops the pad velocity and uses
  `instrument->defaultVelocity`. Two host ways exist: set `defaultVelocity` around the press (rejected: it is saved
  with the song, so the struck velocity of the last step would become the instrument's default), or send a note
  velocity command for the new note right after the press (chosen; it is the Note page's command, stage 4).
- **Accent** (CC 57) makes every press full velocity while lit. host, S.
- **Pressure** (stage 3, host, M). The Push sends channel pressure by default; DeluQ sends the Push's aftertouch-mode
  sysex for polyphonic pressure (*Push doc*, "2.8 Pads") when the Setup choice is on. In Note view each pad's pressure
  becomes `Z_PRESSURE` on that note through `MelodicInstrument::polyphonicExpressionEventPossiblyToRecord()`, which
  records it when recording. A sound can patch pressure to any parameter, as with an MPE controller.
- **Touch strip** (stage 3, host, M; built, 0vla6e1z). In Note view, pitch bend: `X_PITCH_BEND` on the instrument as a
  MIDI keyboard's pitch wheel on its channel gives it (`MelodicInstrument::processParamFromInputMIDIChannel()`, or each
  drum of a kit at the main bend range's level), so with the sound's main bend range, recorded when recording, and
  springing back on release; the Push 2's own point display on the LEDs (*Push doc*, "2.10 Touch Strip"). Not the
  per-finger `polyphonicExpressionEventPossiblyToRecord()`: its voices scale that by the MPE bend range, 48 semitones
  by default. In other views, the strip scrolls rows through the Y encoder's detents (one row per strip eighth moved,
  relative to where the finger lands, host, S), and its LEDs show one point where the clip view stands among its rows
  (docs/push2-mapping.md, Touch strip).
- **Pedals.** Pedal 1 (CC 64) is sustain on synth and sample tracks
  (`SoundInstrument::ccReceivedFromInputMIDIChannel()`, `processing/sound/sound_instrument.cpp:94`; host, S). Pedal 2
  (CC 69) is Record by default, set in Setup, Pedals (host, S).

Everything here goes straight into the engine, without MIDI settings on the card or a Plug on the MIDI serial port
item (see [GLOSSARY.md](../GLOSSARY.md) for both terms).

### 7.4 Note repeat

Repeat (CC 56) turns note repeat on in Note view (a synth's keyboard, or a kit's drums layout). A held pad retriggers
at the rate chosen on the scene buttons, with the current pressure as the velocity of each repeat. Timing comes from
the song's playback ticks (`PlaybackHandler::getActualSwungTickCount()`, `playback/playback_handler.h:87`), so repeats
follow tempo and swing, not a scheduler period. Repeats are ordinary pad presses through the command path, so
recording captures them as notes. In other views Repeat is stutter while held (`beginStutter()`). host, M.

As built (s8ei521a; stutter is not built yet, so in other views Repeat is still TRIPLETS):

- **Velocity.** With Repeat on, a pad's first press plays at the velocity it was struck with, and its repeats at that or
  at the pad's latest pressure. The Push's default channel pressure is one value for all pads, so it counts only while
  one pad is held. A kit's drums layout takes a drum's velocity from where in the drum's pads it was struck, except at
  the zoom of one pad a drum, as on the Deluge.
- **First press.** It plays at once. A little ahead of a step (a 64th note, or half a step if that is less) it
  stands for that step, which doesn't play again. Repeat turned on with a pad held counts the same way.
- **Playback stopped.** Repeats run at the song's tempo, with no swing, from the first pad held. Starting the song puts
  them on its grid, from its first step.
- **Recording.** Each repeat is a note a tick shorter than the step, recorded as any pad press is. Record quantizing
  applies to the first press, and to repeats only where the rate's steps are a multiple of its interval; triplets at
  the default 1/32 are not, and are recorded on their own steps. While recording, the pad is released a tick (at 96 a
  quarter note) before the step and pressed on it, so that recording past the loop's end doesn't cut short the notes of the pass before; a
  repeat too late for that is skipped. In that tick the clip can start a note of its own on the same pitch, and then
  the repeat is neither heard nor recorded until that note ends. Not recording, the pad is released and pressed on the
  step, and repeats sound over the clip's notes.
- **Repeat off** with a pad held: the note goes on until the pad is released. Leaving Note view ends the repeats; a pad
  still held needs a new press.
- **Path.** In Note view, presses (Repeat on or off: so they play at the velocity struck, 7.3) and repeats reach the
  firmware through the repeater's own ring (`firmware/note_repeat.h`), not as PIC bytes. They keep their order with
  the PIC bytes the other buttons send: the surface hands a pad to the ring only once the front panel has queued what
  was asked for before it (`FrontPanel::inTurn()`), and the repeater presses or releases it only once the firmware has
  read the PIC bytes waiting, about 50 ms at most. So a pad just after Shift is still a shortcut. A press also waits,
  about 50 ms at most, for a release of its pad still on its way there.
- Repeats pause while Shift is held: a pad is a shortcut then.

## 8. Every Push button

Columns: the Push button and CC (from docs/push2-mapping.md); tap; with Shift; held or combined; tag and size; module.
"Deluge X" is a Deluge button by its `KnownButtons` name (`hid/button.h`).

| Push (CC) | Tap | Shift + | Held / combos | Tag, size | Module |
|---|---|---|---|---|---|
| Play (85) | PLAY | Shift + PLAY (Deluge) | Record held + Play: output recording | host, S | p2ds0jle |
| Record (86) | RECORD | Resample (Shift + RECORD) | Record + Session while stopped: arrangement record (`session_view.cpp:266`). With Setup held: a WAV take (Setup row) | host, S | p2ds0jle, liw2iywv |
| Shift (49) | SHIFT | | Forwarded | host, S | p2ds0jle |
| Undo (119) | BACK: undo, or back a menu level | Redo (Shift + BACK) | Long hold exits all menus | host, S | p2ds0jle |
| Delete (118) | Nothing; shows "hold and press" | | + clip pad (Session): delete the clip (built 2026-12-25 as `command_path::DeleteClip`, an undo step; the Deluge's, SAVE with the pad held, wipes the undo history). + a step in a kit clip: delete that drum's row (SAVE with one step of the row held, `instrument_clip_view.cpp:607` onward; only when the kit has 2 rows or more). + Clip: clear the clip (X push held + BACK). + encoder touch: reset that parameter to its default (command, stage 2). A note is deleted by tapping its step, so Delete + a step in a synth clip does nothing. Delete + an audition pad does nothing: SAVE with an audition pad held opens the save-kit-row screen (`instrument_clip_view.cpp:588-604`). | host, S (macros); host, S (reset) | p2ds0jle, ue7ubxax |
| Duplicate (88) | Clip views: copy the notes in view (LEARN + X push, `copyNotes()`) | Paste notes (Shift + LEARN + X push, `pasteNotes()`) | Session: hold, press a source clip, then a target: clone (`SessionView::cloneClip()`; built 2026-12-25 as `command_path::DuplicateClip`, an undo step) | host, S | p2ds0jle |
| Double Loop (117) | Clip views: double the clip with its notes (`doubleClipLengthAction()` through the command path; stage 1: Shift + X push, whose first press zooms out to the whole clip, `zoomToMax()`) | | | host, S | p2ds0jle |
| Fixed Length (90) | Nothing | | Held + Page Left / Right: clip length by a bar (secondary to the Clip page) | host, S | p2ds0jle |
| Quantize (116) | Nothing; shows "hold and turn tempo" | Clear tempo automation (Deluge: Shift + TEMPO_ENC) | Held + tempo encoder: quantize all rows, right; humanize, left. Built 2026-12-25 as a command (`command_path::Quantize`), so no row sounds; the Deluge's gesture holds TEMPO_ENC (which selects all rows, `QUANTIZE_ALL`, `InstrumentClipView::tempoEncoderAction()`, `instrument_clip_view.cpp:7096-7110`) and a virtual audition press on the top visible row (the gesture needs an audition pad held; that row sounds while held). Needs the Quantize community setting on; with it off, the LED is off and the display says so. A scene button held instead + tempo turn quantizes that row only. | host, S | p2ds0jle |
| Repeat (56) | Note view: note repeat on or off | | Other views, held: stutter | host, M | p2ds0jle, ue7ubxax |
| Accent (57) | Full velocity on or off | | | host, S | ue7ubxax |
| Metronome (9) | Metronome (Shift + TAP_TEMPO, `PlaybackHandler::toggleMetronomeStatus()`) | | | host, S | p2ds0jle |
| Tap Tempo (3) | TAP_TEMPO | | Held + swing turn: swing interval | host, S | p2ds0jle |
| Session (51) | Session view; again: Arranger | Performance view | Record + Session while stopped: arrangement record | host, S | ue7ubxax |
| Clip (113) | Clip view of the selected clip | Type ▸ page | | host, S | ue7ubxax |
| Note (50) | Note view of the current clip | | Held + master turn: keyboard layout | host, S | ue7ubxax |
| Device (110) | Device view (native banks) | The Deluge's sound editor in the Deluge menu view | | host, M | ue7ubxax |
| Browse (111) | Browse, by view (section 5.8) | New song (Shift + LOAD) | With Setup held: share sync (Setup row) | host, S | ue7ubxax, p2ds0jle, xdxkitf0 |
| Mix (112) | Mix view | | | host, M | ue7ubxax |
| Automate (89) | Automation view (CLIP_VIEW in a clip view or Arranger) | | | host, S | ue7ubxax |
| Scale (58) | SCALE_MODE | | Held: Scale overlay; + master or encoder 2: root; + encoder 1: scale | host, S; host, M (overlay) | ue7ubxax |
| Layout (31) | Note view: next keyboard layout; Session: switch grid or rows layout (writes the song's `sessionLayout`) | | | host, S | ue7ubxax |
| New (87) | Session: make a clip on the selected track in the first empty section; clip views: a new empty clip after the current one (stage 2 commands). Stage 1: shows "not yet" | | | host, M | p2ds0jle |
| Setup (30) | Setup view (opens on release, only if no combo was used while held). Until the Setup view: a tap with no combo leaves the Mix page and shows the two-line hint "Setup+Rec: WAV take", "Setup+Browse: sync" | The HDMI screen's help page, shown or closed (n8a3drey, docs/ux/hdmi-help-page.md) | A modifier, both combos in one hold if wanted. Held + Record: start or stop a WAV take (liw2iywv, docs/ux/master-record.md); the host takes Record's press and release, no RECORD; Record first, then Setup: the Deluge's RECORD, no take. Held + Browse: copy the share folder's new files onto the card (xdxkitf0); the host takes Browse's press and release, no LOAD; Browse first, then Setup: a LOAD. The sync is refused while playing or recording ("Stop to sync share"). The Setup LED shows the WAV take's state. Browse blinks dim while Setup is held (not yet) | host, M | ue7ubxax, liw2iywv, xdxkitf0 |
| User (59) | LEARN (held: MIDI learn) | | | host, S | p2ds0jle |
| Select (48) | The X encoder's push (X_ENC), held while held | | + Page L/R: zoom (secondary to the Clip page); Select + Undo: clear clip | host, S | p2ds0jle |
| Mute (60) | Held: lower row mutes tracks at once (Session, Mix); scene buttons become the mute column (Arranger, clip views) | Latch | | host, S | ue7ubxax, p2ds0jle |
| Solo (61) | Held: lower row solos tracks (Session, Mix); scene buttons solo (Arranger: X push held + status pad, `View::clipStatusPadAction()`); off in clip views | | | host, S | ue7ubxax, p2ds0jle |
| Stop Clip (29) | Held: lower row stops tracks' clips at the launch boundary | | Shift + Stop Clip: stop all clips | host, S | ue7ubxax, p2ds0jle |
| Convert (35) | FREEZE, the song's HAZE held: a tap until the next, a hold until it is let go ([push-haze.md](ux/push-haze.md) section 5) | HAZE's page, and back | | host | zh7q7n6i |
| (no button) Instrument clip to audio clip, which was Convert's | | | In rows layout only: select press with the clip's pad held. Its place is to be found, a menu say | host, S | p2ds0jle |
| Add Device (52) | Clip views: a new synth for this clip (Shift + SYNTH, `createNewInstrument()`) | New FM synth | | host, S | p2ds0jle |
| Add Track (53) | Session: a new track of the selected track's type in the next empty column (stage 2 command); stage 1: shows "not yet" | | Held: the lower row shows [Synth] [Kit] [MIDI] [CV] [Audio]; a press makes a track of that type | host, M | p2ds0jle |
| Octave Up / Down (55 / 54) | Up or down an octave (section 7.1) | | | host, S | ue7ubxax |
| Up / Down (46 / 47) | One row | Shift + Y (Deluge) | | host, S | p2ds0jle |
| Left / Right (44 / 45) | 8 columns (section 7.1) | One column | | host, S; host, M | ue7ubxax, p2ds0jle |
| Page Left / Right (62 / 63) | One bar at any zoom (section 7.1) | Nothing | A pad held: one X encoder detent (a step's velocity); Select held: zoom | host, S; host, M | p2ds0jle, 00a6diln |
| Master button (28) | SELECT_ENC (select press) | Deluge settings menu | Touch an encoder + Master: open that setting (section 6.1). Boot guard | host, S | p2ds0jle |
| Scene 1-8 (43-36) | Section launch (Session grid); audition (clip views, Arranger); repeat rate (Note view, Repeat on) | | Mute held: the mute column | host, S | ue7ubxax |
| Upper row 1-8 (102-109) | Section 5 | | | host, S-M | ue7ubxax |
| Lower row 1-8 (20-27) | Section 5 | | | host, S-M | ue7ubxax |
| Track encoders 1-8 (71-78) | Section 6 | | | host, M | ue7ubxax, p2ds0jle |
| Master encoder (79) | Song volume; select encoder in menus | Select encoder | | host, S | p2ds0jle |
| Tempo encoder (14) | Tempo encoder | Fine tempo | | host, S | p2ds0jle |
| Swing encoder (15) | Swing | | | host, S | p2ds0jle |
| Touch strip | Bend (Note view); row scroll elsewhere | | | host, M | p2ds0jle |
| Pedal 1 (CC 64) | Sustain (synth and sample tracks) | | | host, S | p2ds0jle |
| Pedal 2 (CC 69) | Record by default; Setup, Pedals | | | host, S | p2ds0jle |

Moves from the current code: the gold-knob pushes and the mod buttons leave the lower row (their functions are named
controls in banks; the mod buttons sit on the upper row only in stage 1); SYNTH, KIT, MIDI, CV go to the Type page and
the clip-held keys; AFFECT_ENTIRE to [Affect]; CROSS_SCREEN_EDIT to [X-Screen]; SAVE to Browse's [Save] and Delete;
LEARN to User; SYNC_SCALING to [Fill]; TRIPLETS to [Triplets]; TEMPO_ENC from Metronome to Quantize (Metronome now
toggles the metronome); the mute column to Mute; the X and Y encoders to Left/Right, Page Left/Right and Up/Down.

## 9. LEDs and feedback

### 9.1 Deluge LEDs on the Push

Every Deluge LED shows somewhere, from the mirror (the surface reads each `PIC::setLEDOn()`/`setLEDOff()`). host, S.

| Deluge LED (`IndicatorLED`, `hid/led/indicator_leds.h`) | Shown on |
|---|---|
| PLAY, RECORD, SHIFT, SESSION_VIEW, CLIP_VIEW, KEYBOARD, SCALE_MODE, TAP_TEMPO | Play, Record, Shift, Session, Clip, Note, Scale, Tap Tempo; TAP_TEMPO also on Metronome |
| BACK, LOAD, LEARN | Undo, Browse, User |
| SAVE | Browse view [Save]; Delete while held |
| AFFECT_ENTIRE, CROSS_SCREEN_EDIT, SYNC_SCALING, TRIPLETS | [Affect], [X-Screen] or [Auto-scroll], [Fill], [Triplets] |
| SYNTH, KIT, MIDI, CV | The type keys; the clip type in the display's content band |
| MOD_0 to MOD_7 | Stage 1 only: the mod buttons on the upper row. From stage 2 not shown (the encoders no longer use mod pairs) |

### 9.2 Push button LEDs for host functions

Mute, Solo and Stop Clip: full while held or latched; Solo off in clip views. Repeat and Accent: full while on.
Quantize: off when the Quantize community setting is off. Left/Right: dim when there are more columns that way.
Page Left/Right: dim when scrolling is possible. Octave Up/Down: dim when there is room. White buttons
(*Push doc*, "2.6 LEDs") use off, dim and full. Mute, Solo and Stop Clip are RGB too (Ableton's `Push2-map.json`:
"Color"; corrected 2026-12-24). The other RGB buttons are the soft-key rows, the scene buttons, Play, Record and
Automate (docs/push2-mapping.md, front-panel table); Play and Record keep their green and red. host, S.

### 9.3 Pads and scene buttons

The Deluge's colors, as now. In Note view, a pad shows white while pressed, and its brightness follows pressure when
pressure is on. With Repeat on, the scene buttons show the rates, the current one white. In Session grid, the scene
buttons show each section's color, and the playing section's button pulses. host, S.

### 9.4 Display feedback

The encoder header (always, in parameter views), the touch overlay, the popup banner, the mini-map, the track strip
and meters, the "?" mark on an uncertain view in stage 1, and the OLED dock when needed (section 4.3). host, S each.

## 10. HDMI views

The board's HDMI screen (Dex tickets fz63lskj, bypuh0jq, dfz2pbc5) shows a large view chosen from the Push's view.
HDMI never takes input. With follow on (the default), its view changes when the Push's does; with follow off, it stays
on the view chosen in Setup (default: the Session clip grid with the dashboard). With no HDMI connected, nothing
changes on the Push. Every HDMI view reads the same engine-state snapshot (j0qwaow4) the Push screen reads.

| Push view | HDMI view | Adds over the Push | Needs | Tag, size |
|---|---|---|---|---|
| Any (stage 1, fz63lskj) | Mirror: the full 18 x 8 grid with the Push's window framed, every button LED, the current soft-key labels, the OLED image | The whole grid at once | Mirror data (stage 1) | host, M |
| Dashboard (bypuh0jq) | Tempo, swing, transport, CPU load and voice count, master meters, beside any view | Status at a glance | Snapshot transport and engine load (stage 2) | host, M |
| Session | Clip grid: every track as a column with name, color, clips, play state, sections; playhead; meters | All tracks and sections | Snapshot tracks (stage 2); meters patch | host, M |
| Arranger | Timeline, all tracks | Time beyond 16 columns | Snapshot tracks (stage 2) | host, M |
| Clip, synth | Piano roll of the whole clip; the Push's 8 columns and 8 rows framed; held notes highlighted | Note lengths, velocities, probability | Snapshot notes (stage 4) | host, L |
| Clip, kit | Drum rows with names, steps for the whole clip | Names, the whole clip | Snapshot notes (stage 4) | host, M |
| Note | Keyboard map with note names; held notes with pressure | Note names | Snapshot view (stage 2) | host, S |
| Audio clip | Waveform of the whole sample with markers | Detail | Snapshot waveform (stage 4) | host, M |
| Automation | All automated lanes of the clip as curves | Curves | Snapshot automation nodes (stage 4) | host, M |
| Device | Every bank of the target on one page, the current bank highlighted | All values at once | Snapshot parameters (stage 2) | host, M |
| Mix | Mixer: all tracks' meters, volumes, pans, sends, mute and solo | All tracks | Snapshot tracks; meters patch | host, M |
| Browse | File list with folders | Longer lists | Stage 4 | host, S |
| Setup | Host settings, large | | Stage 1 | host, S |

## 11. Walkthroughs with no HDMI

Each uses only the Push and its display. Each states the stage it needs. "Scene n" counts from the top (CC 43 is
scene 1).

### 11.1 Make a beat (kit), stage 3

1. Press **Session**. The pads show tracks as columns and sections as rows.
2. Hold **Add Track** and press the lower key **[Kit]**. A kit track appears in the next empty column. Tap its pad in
   the first row: a kit clip is made. Double-tap it to open it.
3. Press **Browse**, turn the **master encoder** to a kit, press the **master button**.
4. Tap pads to place steps: each row is a drum, each column a step. **Right** shows steps 9-16, and again 17-24.
5. Press a **scene button** to hear that drum and select it: the encoders show its [Sample] bank. Auditions sound at
   the velocity you strike.
6. Press **Play**. Press the upper key **[Filter]** and turn **encoder 1**: the drum's cutoff, named and valued on
   the display. Press the lower key **[Affect]** to work on the whole kit instead.
7. Hold **Mute** and press scene 2 to mute the second drum.
8. Hold **Delete** and press a step on the row of a drum you don't want: the row is deleted. **Undo** brings it back.

### 11.2 Play a synth, stage 3

1. In **Session**, select a track with the lower row, or hold **Add Track** and press **[Synth]**. Tap an empty pad
   in its column to make a clip.
2. Press **Browse**, choose a preset with the **master encoder**, press the **master button**.
3. Press **Note**. The pads are a keyboard; play with velocity and press into the pads for pressure. The **touch
   strip** bends. **Layout** changes the layout; **Octave Up/Down** move by an octave.
4. Hold **Scale**: the root and scale are on the display. Turn the **master encoder** for the root, **encoder 1** for
   the scale.
5. With playback stopped, press **Record**, then **Play**: what you play, with its velocity and pressure, is recorded.
   Press **Play** to stop.
6. Press **Repeat** and hold a pad: it repeats at the rate lit on the scene buttons.

### 11.3 Edit a sound, stage 2 (step 4 native from stage 4)

1. In a synth clip, press **Device**. The upper row shows the banks: Osc 1, Osc 2, Filter, Env, LFO, FX, Voice, More.
2. Press **[Osc 1]**: the encoders are its 8 controls. Touch one to see it large; turn it to change it.
3. Press **[Env]**, then the lower keys **[Env 1]** to **[Env 4]**: attack, decay, sustain, release of each envelope.
4. Press **[Filter]**. To pick the filter type, turn the encoder under **LPF mode** (stage 4). Before stage 4, touch
   that encoder and press the **master button**, choose the type in the Deluge menu view with the master encoder, and
   press **Undo** to come back.
5. Hold **Delete** and touch an encoder to reset that parameter.
6. Hold a step pad and turn **encoder 1**: a step lock on that step only.
7. Press **Device** to leave. The encoders keep the bank you chose while you play.

### 11.4 Arrange, stage 2

1. In **Session**, each row is a section. Press a **scene button** to launch every clip in that section.
2. Hold **Mute** and use the lower row to mute and unmute tracks; **Shift + Mute** latches it.
3. Stop playback. Hold **Record** and press **Session**: arrangement recording starts (only from stopped,
   `session_view.cpp:266`). Launch sections as you go; press **Play** to stop.
4. Press **Session** again: the Arranger. **Page Left/Right** move a bar, **Left/Right** 8 columns, the Clip page's
   Zoom (or **Select + Page**) zooms, **Up/Down** move between tracks.

### 11.5 Mix, stage 2 (meters with the per-output meters patch)

1. Press **Mix**. The encoders are the 8 tracks' volumes. With the meters patch, the display shows each track's level.
2. Press the upper key **[Pan]**, then **[Reverb]**, for the same tracks' pans and reverb sends.
3. Press **Right** for tracks 9-16.

### 11.6 Save, stage 1 (native name entry from stage 4)

1. Press **Browse**, then the upper key **[Save]**. With **[Song]** as the target, the save screen opens.
2. Name the song on the pads (the Deluge's QWERTY keyboard, 8 columns at a time, **Left/Right** to move), or from
   stage 4 with the encoders as letters; or keep the suggested name.
3. Press the **master button** to save. To save the clip's preset instead, press **[Synth]** or **[Kit]** first.

## 12. Decisions (Eric 2026-12-12)

Eric reviewed this spec on 2026-12-12 (22:30, through the PM). He accepted every change to his earlier answers
(section 12.1) and the recommended answer to every design question (section 12.2). No questions remain open.

### 12.1 Changes to Eric's earlier answers: all accepted

The earlier answers are Q1-Q7 in docs/push2-mapping.md. Each row below now replaces the earlier answer.

| Q | Earlier answer | Decision | Reason |
|---|---|---|---|
| Q1 | B: the 8 mod buttons on the lower row, CC 20-27, with the pair names on the display | No mod buttons on the Push from stage 2. The 8 encoders are a named parameter page in every view (Device banks, Mix properties, Clip page, step locks, Note page). The Deluge's gold-knob assignments survive as the [Knobs] bank. The lower row is the view's options and, in Session and Mix, track select. Stage 1 keeps the mod buttons on the upper row as a stopgap. | 8 parameters of the player's choice instead of 2 fixed pairs. |
| Q2 | A: meters on the display beside the OLED image | Each encoder's header cell carries its value as text and a bar. Track level meters live in Session's track strip and in Mix. | The value sits over the knob that changes it. Per-track meters need the per-output meters patch. |
| Q3 | C: keep the mute column's order on the upper row; Page Left/Right page the grid too | Session and Mix: Mute, Solo and Stop Clip held turn the lower row into per-track mute, solo and stop, as on a Push. Arranger and clip views: the scene buttons become the mute column while Mute is held. Left/Right move 8 columns continuously; Page Left/Right move a bar. | The upper row chooses banks. Per-track state on the track-select row is the Push's own pattern. |
| Q4 | B: Up and Down are one Y detent a press | Kept: one row a press. | |
| Q5 | A: encoder pushes on separate buttons | The gold-knob pushes are no longer needed: their functions (filter type, ping-pong, stutter) are named controls in banks, and stutter is Repeat held. The X push stays on Select, the Y push on [Y knob] in clip views, the select push on the Master button, the tempo push inside the Quantize gesture. | Named controls replace hidden push functions. |
| Q6 | B: track encoders 3-6 and swing as copies of the gold knobs | Each track encoder has its own parameter. The swing encoder is swing. | Copies add nothing. |
| Q7 | A: the switch that lifts the Deluge limits is a host setting only | A runtime engine setting, through the "limits as settings" patch (patch, M): the culling limit and voice starts per render become variables, set from Setup. Default: the Deluge's values until a board run measures the UNO Q's headroom (decision D2 below). Per-sound voice counts (`Sound::maxVoiceCount`) stay in each sound. Sections rise to 64 with the "more sections" patch. | A `constexpr` cannot be moved from the host; ADR 0006 allows the patch, and it is generic enough to go upstream. |
| Sidebar (ADR 0004) | Audition column on the scene buttons, mute column on the upper row | Session (grid, the Push default): scene buttons launch sections; per-track state on the lower row. Arranger and clip views: audition on the scene buttons, the mute column while Mute is held. Note view with Repeat on: repeat rates. | Matches the Push's own Session and Note modes. ADR 0004's sidebar text needs an amendment (section 15). |
| Step locks (new) | The Deluge writes per-step parameter locks when a gold knob turns with steps held | Kept and widened: with steps held, all 8 encoders write step locks on the current bank ([Locks], the default); [Note] edits the held notes instead. | Nothing a Deluge player relies on is lost, and 8 parameters can be locked instead of 2. |
| Metronome button (new) | The current code puts TEMPO_ENC on Metronome | Metronome toggles the metronome (Shift + TAP_TEMPO); TEMPO_ENC moves into the Quantize gesture. | The label then does what it says. |

### 12.2 Design questions: all answered with the recommended option

| # | Question | Decision | Reason |
|---|---|---|---|
| D1 | Session layout on the Push | The Deluge's grid layout by default, tracks as columns and sections as rows. Layout switches to rows, and the choice is saved in the song's own layout setting. | It is the Push's own Session model, and the lower row lines up with the tracks. |
| D2 | Default Deluge limits once the limits patch exists | The Deluge's values, until a board run measures the UNO Q's headroom; then decide. | Underruns are worse than culling, and ADR 0006 recommends the same. |
| D3 | Encoders in clip and Note views | The current sound's banks, the same as Device, with [Clip] for the Clip page. | Sound shaping while playing is the common case, and one model holds everywhere. |
| D4 | Encoders while steps are held | Step locks on the current bank by default ([Locks]); [Note] for note properties second. | It is what both a Deluge and a Push do with a held step. |
| D5 | Settings before native settings exist (stages 2-3) | Touch the encoder and press the Master button to open the setting in the Deluge menu view. | One entry point that takes no soft key away from any view. |
| D6 | Mute and Stop Clip | Mute toggles clip status instantly; Stop Clip is the same toggle, quantized to the launch boundary. | Both use the engine's own clip status, so saved songs mean the same. |
| D7 | Mix volume and pan per clip | Keep the Deluge's behavior (a track's volume and pan live in each clip's parameters) and show it: the Mix header marks such a value "this clip". | No song changes meaning. |
| D8 | Velocity | Push velocity on, with a curve in Setup; "Fixed" brings back the Deluge's behavior. | It is the Push's main advantage. |
| D9 | Pad pressure | Polyphonic pressure on in Note view (the Push's aftertouch-mode sysex sets it). | Sounds that patch pressure come alive; sounds that do not are unaffected. |
| D10 | The OLED image | Shown only when a firmware UI has no native page, plus a debug toggle in Setup. | Every function stays reachable without taking space in normal play. |
| D11 | Section limit | Raised to 64 through the "more sections" patch, with `deluqSection` for clips past 23. | 8 rows a page makes 24 only three pages, and a real Deluge still loads the song. |
| D12 | A sound's own encoder pages saved in its file | Yes, in stage 5, after the default banks have been played. | The default banks show first which controls players miss. |

### 12.3 HDMI

Eric's stance stands (2026-12-12, 20:59): the HDMI screen is an optional extra view, never required. The Push 2 and
its own display do most things alone, and HDMI views follow and expand the Push's state (section 10).

## 13. Implementation map

"Engine hook" is what is read, called, patched, or which Deluge input is sent.

| Design element | Tag, size | Module | Engine hook | Dex |
|---|---|---|---|---|
| Button map (section 8) | host, M | p2ds0jle (inputs), ue7ubxax (per-view meaning); `surface_mapping.{h,cpp}` (`kButtons`, `delugeEncoderFor`, `pushButtonFor`) | `KnownButtons` coordinates, `definitions_cxx.hpp` | quut810b, p2ds0jle |
| One ordered input queue (PIC bytes, pins, commands) | host, M | p2ds0jle | the PIC serial port item; the command task | p2ds0jle |
| Mirror: LEDs, pad colors, OLED frames | host, S | p2ds0jle (`front_panel.cpp`, `PicFrontPanel::pump()`) | `PIC::setLEDOn()`, pad colors, OLED | p2ds0jle |
| Encoder turns never dropped | host, S | p2ds0jle (`Link::route()`, `surface_link.h:50`) | encoders' pins; later set-parameter | p2ds0jle |
| Boot guard | host, S | p2ds0jle; a flag in `host_main.cpp` | `RESET_SETTINGS` read loop, `host_main.cpp:97-131` | p2ds0jle, quut810b |
| Stage 1 view inference with an uncertain mark | host, S | ue7ubxax | LEDs (section 3) | ue7ubxax |
| Macros (section 2.7) | host, S each | p2ds0jle | PIC bytes, encoder pins | quut810b |
| Display layout, header, touch overlay, popup banner, mini-map, OLED dock | host, M | 3m7kc3yg (drawing, own thread), ue7ubxax (what to draw) | OLED frames, snapshot | 3m7kc3yg |
| Soft-key pages and labels, palette, LED schemes | host, M | ue7ubxax | snapshot view part | ue7ubxax |
| Surface API task (scheduler registration, card routine deferral) | host, S | p2ds0jle, j0qwaow4 | `addRepeatingTask()` with `RESOURCE_SD_ROUTINE`; `sdRoutineLock` | p2ds0jle, j0qwaow4 |
| Snapshot: view, transport, engine load, tracks | host, M | j0qwaow4 | `getRootUI()`, `getCurrentUI()`, `getCurrentOutputType()`, `PlaybackHandler`, `Song` outputs | j0qwaow4 |
| Snapshot: parameters | host, M | j0qwaow4 | `params::getParamDisplayName()`, `ModControllable::getParamFromModEncoder()`, `AutoParam` values | j0qwaow4 |
| Snapshot: levels | host, S (master); patch, M (per output) | j0qwaow4 | `AudioEngine::approxRMSLevel`; per-output meters patch | j0qwaow4 |
| Snapshot: popups (built) | host, S | `popup_text.h`, `popup_display.h` | the OLED display's virtual functions | 5vwxh1vv |
| Snapshot: settings | host, L | j0qwaow4 | sound editor menu items | j0qwaow4 |
| Snapshot: notes, automation nodes, waveform | host, M each | j0qwaow4 | `InstrumentClip`, `NoteRow`, `AutoParam` nodes, `WaveformRenderer` | j0qwaow4, dfz2pbc5 |
| Parameter-edit seam | patch, S | `deluge/patches/` | public wrapper of `View::modEncoderAction_existentParam()` | new ticket under 9mn33zse |
| Command path: set parameter (caller) | host, M | p2ds0jle | the seam | p2ds0jle |
| Command path: select, scroll, zoom, launch, mute, solo, stop, double | host, M | p2ds0jle | `Song::setCurrentClip()`, `Session::toggleClipStatus()`, `Session::soloClipAction()`, `Song::songGridScrollX`, `doubleClipLengthAction()` | p2ds0jle |
| Named encoder pages and Device banks | host, M (parameters); host, L (settings) | ue7ubxax (bank tables), p2ds0jle (commands) | parameter ids in `modulation/params/param.h` | ue7ubxax, quut810b |
| Settings fallback (touch + Master) | host, S | ue7ubxax, p2ds0jle | the sound editor opened at a menu item | ue7ubxax |
| Step locks | host, S (on the seam) | ue7ubxax | `noteLocks` through the seam | quut810b |
| Clip page, Note page | host, M; host, L | ue7ubxax, p2ds0jle | X encoder gestures; `NoteRow` edits with undo | quut810b |
| Session track grid, double-tap, 8-column window, continuous paging | host, S; host, M | ue7ubxax, p2ds0jle | `SessionView::gridHandlePads()`, X scroll | quut810b |
| Mix view | host, M | ue7ubxax | volume, pan, send parameters per clip | quut810b, bypuh0jq |
| Scale overlay | host, M | ue7ubxax | snapshot root and scale; select turns | ue7ubxax |
| Pad velocity (keyboard, audition) | host, S | p2ds0jle | `MatrixDriver::padAction(x, y, velocity)` | quut810b |
| Step velocity | host, M | p2ds0jle | note velocity command after `editPadAction()` | quut810b |
| Pressure and bend (with the aftertouch-mode sysex) | host, M | p2ds0jle | `MelodicInstrument::polyphonicExpressionEventPossiblyToRecord()` | quut810b |
| Touch strip row scroll | host, S | p2ds0jle | Y encoder detents | quut810b |
| Pedals (sustain, pedal 2) | host, S | p2ds0jle | `SoundInstrument::ccReceivedFromInputMIDIChannel()`; Deluge presses | quut810b |
| Stutter (Repeat held) | host, S | p2ds0jle | `ModControllableAudio::beginStutter()` | quut810b |
| Note repeat | host, M | p2ds0jle (timed presses), ue7ubxax (rates) | `padAction()`, `PlaybackHandler::getActualSwungTickCount()` | new ticket |
| Accent | host, S | ue7ubxax | velocity 127 on presses | quut810b |
| Native file list and name entry | host, M each | ue7ubxax, j0qwaow4 | the browser's current folder; the save UI's name | new ticket (name entry), quut810b |
| Host settings and Setup view | host, M | ue7ubxax (pages), p2ds0jle (applies settings) | Shift + select for the Deluge's settings | quut810b |
| Limits as settings | patch, M | `deluge/patches/`; Setup in ue7ubxax | `numSamplesLimit`, `cullVoices()`, `kMaxVoiceStartsPerRender` (`processing/engines/audio_engine.cpp`) | new ticket under 9mn33zse |
| Per-output meters | patch, M | `deluge/patches/`; j0qwaow4 reads | output render loop, beside `approxRMSLevel` | new ticket |
| More sections | patch, M | `deluge/patches/` | `kMaxNumSections` (`definitions_cxx.hpp:456`), `Clip::readTagFromFile()`, `session_view.cpp:2222` and `:1104` | 31dv34nm (patch 0003) |
| Encoder pages in files | patch, M; host, M (editing UI) | `deluge/patches/`; ue7ubxax | `Sound::readTagFromFileOrError()` and its writer | new ticket |
| Display text hook (built) | host, S | `popup_display.h` | the OLED display's virtual functions | 5vwxh1vv |
| HDMI stage 1 mirror | host, M | HDMI writer fed from the mirror and ue7ubxax's labels | mirror | fz63lskj |
| HDMI stage 2 dashboard | host, M | HDMI writer over j0qwaow4 | snapshot transport, engine load, levels | bypuh0jq |
| HDMI stage 3 editor | host, L | HDMI writer over j0qwaow4 | snapshot notes, automation nodes, waveform, parameters | dfz2pbc5 |

### Tests

- Each macro: a test in `surface_tests.cpp` in the style of the existing ones: given a Push input and the firmware's
  LED answers, the right PIC bytes and pin turns in order, and everything released.
- The boot guard: the Master button held from link start, across `resendButtonStates()`, never sends byte 175 before
  the guard opens.
- `Link::route()`: a burst of encoder deltas arrives in full.
- The input queue: a command queued after a PIC press executes after it.
- The surface API: headless tests (`deluge/tests/unit/headless`) that run the firmware, send a command (set a
  parameter, press a pad with velocity, hold a step and set a lock) and read the snapshot; and a test that commands
  queued during the card routine run only after it.
- Each engine patch: the test its header names (ADR 0006, "How a patch is described"), and for a patch that writes a
  field, the round trip of ADR 0006's "File format" test. For more sections: `deluqSection` wins before or after
  `section` in the clip's attributes.

### Extension point: FM-1 synth engines (q2t8atk2)

A future idea, not designed here: FM-1 synth engines, such as Eric's fm1-8p, as extra instrument types. They would
plug in as a new output type in the engine (an engine patch adding the instrument class and its key in the type list,
`model/output.h`), which the Push shows as one more key on the Type page, the clip-held keys and the Add Track keys.
Their sound editing needs no new surface code: the Device banks are filled from the snapshot's parameter list, so a
new engine that lists its parameters with names gets banks, encoder pages, HDMI device pages and a sound's own pages.

## 14. Follow-ups

For the PM. This spec edits no other file.

- **ADR 0004 amendment.** ADR 0006 already amends ADR 0004's rule that `deluge/src` stays unmodified, and lists that
  amendment among its slice 2 changes ("Changes this needs elsewhere"). What remains for this spec: ADR 0004's
  **Grid** text (half-grid paging as the grid model; this spec has continuous 8-column moves and the Session track
  window, section 7.1), its **Sidebar** text (audition on the scene buttons and the mute column on the upper row; this
  spec moves per-track state to the lower row in Session and the mute column to Mute held elsewhere, section 12), and
  its Deluge-first reading of the panel (this spec is Push-native over Deluge parity, while the file and sound rules
  stand).
- **docs/push2-mapping.md**: its "not changed" and "read only" lines, and Q1-Q7 as amended in section 12.1.
- **GLOSSARY.md**: "surface API", "engine-state snapshot", "command path", "card routine", "model stack", "bank",
  "step lock", "OLED dock", "Deluge menu view".
- **New tickets**: the parameter-edit seam and one per other engine patch in section 2.5 (under 9mn33zse's
  mechanism), one for the settings path risk, one for note repeat, and one for native name entry (all as in section
  13).
- **Mockups**: all 19 files listed in section 4.4 exist under `docs/ux/`. Four show extra states of a view
  (`display-session-mute.svg`, `display-clip-kit-affect.svg`, `display-device-touch.svg`, `display-browse-dock.svg`);
  two are views of their own (`display-note-edit.svg`, `display-deluge-menu.svg`). All match this spec.
