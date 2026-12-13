# Push 2 input mapping

Every Deluge control, and the Push 2 control that stands for it. Spec for Dex ticket quut810b ("Surface: play the
Deluge from the real Push 2"), under its parent, the Push 2 surface adapter (Dex ticket 7t1js4ih). Docs only: the
code that does this today is `deluge/tests/unit/surface/surface_mapping.{h,cpp}` (the mapping tables) and
`surface_core.cpp` (the window and the PIC bytes). Where this doc and that code differ, the difference is listed
under [Conflicts](#conflicts) or [Open questions](#open-questions-for-eric).

Date: 2026-12-12. Status: draft for Eric's review.

## Rules this follows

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
| Which half shows | Left/right arrow LEDs: the lit arrow points to the hidden half | `surface_core.cpp` repaints all 64 pads from the remembered colors on each page. |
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
and CCs from the *Push doc* figure and Appendix A. All 20 are in `kButtons` in `surface_mapping.cpp` today.

| Deluge button | (x, y) | Push 2 button | CC | Push LED | Label match |
|---|---|---|---|---|---|
| PLAY | 8, 3 | Play | 85 | RGB, lit green (126) | same |
| RECORD | 8, 2 | Record | 86 | RGB, lit red (127) | same |
| SHIFT | 8, 0 | Shift | 49 | white | same |
| TRIPLETS | 8, 1 | Repeat | 56 | white | differs |
| SESSION_VIEW (song) | 3, 1 | Session | 51 | white | close |
| CLIP_VIEW | 3, 2 | Clip | 113 | white | same |
| KEYBOARD | 3, 3 | Note | 50 | white | close |
| AFFECT_ENTIRE | 3, 0 | Device | 110 | white | differs |
| SYNTH | 5, 0 | Lower-row button 3 | 22 | RGB, white (122) | differs; display can label it |
| KIT | 5, 1 | Lower-row button 4 | 23 | RGB, white (122) | differs; display can label it |
| MIDI | 5, 2 | Lower-row button 5 | 24 | RGB, white (122) | differs; display can label it |
| CV | 5, 3 | Lower-row button 6 | 25 | RGB, white (122) | differs; display can label it |
| SCALE_MODE | 6, 0 | Scale | 58 | white | same |
| LOAD | 6, 1 | Browse | 111 | white | close |
| CROSS_SCREEN_EDIT | 6, 2 | Layout | 31 | white | differs |
| SAVE | 6, 3 | New | 87 | white | differs |
| LEARN | 7, 0 | Automate | 89 | RGB, white (122) | differs |
| BACK | 7, 1 | Undo | 119 | white | close (the Deluge's back is also its undo) |
| SYNC_SCALING | 7, 2 | Quantize | 116 | white | differs |
| TAP_TEMPO | 7, 3 | Tap Tempo | 3 | white | same |

Each Deluge LED shows on the same Push button: `litValue()` in `surface_mapping.cpp` (palette entries 122, 126, 127
are kept stock, *Push doc* "2.6.5 Default Color Palettes"). The Deluge's blinking LEDs (`indicator_leds::blinkLed()`)
arrive as on/off messages and blink the same way.

### Mod buttons (8)

Not mapped in `surface_mapping.cpp` today; see Conflicts and question Q1. The recommended layout:

| Deluge mod button (index, `modButtonX`/`modButtonY`) | LED | Push 2 button (Q1 recommended) | CC |
|---|---|---|---|
| 0 (1, 0) | `MOD_0` | Mute | 60 |
| 1 (1, 1) | `MOD_1` | Solo | 61 |
| 2 (1, 2) | `MOD_2` | Stop Clip | 29 |
| 3 (1, 3) | `MOD_3` | Convert | 35 |
| 4 (2, 0) | `MOD_4` | Double Loop | 117 |
| 5 (2, 1) | `MOD_5` | Duplicate | 88 |
| 6 (2, 2) | `MOD_6` | Fixed Length | 90 |
| 7 (2, 3) | `MOD_7` | Delete | 118 |

All eight are free today. Mute, Solo and Stop Clip have RGB LEDs, the rest white (*Push doc* figure).

### Encoders (6) and their pushes (6)

| Deluge encoder (`deluge/hid/encoders.h`) | Push 2 encoder | CC | Steps per Deluge detent | Push for the encoder's switch | CC |
|---|---|---|---|---|---|
| `mod1`, upper gold knob | Track encoder 1 | 71 | 8 | Lower-row button 1 (`MOD_ENCODER_1`) | 20 |
| `mod0`, lower gold knob | Track encoder 2 | 72 | 8 | Lower-row button 2 (`MOD_ENCODER_0`) | 21 |
| `scrollX`, horizontal | Track encoder 7 | 77 | 8 | Lower-row button 7 (`X_ENC`) | 26 |
| `scrollY`, vertical | Track encoder 8 | 78 | 8 | Lower-row button 8 (`Y_ENC`) | 27 |
| `select` | Master encoder | 79 | 8 | Master button (`SELECT_ENC`) | 28 |
| `tempo` | Tempo encoder (detented) | 14 | 1 | Metronome button (`TEMPO_ENC`; it sits under the swing encoder, CC 15, not the tempo encoder, which has Tap Tempo under it) | 9 |

8 steps a detent gives about 26 detents a turn from the smooth encoders' ~210 steps (*Push doc*, "2.9 Encoders");
the tempo encoder's 18 steps a turn are already detents. The gold knobs are continuous on the Deluge
(`ContinuousEncoder`, with its own acceleration, `ContinuousEncoder::scaledOffset()` in `deluge/hid/encoders.cpp`),
so their steps-per-detent is a feel setting, out of scope for now (7t1js4ih).

Holding select (here, the master button) at boot is the Deluge's factory reset (7t1js4ih status, risks).

### Outputs without a Push control of their own

| Deluge | Push 2 | Notes |
|---|---|---|
| Gold knob indicators, 4 LEDs a knob | None yet | The Push has no LED rings. See question Q2. |
| OLED | Display, 3x scale at (288, 8) in 960 x 160 | `kOledScale` in `surface_mapping.h`; *Push doc*, "3 Display Interface". |

### Push 2 controls left unassigned

| Push 2 control | Number | Proposed |
|---|---|---|
| Up and down arrows | CC 46, 47 | Reserved (7t1js4ih); see Q4 |
| Page Left, Page Right | CC 62, 63 | Unassigned; see Q3 |
| Track encoders 3-6 | CC 73-76 | Unassigned; see Q6 |
| Swing encoder | CC 15 | Unassigned; see Q6 |
| Encoder touches | Notes 0-10 | Unused (see Q5) |
| Touch strip | Pitch bend, touch note 12 (*Push doc*, "2.10 Touch Strip") | Unused (out of scope in 7t1js4ih) |
| Pedals | CC 64, 69 (*Push doc*, "2.11 Pedals") | Unused |
| Select, Setup, User, Add Device, Add Track, Mix, Accent, Octave Up, Octave Down | CC 48, 30, 59, 52, 53, 112, 57, 55, 54 | Unassigned. Setup is proposed for the Deluge limits switch only if Eric picks Q7 option B. |

### Deluge limits

The limits are the firmware's own: voice culling in `cullVoices()` (`deluge/processing/engines/audio_engine.cpp`)
under its `numSamplesLimit`. They stay on by default. The switch that lifts them is a host setting, not a Deluge
control, so it needs no Push control unless Eric wants one (Q7).

## Counts

- Deluge input controls mapped: 128 main pads (64 Push pads, 2 pages) + 16 sidebar pads + 20 front-panel buttons
  + 8 mod buttons + 6 encoder pushes + 6 encoders = **184** (56 Deluge controls besides the main pads).
- Deluge outputs mapped: 144 pad colors, 20 button LEDs today (28 with Q1's recommendation, which adds `MOD_0`-`MOD_7`),
  the OLED. Not mapped yet: the 8 gold knob indicator LEDs
  (Q2).
- Push 2 controls used (with Q1's recommendation): 64 pads, 6 encoders and 52 buttons: 8 scene-launch, 8 upper-row,
  8 lower-row, 2 arrows, the 16 front-panel buttons not on the lower row, master, metronome and 8 for the mod
  buttons.

## Conflicts

1. **"4 gold knobs".** The Deluge has 2 gold knobs (`kNumModEncoders` 2, `deluge/hid/encoders.h`: `mod0`, `mod1`),
   each with 4 indicator LEDs (`kNumGoldKnobIndicatorLEDs` 4). This doc maps 2 knobs and lists the 8 LEDs apart.
2. **Mod buttons are unmapped.** `surface_mapping.cpp` has no place for the Deluge's 8 mod buttons, which choose
   what the gold knobs control. Without them the gold knobs reach only the mode the song starts in. Q1.
3. **The mute column lies on its side.** The Deluge's mute column is vertical, beside its row; the upper row is
   horizontal, above the display. Button 1 is the top row, so reading left to right is reading top to bottom. This
   follows Eric's decision; the orientation inside it is Q3.
4. **Push labels that mean something else.** New is SAVE, Undo is BACK, Repeat is TRIPLETS, Device is AFFECT_ENTIRE,
   Layout is CROSS_SCREEN_EDIT, Quantize is SYNC_SCALING, Automate is LEARN; with Q1, Mute, Solo, Stop Clip and the
   rest are mod buttons. Push's Mute (CC 60) as a mod button sits beside a mute column on the upper row, which may
   confuse. The display can label the lower-row buttons; the rest have printed Ableton labels.
5. **Press-and-turn takes two hands.** A Deluge encoder push is on the knob itself; on the Push it is a separate
   button (lower row, master, metronome). Encoder touch can't stand in for it: every turn starts with a touch (Q5).
6. **Gold knob indicators have nowhere to go.** The Push has no LED rings (Q2).
7. **Pad velocity.** Push pads send velocity (*Push doc*, "2.8 Pads"); the Deluge's PIC link carries none. Eric's
   decision (7t1js4ih, 2026-12-12): left out of the PIC seam, a host hook later. A Deluge player gets the Deluge's
   behavior meanwhile.
8. **Select at boot.** The master button is the select push; holding it at boot is a factory reset.
9. **Doc discrepancy.** The *Push doc*'s Examples table in "2.9 Encoders" gives 0x90 0x47 (note 71) for "leftmost
   track encoder touched"; its figure ([nn0] over CC 71) and `doc/Push2-map.json` give 0, and Appendix A lists only
   "0-10, 12". Matters only if touches are used (Q5).

## Open questions for Eric

Each lists the recommended option first.

**Q1. Where do the Deluge's 8 mod buttons go?**

- A. (Recommended) Eight free buttons on the Push's left side: Mute 60, Solo 61, Stop Clip 29, Convert 35 for mod
  0-3, Double Loop 117, Duplicate 88, Fixed Length 90, Delete 118 for mod 4-7. Every current mapping stays; each mod
  button gets its own button and LED. The printed labels don't match, and the 2 x 4 layout is not kept.
- B. The 8 lower-row buttons (CC 20-27), with the display labeling each one, as two groups of 4 like the Deluge.
  Closest to the Deluge's look, but SYNTH, KIT, MIDI, CV and the four encoder pushes now on that row must move to
  other buttons (a rework of `kButtons`).
- C. Shift plus lower-row button 1-8. No new buttons, but Shift plus a mod button is already a Deluge shortcut, so
  this collides with the firmware's own Shift combinations.

**Q2. How are the gold knob indicators (4 LEDs a knob) shown?**

- A. (Recommended) Drawn on the Push display, as two 4-segment meters in the free space beside the OLED image
  (288 px each side). Uses the bigger display, which ADR 0004 allows; no button changes.
- B. As the brightness of the lower-row buttons under the two gold-knob encoders. No display work, but 4 levels on
  one LED are hard to read.
- C. Not shown. The OLED often shows the value anyway; the Deluge's quick-glance meter is lost.

**Q3. Mute column order on the upper row, and Page Left/Right?**

- A. (Recommended) Keep the code: upper button 1 (left) is the top row, matching scene 1 at the top; Page Left/Right
  stay unassigned.
- B. Reverse it: button 1 is the bottom row (y 0), matching the firmware's own y order.
- C. Keep A, and make Page Left/Right page the grid too, as a second pair beside the arrows.

**Q4. What do the up and down arrows do?**

- A. (Recommended) Nothing; their LEDs stay off. The Deluge's vertical moves stay on its y encoder (track encoder 8).
- B. One y-encoder detent each, a second way to scroll rows.

**Q5. Encoder pushes: separate buttons or touch?**

- A. (Recommended) Separate buttons, as now (lower row 1, 2, 7, 8; master; metronome). Press-and-turn takes two
  hands; a plain turn never presses.
- B. Encoder touch is the push. One hand, like a Deluge, but every turn begins with a touch, so every turn is a
  press-and-turn, which changes what a plain turn does.

**Q6. Track encoders 3-6 and the swing encoder?**

- A. (Recommended) Leave them unassigned. The Deluge has no more encoders, and anything they did would be a new
  control.
- B. Copies of the gold knobs (3 = upper, 4 = lower), so the gold knobs are reachable from both hands. Additive, but
  two encoders for one knob.

**Q7. Where is the switch that lifts the Deluge limits?**

- A. (Recommended) A host setting only (a config value read at start on the UNO Q), off by default. Nothing on the
  Push can lift them by accident.
- B. Also the Push's Setup button (CC 30), with the display showing "limits off" while lifted. Reachable while
  playing, but a song can then behave unlike a Deluge mid-session.
- C. A build flag. Needs a rebuild to change.

## What is not decided here

- Encoder feel (acceleration) and pad colors beyond the palette scheme: 7t1js4ih decisions stand.
- The hardware half (Push 2 I/O thread, User mode, the PIC RX queue and TX tap): quut810b's implementation.
