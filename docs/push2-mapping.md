# Push 2 input mapping

Every Deluge control, and the Push 2 control that stands for it. Spec for Dex ticket quut810b ("Surface: play the
Deluge from the real Push 2"), under its parent, the Push 2 surface adapter (Dex ticket 7t1js4ih). Docs only: the
code that does this today is `deluge/tests/unit/surface/surface_mapping.{h,cpp}` (the mapping tables) and
`surface_core.cpp` (the window and the PIC bytes). Where this doc and that code differ, the difference is listed
under [Conflicts](#conflicts) and [Follow-up implementation](#follow-up-implementation).

Date: 2026-12-12. Status: Eric's answers to the 7 open questions are in (2026-12-12); see
[Decisions](#decisions-eric-2026-12-12). Remaps under the intuitive-mapping rule are proposals until he confirms
them.

## Rules this follows

- **Intuitive first (Eric, 2026-12-12 20:49):** "If there are more intuitive ways of mapping Deluge controls to the
  Push 2, we should do that." A Push-native, intuitive mapping beats a literal 1:1 copy of the Deluge's layout. A
  Push button whose printed label names a Deluge function does that function, where the firmware has it. The
  surface can do this without changing the firmware: it sends the button presses (or the Shift chord) a Deluge
  player would make for that function.

From ADR 0004 ("A Deluge first, with improvements and adjustments that make sense"):

- Behave like a real Deluge wherever a player would notice. Differ only where the hardware differs, or where a
  change clearly plays better, is additive and never changes what an existing Deluge song does.
- **Half-grid paging.** The Push's 8x8 pads show 8 of the Deluge's 16 main-grid columns; the left and right arrows
  page between the two halves (see GLOSSARY.md, "Half-grid paging").
- **Sidebar.** The audition column goes on the Push's 8 scene-launch buttons, the mute column on the 8 upper-row
  buttons above the display (Eric, 2026-12-12).
- **Deluge limits.** The Deluge's voice and CPU limits are on by default; a host setting lifts them, off by default
  (GLOSSARY.md, "Deluge limits").
- The firmware under `deluge/src` is not changed. The surface link plays the Deluge's PIC chip and encoder pins, so
  every control below reaches the firmware as the same input a real Deluge front panel gives.

## Sources

- **Push 2:** Ableton, "Ableton Push 2 MIDI and Display Interface Manual", revision 1.1,
  [github.com/Ableton/push-interface](https://github.com/Ableton/push-interface),
  `doc/AbletonPush2MIDIDisplayInterface.asc`. Cited below as *Push doc* with its section names: "2.3 MIDI Mapping"
  (the figure `doc/MidiMapping.png`), "2.6 LEDs" (with "2.6.5 Default Color Palettes"), "2.7 Buttons", "2.8 Pads",
  "2.9 Encoders", "2.10 Touch Strip", "2.11 Pedals", "3 Display Interface" and "Appendix A: MIDI Implementation
  Chart". The section numbers are the ones AsciiDoc generates (the file is `:numbered:`). Section 2.7 refers to the
  figure for button numbers; every CC number below was checked against the figure, Appendix A and the repo's
  `doc/Push2-map.json`, and all three agree.
- **Deluge:** the firmware in this repo, `deluge/src` (nightly DelugeFirmware `main`, see `UPSTREAM`), read only.
  Paths below are relative to `deluge/src`.

Push 2 MIDI basics (*Push doc*, "2.2 MIDI Messages", "2.7 Buttons", "2.8 Pads", "2.9 Encoders"):

- Pads send Note On/Off, notes 36 to 99, rows of 8 from the bottom left (36) to the top right (99).
- Buttons send CC, value 127 pressed and 0 released.
- Encoders send CC with a 7-bit two's-complement relative value: 1 to 63 is right, 127 to 64 is left. About 210 steps
  a turn, "except for the detented tempo encoder, where one turn is 18 steps". Touching an encoder sends a note
  (velocity 127, then 0 on release): track encoders notes 0-7, master 8, swing 9, tempo 10. (The Examples table in 2.9
  gives 0x90 0x47, note 71, for "leftmost track encoder touched"; the figure puts [nn0] over CC 71 and
  `doc/Push2-map.json` gives track 1's touch as 0, while Appendix A lists only "0-10, 12" with no per-encoder notes.
  Trust 0. Check on hardware.)

## The Deluge's controls

What the firmware reads, by where it reads it.

| Group | Count | Where the firmware reads it |
|---|---|---|
| Main pads | 16 x 8 = 128 | PIC pad bytes, decoded by `Pad::Pad(uint8_t)` (`deluge/hid/matrix/pad.cpp`) into x 0-15, y 0-7; handled by `MatrixDriver::padAction()` (`deluge/hid/matrix/matrix_driver.cpp`), then the current UI's `padAction()`. Grid size: `kDisplayWidth` 16, `kDisplayHeight` 8 (`definitions_cxx.hpp`). |
| Sidebar pads | 2 x 8 = 16 | The same pad bytes, x 16 and 17 (`kSideBarWidth` 2, `definitions_cxx.hpp`). In clip view x 16 is mute and x 17 is audition: `InstrumentClipView::padAction()`, `InstrumentClipView::mutePadPress()`, `InstrumentClipView::auditionPadAction()` (`deluge/gui/views/instrument_clip_view.cpp`). In song view x 16 is clip status/mute and x 17 is the section column: `SessionView::padAction()`, `SessionView::sectionPadAction()` (`deluge/gui/views/session_view.cpp`). |
| Front-panel buttons | 20 | PIC button bytes, handled by `Buttons::buttonAction()` (`deluge/hid/buttons.cpp`). Coordinates: the `*ButtonCoord` constants in `definitions_cxx.hpp`; names: `enum KnownButtons` (`deluge/hid/button.h`). |
| Mod buttons (parameter buttons beside the gold knobs) | 8 | PIC button bytes at `modButtonX`/`modButtonY` (`deluge/util/functions.cpp`; `kNumModButtons` 8 in `definitions_cxx.hpp`), dispatched by `Buttons::buttonAction()` to `View::modButtonAction()` (`deluge/gui/views/view.cpp`). |
| Encoder pushes | 6 | PIC button bytes: `MOD_ENCODER_0`, `MOD_ENCODER_1`, `SELECT_ENC`, `TEMPO_ENC`, `X_ENC`, `Y_ENC` (`deluge/hid/button.h`). Gold knob pushes go to `View::modEncoderButtonAction()`. |
| Encoders | 6 | Quadrature pins polled by `poll_encoder_pins()` (`deluge/hid/encoders.cpp`), not the PIC link: `scrollX`, `scrollY`, `tempo`, `select` (detented) and `mod0`, `mod1` (the gold knobs, continuous) (`deluge/hid/encoders.h`, `kNumFunctionEncoders` 4, `kNumModEncoders` 2). Turned into UI calls by `interpretEncoders()` (`deluge/hid/encoder_input.cpp`). On the host these are the encoders' pins (GLOSSARY.md). |
| Button LEDs | 20 + 8 | `enum class LED` (`deluge/hid/led/indicator_leds.h`): one per front-panel button and `MOD_0`-`MOD_7` for the mod buttons; set by `indicator_leds::setLedState()`, sent as `PIC::setLEDOn()`/`PIC::setLEDOff()` (`deluge/drivers/pic/pic.h`). |
| Gold knob indicators | 2 x 4 | `kNumGoldKnobIndicatorLEDs` 4 (`definitions_cxx.hpp`), set by `indicator_leds::setKnobIndicatorLevel()` (`deluge/hid/led/indicator_leds.cpp`), sent as `PIC::setGoldKnobIndicator()` (`deluge/drivers/pic/pic.h`). |
| Pad colors | 18 x 8 | `PIC::setColourForTwoColumns()` (`deluge/drivers/pic/pic.h`), from `PadLEDs::sortLedsForCol()` (`deluge/hid/led/pad_leds.cpp`). <!-- spelling: ok, a firmware identifier --> |
| OLED | 128 x 48, 1 bit | Covered by the surface spec (7t1js4ih); not an input, listed for completeness. |

The Deluge's pads have no velocity: the PIC sends a press and a release only. (Nightly upstream has mic velocity,
`deluge/hid/mic_velocity/`, which derives velocity from the Deluge's own microphone.)

## Mapping

### Main pads (half-grid paging)

| Deluge | Push 2 | Notes |
|---|---|---|
| Main pad (x, y), x 0-7, while the left half shows | Pad note 36 + 8y + x | Push row 0 (bottom) is Deluge y 0 (*Push doc*, "2.8 Pads"). |
| Main pad (x, y), x 8-15, while the right half shows | Pad note 36 + 8y + (x - 8) | |
| Page to the left half | Left arrow, CC 44 | `kWindowLeftCC` in `surface_mapping.h`. |
| Page to the right half | Right arrow, CC 45 | `kWindowRightCC`. |
| Page to the left half, too | Page Left, CC 62 | Eric, Q3 = C. Not in the code yet. |
| Page to the right half, too | Page Right, CC 63 | Eric, Q3 = C. Not in the code yet. |
| Which half shows | Left/right arrow LEDs, and Page Left/Right LEDs the same way: the lit button points to the hidden half | `surface_core.cpp` repaints all 64 pads from the remembered colors on each page. |
| Pad color (x, y) | Pad LED, Note On with a palette index (*Push doc*, "2.6.1 Setting LED Colors") | Only the visible half is sent. Colors go through a reprogrammed palette (entries 1-63, `delugeEntryColor()`, `paletteIndex()`). |

A press held across a page change is released on the pad it was pressed on, not the pad now under the finger
(fixed in 7t1js4ih). Paging is not the Deluge's own horizontal scroll: the x encoder still moves through time,
exactly as on a Deluge, and the page only chooses which 8 of the 16 visible columns are on the Push.

### Sidebar

| Deluge | Push 2 | Notes |
|---|---|---|
| Audition column, x 17, row y | Scene-launch button CC 36 + y (CC 36 bottom, "scene 8"; CC 43 top, "scene 1") | *Push doc*, Appendix A. Same row as the pads beside it. |
| Mute column, x 16, row y | Upper-row button CC 109 - y (button 1, CC 102, is the top row y 7; button 8, CC 109, is the bottom row y 0) | *Push doc*, Appendix A: "track 1 button above display" is CC 102. The column is laid on its side; see Conflicts. |
| Sidebar LED colors | Scene and upper-row buttons are RGB (*Push doc*, "2.3 MIDI Mapping" figure) | Done in `surface_core.cpp`: `PIC::setColourForTwoColumns()` colors for x 16-17 are kept in `sidebarColor_` and sent by `sidebarColorMessage()`, and `Core::start()` sends all 16 again. The 7t1js4ih status note "not stored yet" is out of date. <!-- spelling: ok, a firmware identifier --> |

### Front-panel buttons (20)

Deluge names from `enum KnownButtons` (`deluge/hid/button.h`), coordinates from `definitions_cxx.hpp`. Push names
and CCs from the *Push doc* figure and Appendix A. "Today" is `kButtons` in `surface_mapping.cpp`; "Spec" is this
doc, with Eric's answers and the intuitive-mapping rule applied. Rows marked *proposed* need Eric's confirmation.

| Deluge button | (x, y) | Today | Spec | Push LED | Why |
|---|---|---|---|---|---|
| PLAY | 8, 3 | Play 85 | Play 85 | RGB, green (126) | Same label. |
| RECORD | 8, 2 | Record 86 | Record 86 | RGB, red (127) | Same label. |
| SHIFT | 8, 0 | Shift 49 | Shift 49 | white | Same label. |
| TAP_TEMPO | 7, 3 | Tap Tempo 3 | Tap Tempo 3 | white | Same label. |
| BACK | 7, 1 | Undo 119 | Undo 119 | white | The firmware's BACK is its undo, and Shift+BACK its redo (`View::buttonAction()`, `deluge/gui/views/view.cpp`: `GlobalMIDICommand::UNDO`/`REDO`), so Undo is the right label. The Deluge has no separate undo button (`undoButtonX` is not defined), so BACK's other job, leaving a menu, also lives on Undo. |
| SESSION_VIEW (song) | 3, 1 | Session 51 | Session 51 | white | Closest label. |
| CLIP_VIEW | 3, 2 | Clip 113 | Clip 113 | white | Same label. |
| KEYBOARD | 3, 3 | Note 50 | Note 50 | white | Push's Note is its keyboard mode. |
| SCALE_MODE | 6, 0 | Scale 58 | Scale 58 | white | Same label. |
| LOAD | 6, 1 | Browse 111 | Browse 111 | white | Push's Browse loads things. |
| SAVE | 6, 3 | New 87 | New 87, and Delete 118 while a main-grid pad is held (*proposed*) | white | The Push has no Save button, so SAVE stays on New. The Deluge's SAVE is also its delete when a clip or note row is held ("Save / delete button if NoteRow held down", `InstrumentClipView::buttonAction()`, `deluge/gui/views/instrument_clip_view.cpp`; the `b == SAVE` branch with a clip pressed in `SessionView::buttonAction()`, `deluge/gui/views/session_view.cpp`). Push players delete with hold + Delete, so Delete sends SAVE only while a main-grid pad is held, and nothing otherwise: a plain SAVE press opens the save screen, and SAVE with an audition button held saves a kit row (the `UI_MODE_AUDITIONING` branch). |
| AFFECT_ENTIRE | 3, 0 | Device 110 | Device 110 | white | No Push label fits; Device is the nearest "whole instrument" idea. |
| CROSS_SCREEN_EDIT | 6, 2 | Layout 31 | Layout 31 | white | No Push label fits. |
| LEARN | 7, 0 | Automate 89 | Automate 89 | RGB, white (122) | No Push label fits. |
| SYNC_SCALING | 7, 2 | Quantize 116 | Quantize 116 | white | No better label. Not the Deluge's quantize, which is a runtime feature on the tempo encoder in clip view (`interpretEncoders()`, `deluge/hid/encoder_input.cpp`). |
| TRIPLETS | 8, 1 | Repeat 56 | Repeat 56 | white | No Push label fits. |
| SYNTH | 5, 0 | Lower row 3, 22 | Add Device 52 | white | Moved off the lower row, which now selects mod pairs (Q1 = B). "Add a synth". |
| KIT | 5, 1 | Lower row 4, 23 | Add Track 53 | white | Moved for Q1 = B; beside SYNTH. |
| MIDI | 5, 2 | Lower row 5, 24 | Mix 112 | white | Moved for Q1 = B; no label fits. |
| CV | 5, 3 | Lower row 6, 25 | User 59 | white | Moved for Q1 = B; no label fits. |

Each Deluge LED shows on the button that stands for it (`litValue()` in `surface_mapping.cpp`; palette entries 122,
126, 127 are kept stock, *Push doc* "2.6.5 Default Color Palettes"). The Deluge's blinking LEDs
(`indicator_leds::blinkLed()`) arrive as on/off messages and blink the same way.

### Push buttons that do a Deluge function by name (proposed)

The intuitive-mapping rule. Each sends what a Deluge player presses for that function.

| Push 2 button | Deluge function | What the surface sends | Firmware evidence |
|---|---|---|---|
| Metronome, CC 9 | Metronome on/off | SHIFT + TAP_TEMPO (no extra Shift if Shift is already held) | `View::buttonAction()` (`deluge/gui/views/view.cpp`): TAP_TEMPO with Shift calls `PlaybackHandler::toggleMetronomeStatus()` (`deluge/playback/playback_handler.cpp`). Its LED copies the TAP_TEMPO LED, which `PlaybackHandler::setLedStates()` lights while the metronome is on. |
| Solo, CC 61 | Solo a clip (hold Solo, press the clip) | The X_ENC push, held while Solo is held | `SessionView::gridHandlePadsLaunchToggleArming()` (`deluge/gui/views/session_view.cpp`) solos with `session.soloClipAction()` while `horizontalEncoderPressed`. That is the grid layout; the row layout is to be checked on hardware. X_ENC's other press-and-turn uses (for example, nudging sync with the tempo encoder, `PlaybackHandler::tempoEncoderAction()`) come with it. |
| Undo, CC 119 (Shift + Undo: redo) | Undo, redo | BACK (Shift + BACK) | As in the table above. |
| Delete, CC 118 | Delete the held clip or note row | SAVE, only while a pad is held | As in the table above. |
| Swing encoder, CC 15 | Swing amount | Tempo-encoder detents with SHIFT held | `PlaybackHandler::tempoEncoderAction()`: with Shift held, the tempo encoder edits the swing amount (`commandEditSwingAmount()`). A change to Eric's Q6 answer; see [Deviations](#deviations-from-erics-7-answers). |

Push labels with no Deluge equivalent stay unassigned: Mute (the Deluge's mute is the sidebar column, already on the
upper row), Stop Clip, Duplicate (the Deluge clones by holding one pad and pressing another, not by a button),
Convert, Double Loop, Fixed Length.

### Mod buttons (8): the lower row (Q1 = B)

| Deluge mod button (index, `modButtonX`/`modButtonY`) | LED | Push 2 | CC |
|---|---|---|---|
| 0 (1, 0) | `MOD_0` | Lower-row button 1 | 20 |
| 1 (1, 1) | `MOD_1` | Lower-row button 2 | 21 |
| 2 (1, 2) | `MOD_2` | Lower-row button 3 | 22 |
| 3 (1, 3) | `MOD_3` | Lower-row button 4 | 23 |
| 4 (2, 0) | `MOD_4` | Lower-row button 5 | 24 |
| 5 (2, 1) | `MOD_5` | Lower-row button 6 | 25 |
| 6 (2, 2) | `MOD_6` | Lower-row button 7 | 26 |
| 7 (2, 3) | `MOD_7` | Lower-row button 8 | 27 |

The lower row is RGB (*Push doc* figure), so the lit mod button can take a color. Each button's pair name (the two
parameters that mod button gives the gold knobs) is drawn on the display right above it; see [Display](#display).
Two things to check before coding: the Deluge's two columns of 4 become one row of 8, with column x 1 on the left,
and y 0 is taken as the first button of each half (check against the Deluge's printed panel). The pair names are
printed on the Deluge's panel, not held as strings the surface can read, so the labels are a fixed table in the
surface code, to be taken from the Deluge's panel or manual.

### Encoders (6) and their pushes (6)

| Deluge encoder (`deluge/hid/encoders.h`) | Push 2 encoder | CC | Steps per Deluge detent | Push for the encoder's switch | CC |
|---|---|---|---|---|---|
| `mod1`, upper gold knob | Track encoder 1 | 71 | 8 | Octave Up (`MOD_ENCODER_1`), moved off lower row 1 | 55 |
| `mod0`, lower gold knob | Track encoder 2 | 72 | 8 | Octave Down (`MOD_ENCODER_0`), moved off lower row 2 | 54 |
| `scrollX`, horizontal | Track encoder 7 | 77 | 8 | Solo (`X_ENC`), moved off lower row 7; see above | 61 |
| `scrollY`, vertical | Track encoder 8 | 78 | 8 | Select (`Y_ENC`), moved off lower row 8 | 48 |
| `select` | Master encoder | 79 | 8 | Master button (`SELECT_ENC`), unchanged | 28 |
| `tempo` | Tempo encoder (detented) | 14 | 1 | Accent (`TEMPO_ENC`), moved off Metronome so that Metronome can be the metronome | 57 |

Copies (Eric, Q6 = B), so a gold knob can be reached from more of the row:

| Push 2 encoder | CC | Turns | Why |
|---|---|---|---|
| Track encoder 3 | 73 | `mod1`, upper gold knob | Odd encoders upper, even lower, the same as encoders 1 and 2. |
| Track encoder 4 | 74 | `mod0`, lower gold knob | |
| Track encoder 5 | 75 | `mod1`, upper gold knob | |
| Track encoder 6 | 76 | `mod0`, lower gold knob | |
| Swing encoder | 15 | Swing (Shift + tempo), *proposed* in place of a gold-knob copy | See Deviations. |

Encoder pushes stay separate buttons (Eric, Q5 = A): a plain turn never presses. Press-and-turn takes two hands.
The new homes for the four moved pushes have no matching Ableton label except Solo; Octave Up/Down are chosen for
upper/lower, and Select and Accent because they are free and near the pads.

8 steps a detent gives about 26 detents a turn from the smooth encoders' ~210 steps (*Push doc*, "2.9 Encoders");
the tempo encoder's 18 steps a turn are already detents. The gold knobs are continuous on the Deluge
(`ContinuousEncoder`, with its own acceleration, `ContinuousEncoder::scaledOffset()` in `deluge/hid/encoders.cpp`),
so their steps-per-detent is a feel setting, out of scope for now (7t1js4ih).

Holding select (the master button) at boot is the Deluge's factory reset (7t1js4ih status, risks).

### Arrows

| Push 2 | CC | Does | Why |
|---|---|---|---|
| Left, right arrows | 44, 45 | Page the grid | ADR 0004. |
| Page Left, Page Right | 62, 63 | Page the grid too | Eric, Q3 = C. |
| Up arrow | 46 | One `scrollY` detent, one direction | Eric, Q4 = B. Which sign scrolls up is to be checked on hardware (the core's detents are positive clockwise, `EncoderTurn` in `surface_core.h`). |
| Down arrow | 47 | One `scrollY` detent, the other direction | Eric, Q4 = B. |

### Display

Eric, Q1 = B and Q2 = A. Proposed layout of the 960 x 160 display (*Push doc*, "3 Display Interface"):

| Area | Pixels | Shows |
|---|---|---|
| OLED image, 3x | 384 x 144 at (288, 0) | The Deluge's OLED. Moved up from (288, 8) to free the bottom rows. |
| Left margin | x 0-287, y 0-143 | Upper gold knob meter: its 4 indicator levels (`PIC::setGoldKnobIndicator()`, knob 1) |
| Right margin | x 672-959, y 0-143 | Lower gold knob meter (knob 0) |
| Bottom strip | y 144-159, 8 cells of 120 px | The pair name of each lower-row mod button, the lit one highlighted |

16 pixels is enough for one line of small text. If it reads badly, the fallback is a 2x OLED image, which frees far
more room but is smaller to read.

### Outputs without a Push control of their own

| Deluge | Push 2 | Notes |
|---|---|---|
| Gold knob indicators, 4 LEDs a knob | Display meters | Eric, Q2 = A. See Display. |
| OLED | Display, 3x | See Display. `kOledScale` in `surface_mapping.h`. |

### Push 2 controls left unassigned

| Push 2 control | Number | Notes |
|---|---|---|
| Encoder touches | Notes 0-10 | Unused (Q5 = A) |
| Touch strip | Pitch bend, touch note 12 (*Push doc*, "2.10 Touch Strip") | Unused (out of scope in 7t1js4ih) |
| Pedals | CC 64, 69 (*Push doc*, "2.11 Pedals") | Unused |
| Mute, Stop Clip, Duplicate, Convert, Double Loop, Fixed Length, Setup | CC 60, 29, 88, 35, 117, 90, 30 | No Deluge equivalent. Setup is not the limits switch (Q7 = A). |

### Deluge limits

The limits are the firmware's own: voice culling in `cullVoices()` (`deluge/processing/engines/audio_engine.cpp`),
under its `numSamplesLimit`. They stay on by default. Lifting them is a host setting only (Eric, Q7 = A); no Push
control. `numSamplesLimit` is a `constexpr` in `deluge/src`, so a host setting can't move it without a firmware
change. That needs either a runtime setting upstream (an upstream pull request, as ADR 0004 says for engine
features) or another host-side lever; see Follow-up implementation.

## Counts

- Deluge input controls mapped: 128 main pads (64 Push pads, 2 pages) + 16 sidebar pads + 20 front-panel buttons
  + 8 mod buttons + 6 encoder pushes + 6 encoders = **184** (56 Deluge controls besides the main pads).
- Deluge outputs mapped: 144 pad colors, 28 button LEDs (20 today; the spec adds `MOD_0`-`MOD_7` on the lower row),
  the 8 gold knob indicator LEDs as 2 display meters, the OLED.
- Push 2 controls used in the spec: 64 pads, all 11 encoders (8 track, master, tempo, swing) and 58 buttons:
  8 scene-launch, 8 upper-row, 8 lower-row, 4 arrows, Page Left/Right, 20 front-panel, 6 encoder pushes, Metronome,
  Delete (Undo, Solo and the rest are counted in those groups).

## Conflicts

1. **"4 gold knobs".** The Deluge has 2 gold knobs (`kNumModEncoders` 2, `deluge/hid/encoders.h`: `mod0`, `mod1`),
   each with 4 indicator LEDs (`kNumGoldKnobIndicatorLEDs` 4). This doc maps 2 knobs and lists the 8 LEDs apart.
2. **The lower row is taken today.** `kButtons` puts SYNTH, KIT, MIDI and CV on lower-row buttons 3-6 (CC 22-25) and
   the gold-knob, X and Y pushes on 1, 2, 7, 8 (CC 20, 21, 26, 27). Q1 = B moves all eight: SYNTH, KIT, MIDI, CV to
   Add Device, Add Track, Mix, User; the pushes to Octave Up, Octave Down, Solo, Select. The master button (CC 28,
   select push) is not on the lower row and stays.
3. **The mute column lies on its side.** The Deluge's mute column is vertical, beside its row; the upper row is
   horizontal, above the display. Button 1 is the top row (Eric, Q3 = C keeps that order).
4. **Push labels that still mean something else.** New is SAVE (the Push has no Save), Repeat is TRIPLETS, Device is
   AFFECT_ENTIRE, Layout is CROSS_SCREEN_EDIT, Quantize is SYNC_SCALING, Automate is LEARN, Add Device/Add Track/
   Mix/User are SYNTH/KIT/MIDI/CV, Octave Up/Down, Select and Accent are encoder pushes. No Push button has a better
   label for these. Undo as BACK is now a match, not a conflict (BACK is the firmware's undo).
5. **Press-and-turn takes two hands.** A Deluge encoder push is on the knob itself; on the Push it is a separate
   button. Encoder touch can't stand in for it: every turn starts with a touch.
6. **Synthesized chords.** Metronome (SHIFT + TAP_TEMPO), Swing (SHIFT + tempo) and Solo (X_ENC held) make the
   surface press Deluge buttons the player didn't. The firmware then sees Shift or X pressed, and anything it does on
   Shift or X alone (for example sticky Shift, `Buttons::buttonAction()` in `deluge/hid/buttons.cpp`) must not fire.
   The surface must release exactly what it pressed, and not touch a Shift the player is holding.
7. **Pad velocity.** Push pads send velocity (*Push doc*, "2.8 Pads"); the Deluge's PIC link carries none. Eric's
   decision (7t1js4ih, 2026-12-12): left out of the PIC seam, a host hook later. A Deluge player gets the Deluge's
   behavior meanwhile.
8. **Select at boot.** The master button is the select push; holding it at boot is a factory reset.
9. **Doc discrepancy.** The *Push doc*'s Examples table in "2.9 Encoders" gives 0x90 0x47 (note 71) for "leftmost
   track encoder touched"; its figure ([nn0] over CC 71) and `doc/Push2-map.json` give 0, and Appendix A lists only
   "0-10, 12". Encoder touches are unused, so it doesn't matter now.
10. **Deluge limits can't be lifted from the host alone.** See Deluge limits.

## Decisions (Eric 2026-12-12)

Eric's answers to the 7 questions this doc first asked.

| Q | Question | Answer | Why |
|---|---|---|---|
| Q1 | Where do the 8 mod buttons go? | B: the lower row, CC 20-27, with each pair name on the display | Closest to the Deluge, where the mod buttons sit by the gold knobs, and the display can label them. Needs the `kButtons` rework in Conflict 2. |
| Q2 | How are the gold knob indicators shown? | A: meters on the Push display beside the OLED image | Uses the bigger display (ADR 0004); no button changes. |
| Q3 | Mute order; Page Left/Right? | C: keep the code's order (button 1 is the top row), and Page Left/Right page the grid too | Matches scene 1 at the top; two places to page from. |
| Q4 | Up and down arrows? | B: one `scrollY` detent a press | A second way to scroll rows. |
| Q5 | Encoder pushes: buttons or touch? | A: separate buttons | A plain turn never presses. |
| Q6 | Track encoders 3-6 and swing? | B: copies of the gold knobs | Gold knobs from more of the row. See the encoder tables for which copies which, and Deviations for swing. |
| Q7 | Where is the switch that lifts the Deluge limits? | A: a host setting only | Nothing on the Push lifts them by accident. |

Considered with the intuitive rule and kept: a Push-style page where all 8 track encoders show parameters with names
on screen would beat two gold knobs plus copies, but the surface only sees what the Deluge front panel sees (LEDs,
pad colors, the OLED), not the parameters behind the gold knobs. It would need engine access beyond the PIC seam, and
`deluge/src` stays unchanged (ADR 0004). So Q1 = B and Q6 = B stand.

## Deviations from Eric's 7 answers

Proposed changes; each needs Eric.

1. **Swing encoder (Q6).** Eric's answer makes the swing encoder a gold-knob copy. Proposed: the swing encoder edits
   swing, as SHIFT + tempo turns (`PlaybackHandler::tempoEncoderAction()`, `commandEditSwingAmount()`). Its Push
   label then does what it says, which the intuitive rule asks for. Track encoders 3-6 stay copies as he chose.

## Follow-up implementation

Code changes this spec asks for (not made here; docs only). Files under `deluge/tests/unit/surface/` unless named.

1. **`kButtons` rework** (`surface_mapping.cpp`): the lower row CC 20-27 becomes the 8 mod buttons
   (`modButtonX`/`modButtonY` coordinates); SYNTH, KIT, MIDI, CV move to CC 52, 53, 112, 59; the `MOD_ENCODER_1`,
   `MOD_ENCODER_0`, `X_ENC`, `Y_ENC` pushes move to CC 55, 54, 61, 48; `TEMPO_ENC` moves to CC 57. `kLitColors`
   follows (the lower row is RGB; Add Device and the rest are white). Fix the comments at `surface_mapping.cpp` lines
   18 and 45, which say Metronome is next to the tempo encoder (it is under swing).
2. **Mod LEDs**: `pushButtonFor()` learns `MOD_0`-`MOD_7`, so the Deluge's mod LEDs light the lower row.
3. **Page Left/Right** (`surface_mapping.h`, `surface_core.cpp`): CC 62/63 page like CC 44/45, and their LEDs follow
   the window like the arrows'.
4. **Up/down arrows** (`surface_core.cpp`): CC 46/47 each give one `DelugeEncoder::SCROLL_Y` detent, sign checked on
   hardware.
5. **Encoder copies** (`surface_mapping.cpp`, `kEncoders`): CC 73, 75 to `MOD_1`; CC 74, 76 to `MOD_0`; 8 steps a
   detent.
6. **Chords** (`surface_core.cpp`): Metronome sends SHIFT + TAP_TEMPO; Delete sends SAVE only while a main-grid pad is
   held; and, if Eric confirms the deviation, the swing encoder sends tempo detents with SHIFT held. Each
   press and release in order, never releasing a Shift the player holds. Metronome's LED copies TAP_TEMPO's.
7. **Display** (`surface_core.cpp`, `push2_display.cpp`): the OLED at (288, 0); two gold knob meters from
   `SET_GOLD_KNOB_0_INDICATORS`/`SET_GOLD_KNOB_1_INDICATORS` (PIC messages 20, 21, `deluge/drivers/pic/pic.h`); the
   bottom strip of 8 pair names, with the lit mod button highlighted. Pair names as a fixed table.
8. **Deluge limits host setting**: a host config value, off by default, in the host layer (`deluge/tests/unit/firmware`).
   First find what it can change without editing `deluge/src`; if nothing, an upstream pull request for a runtime
   setting, per ADR 0004.
9. **Tests** (`surface_tests.cpp`), one behavior each, as in 7t1js4ih's cycle order: a lower-row press is a mod
   button press; Page Right pages; up arrow is one y detent; encoder 3 turns `mod1`; Metronome sends the chord;
   Delete sends SAVE only while a pad is held.

## What is not decided here

- Encoder feel (acceleration) and pad colors beyond the palette scheme: 7t1js4ih decisions stand.
- The hardware half (Push 2 I/O thread, User mode, the PIC RX queue and TX tap): quut810b's implementation.
