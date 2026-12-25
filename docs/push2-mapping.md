# Push 2 controls: reference inventory

A reference, not the interaction spec. It lists every Deluge control, the Push 2's controls, how the current code
maps one to the other (`deluge/tests/unit/surface/surface_mapping.{h,cpp}` and `surface_core.cpp`, as they are),
the conflicts between them, and Eric's answers to the 7 questions this doc first asked, as recorded inputs. The
Push-native interaction spec (what each control should do) is written separately, by the UX design lane. For Dex
ticket quut810b ("Surface: play the Deluge from the real Push 2"), under the Push 2 surface adapter (7t1js4ih).

Date: 2026-12-12.

> **Superseded decisions.** The interaction spec now exists: docs/push2-ux-spec.md, accepted by Eric on 2026-12-12.
> Its section 12.1 replaces Eric's answers to Q1-Q7 below, and ADR 0004's grid and sidebar rules as this doc quotes
> them (see ADR 0004's amendment of 2026-12-13). This doc stays the reference inventory of Deluge and Push controls
> and of the current code's mapping; for what each control should do, read the spec.

## Rules the current code follows

From ADR 0004 ("A Deluge first, with improvements and adjustments that make sense"):

- Behave like a real Deluge wherever a player would notice. Differ only where the hardware differs, or where a
  change clearly plays better, is additive and never changes what an existing Deluge song does.
- **Half-grid paging.** The Push's 8x8 pads show 8 of the Deluge's 16 main-grid columns; the left and right arrows
  page between the two halves (see GLOSSARY.md, "Half-grid paging").
- **Sidebar.** The audition column goes on the Push's 8 scene-launch buttons, the mute column on the 8 upper-row
  buttons above the display (Eric, 2026-12-12).
- **Deluge limits.** The Deluge's voice and CPU limits are on by default; a host setting lifts them, off by default
  (GLOSSARY.md, "Deluge limits").
- No engine patch changes the firmware's behavior yet: the series' only patch, 0001, adds a header defining
  `DELUQ_PATCH_LEVEL`. The surface link plays the Deluge's PIC chip and encoder pins, so every control below reaches
  the firmware as the same input a real Deluge front panel gives. Where the host layer can't do a job, an engine change
  is now possible as a marked patch in the engine patch series (`deluge/patches/`, ADR 0006); none of the mapping below
  uses one yet.

## Sources

- **Push 2:** Ableton, "Ableton Push 2 MIDI and Display Interface Manual", revision 1.1,
  [github.com/Ableton/push-interface](https://github.com/Ableton/push-interface),
  `doc/AbletonPush2MIDIDisplayInterface.asc`. Cited below as *Push doc* with its section names: "2.3 MIDI Mapping"
  (the figure `doc/MidiMapping.png`), "2.6 LEDs" (with "2.6.5 Default Color Palettes"), "2.7 Buttons", "2.8 Pads",
  "2.9 Encoders", "2.10 Touch Strip", "2.11 Pedals", "3 Display Interface" and "Appendix A: MIDI Implementation
  Chart". The section numbers are the ones AsciiDoc generates (the file is `:numbered:`). Section 2.7 refers to the
  figure for button numbers; every CC number below was checked against the figure, Appendix A and the repo's
  `doc/Push2-map.json`, and all three agree.
- **Deluge:** the firmware in this repo, `deluge/src` (nightly DelugeFirmware `main`, see `UPSTREAM`, plus the
  engine patch series in `deluge/patches/`, ADR 0006, which changes none of the code cited here). Paths below are
  relative to `deluge/src`.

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

## Current mapping (the code as it is)

### Main pads (half-grid paging)

| Deluge | Push 2 | Notes |
|---|---|---|
| Main pad (x, y), x 0-7, while the left half shows | Pad note 36 + 8y + x | Push row 0 (bottom) is Deluge y 0 (*Push doc*, "2.8 Pads"). |
| Main pad (x, y), x 8-15, while the right half shows | Pad note 36 + 8y + (x - 8) | |
| 8 columns earlier | Left arrow, CC 44 | `kWindowLeftCC` in `surface_mapping.h`. From the left half: the scroll command's screen earlier, its right half shown. |
| 8 columns later | Right arrow, CC 45 | `kWindowRightCC`. From the right half: the scroll command's screen later, its left half shown. |
| Where there is more grid | Left/right arrow LEDs: dim (white palette 16) where there is more that way, the next screen included | `surface_core.cpp` repaints all 64 pads from the front panel's mirror on each move. |
| Pad color (x, y) | Pad LED, Note On with a palette index (*Push doc*, "2.6.1 Setting LED Colors") | Only the visible half is sent. Colors go through a reprogrammed palette (entries 1-63, `delugeEntryColor()`, `paletteIndex()`). |

A press held across a page change is released on the pad it was pressed on, not the pad now under the finger
(fixed in 7t1js4ih). Within the Deluge's screen the arrows only choose which 8 of its 16 columns are on the Push;
past its edge they scroll it a screen through the scroll command (`scroll_command.h`, 00a6diln), one continuous
motion: 1-8, 9-16, 17-24 (docs/push2-ux-spec.md 7.1). That is the view's own X encoder detent, in the clip views, the
automation editor on a clip, Session's rows layout and the Arranger; elsewhere (the Arranger's automation, Session's
grid, menus) the window stops at the screen's edge. Held, an
arrow moves on by itself, 0.4 s after the press and then every 0.15 s. The x encoder still moves through time, exactly
as on a Deluge.

### Page Left and Page Right (moving through time)

| Deluge | Push 2 | Notes |
|---|---|---|
| One bar earlier | Page Left, CC 62 | `kPageLeftCC` in `surface_mapping.h`. |
| One bar later | Page Right, CC 63 | `kPageRightCC`. |

A press is the scroll command's bar (`command_path::ScrollBy`, `scroll_command_engine.cpp`, 00a6diln): one bar at any zoom,
or one column where a column is longer than a bar, in the clip views, a clip's automation editor, Session's rows layout
and the Arranger. A bar is the clip's time signature's (3/4: 288 ticks); where the grid lays a time signature out a bar
a page (`BarPageLayout`), a press goes to the next bar's page, or the next page where a page holds several bars, as the
X encoder does. From a position between bar lines (after an arrow's screen, zoomed in) a press goes to the next bar
line. It stops where the X encoder's scrolling does. The release does nothing, and the window stays where it is.

What is pressed after a Page or an arrow's screen waits on the Push side until the firmware has taken the scroll
(within one of its polls, or after the last scroll's animation), so a pad pressed just after Page is the pad's own
press, not a held pad turning Page into a velocity edit. A scroll the firmware doesn't take within 0.5 s (a song
loading) is given up, and what waits behind it goes on. A screen the firmware doesn't scroll (the clip's end, Shift on)
puts the window back where the arrow found it.

- With something held, it is one X encoder detent, as a turn of it is (Eric, 2026-12-17): a step held changes its
  velocity (the first press shows it, the next changes it), an audition pad held its row's length, the X encoder's
  push held zooms.
- Session in grid layout, keyboard view and menus: one X encoder detent, whatever the view does with it, as in stage 1.
- With the firmware's Shift on, held or sticky: nothing, because Shift + X turn changes the clip's length. The
  firmware's own shift state decides (`Buttons::isShiftButtonPressed()`), not the SHIFT LED.

Their LEDs are dim (white palette 16) where a bar that way is there, as the firmware publishes it, and dark otherwise:
also where a press is an X encoder detent.

### The Mix page's keys and encoders

The engine is asked for these with a command (ADR 0011); the Deluge's own button or knob there isn't pressed or turned.

| Engine | Push 2 | Notes |
|---|---|---|
| A track selected (Mix page) | Lower-row buttons CC 20-27 | `command.h` (`SelectTrack`), `mix_command_engine.cpp`. |
| A track muted or soloed (Mix page) | Mute (CC 60) or Solo (61) held, and a lower-row button | `command.h` (`SwitchTrack`), `mix_command_engine.cpp`. |
| Tracks' volumes and pans (Mix page; upper-row CC 102 and 103 choose) | Track encoders CC 71-78 | `command.h` (`TurnParam`), `mix_command.h`. |

### The load question's keys

While the engine asks before loading a song over work that isn't saved (`load_question.h`; docs/ux/push-everyday.md
section 5), the Push is the question's, and nothing else is played on the Deluge.

| Engine | Push 2 | Notes |
|---|---|---|
| SAVE, THEN LOAD | Lower-row CC 20 or 21 | `command.h` (`AnswerLoad`), `load_question.cpp`. |
| LOAD ANYWAY | Lower-row CC 23 or 24 | |
| CANCEL | Lower-row CC 26 or 27, or Undo (CC 119) | CC 22 and 25 are dark and do nothing. |
| The choice Master is at | Master's button (CC 28), from 0.4 s after the question opens | Master's encoder (CC 79) moves it, once the finger has lifted (note 8) or rested for 0.3 s. |

### Touch strip (rows and pitch bend)

| Deluge | Push 2 | Notes |
|---|---|---|
| `scrollY` detents (outside Note view) | Touch strip: touch note 12, position as pitch bend (0xE0) | `touch_strip.h`, 0vla6e1z. |
| The instrument's pitch bend (Note view) | The same | `command.h` (`Bend`), `touch_strip_engine.cpp`. |

The strip sends note 12 (velocity 127 touched, 0 released) and its position as 14-bit pitch bend, 0 at the bottom to
16320 at the top, only the top 8 bits used (*Push doc*, "2.10 Touch Strip"). Outside Note view a swipe, counted from
where the finger lands, is one Y encoder detent an eighth of the strip (2048), up for up, as track encoder 8 turned
clockwise; the knob stays for single rows. A swipe asks for no more rows than the firmware says the view has that way
(`InstrumentClipView::scrollVertical_limit()` refuses a turn past the edge whole), and comes back at once from the edge.
In Note view the position bends the instrument of the clip that is up as a MIDI keyboard's pitch wheel on its channel
does: `MelodicInstrument::processParamFromInputMIDIChannel(CC_NUMBER_PITCH_BEND, ...)` (X_PITCH_BEND in its expression
parameters, which the voices scale by the sound's main bend range, recorded when recording), or every drum of a kit at
the main range's level (`Kit::receivedPitchBendForDrum()`, `MIDIMatchType::CHANNEL`). The center goes to the instrument
that was bent, even if another clip is up by then, and a clean stop with the bend held centers it too. Not
`polyphonicExpressionEventPossiblyToRecord()`: the voices scale its per-finger value by the MPE bend range, 48
semitones by default (`model/voice/voice.cpp`). Letting go sends the center. A change of view with the finger down ends
the swipe or bend (a held bend is centered); the finger counts again once lifted and put down.

Its mode is set by Set Touch Strip Configuration (`F0 00 21 1D 01 01 17 <flags> F7`): in Note view `68`, the default
(the Push 2 lights a point and returns it to the center: its own bend display); elsewhere `03` (the host lights the
LEDs, by sysex), and Set Touch Strip LEDs (`F0 00 21 1D 01 01 19` + 16 bytes, two LEDs a byte, `F7`) lights one LED of
31, full white (7), where the clip view stands among its rows: LED round(30 x below / (below + above)), the rows the
view can still scroll down and up, which the firmware publishes. Other views: all dark. At a clean stop the mode is put
back to `68`.

### Sidebar

| Deluge | Push 2 | Notes |
|---|---|---|
| Audition column, x 17, row y | Scene-launch button CC 36 + y (CC 36 bottom, "scene 8"; CC 43 top, "scene 1") | *Push doc*, Appendix A. Same row as the pads beside it. |
| Mute column, x 16, row y | Upper-row button CC 109 - y (button 1, CC 102, is the top row y 7; button 8, CC 109, is the bottom row y 0) | *Push doc*, Appendix A: "track 1 button above display" is CC 102. The column is laid on its side; see Conflicts. |
| Note view (the keyboard screen) | Repeat CC 56 turns note repeat on and off, instead of TRIPLETS. While it is on, the scene buttons are its rates, from the top (CC 43): 1/4, 1/4t, 1/8, 1/8t, 1/16, 1/16t, 1/32, 1/32t, the current one white and the others dim, instead of the audition column. | `note_repeat_page.h`; [push2-ux-spec.md](push2-ux-spec.md) 7.4. |
| Sidebar LED colors | Scene and upper-row buttons are RGB (*Push doc*, "2.3 MIDI Mapping" figure) | Done: `PIC::setColourForTwoColumns()` colors for x 16-17 are kept in the front panel's mirror (`front_panel.cpp`), sent by `surface_core.cpp`'s `sidebarColorMessage()`, and `Core::start()` sends all 16 again. The 7t1js4ih status note "not stored yet" is out of date. <!-- spelling: ok, a firmware identifier --> |

### Front-panel buttons (20)

Deluge names from `enum KnownButtons` (`deluge/hid/button.h`), coordinates from `definitions_cxx.hpp`. Push names
and CCs from the *Push doc* figure and Appendix A. All 20 are in `kButtons` in `surface_mapping.cpp`.

| Deluge button | (x, y) | Push 2 button | CC | Push LED | Label match |
|---|---|---|---|---|---|
| PLAY | 8, 3 | Play | 85 | RGB, lit green (126) | same |
| RECORD | 8, 2 | Record | 86 | RGB, lit red (127) | same |
| SHIFT | 8, 0 | Shift | 49 | white | same |
| TRIPLETS | 8, 1 | Repeat (not in Note view: note repeat) | 56 | white | differs |
| SESSION_VIEW (song) | 3, 1 | Session | 51 | white | close |
| CLIP_VIEW | 3, 2 | Clip | 113 | white | same |
| KEYBOARD | 3, 3 | Note | 50 | white | close |
| AFFECT_ENTIRE | 3, 0 | Shift + Device (Device alone is the host's Device page, docs/ux/push-device-page.md) | 110 | white | differs |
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
| SYNC_SCALING | 7, 2 | (none since 2026-12-25; a clip view key to come, push2-ux-spec 5.4) | | | |
| TAP_TEMPO | 7, 3 | Tap Tempo | 3 | white | same |

Each Deluge LED shows on the same Push button: `litValue()` in `surface_mapping.cpp` (palette entries 122, 126, 127
are kept stock, *Push doc* "2.6.5 Default Color Palettes"). The Deluge's blinking LEDs (`indicator_leds::blinkLed()`)
arrive as on/off messages and blink the same way.

### Mod buttons (8)

Not mapped in `surface_mapping.cpp`: `kButtons` has no entry at the 8 mod buttons' coordinates (`modButtonX`/
`modButtonY`, `deluge/util/functions.cpp`), and `pushButtonFor()` has no `MOD_0`-`MOD_7` LEDs. Eric's answer to Q1
puts them on the lower row; see [Decisions](#decisions-eric-2026-12-12).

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
| Gold knob indicators, 4 LEDs a knob | None in the code | The Push has no LED rings. Eric's Q2 answer: meters on the display. |
| OLED | Display, 3x scale at (288, 8) in 960 x 160 | `kOledScale` in `surface_mapping.h`; *Push doc*, "3 Display Interface". |

### Push 2 controls the code leaves unassigned

| Push 2 control | Number |
|---|---|
| Up and down arrows | CC 46, 47 |
| Track encoders 3-6 | CC 73-76 |
| Swing encoder | CC 15 |
| Encoder touches | Notes 0-10 |
| Pedals | CC 64, 69 (*Push doc*, "2.11 Pedals") |
| Mute, Solo, Stop Clip, Convert, Double Loop, Duplicate, Fixed Length, Delete | CC 60, 61, 29, 35, 117, 88, 90, 118 |
| Select, Setup, User, Add Device, Add Track, Mix, Accent, Octave Up, Octave Down | CC 48, 30, 59, 52, 53, 112, 57, 55, 54 |

### Deluge limits

The limits are the firmware's own: voice culling in `cullVoices()` (`deluge/processing/engines/audio_engine.cpp`)
under its `numSamplesLimit`, a `constexpr` in `deluge/src`. They stay on by default. Eric's Q7 answer: lifting them
is a host setting only. A host setting can't move a `constexpr` without a firmware change. That change is now possible
as an engine patch that turns the limit into a runtime setting (ADR 0006), generic enough to also propose upstream.

## Counts

- Deluge input controls: 128 main pads + 16 sidebar pads + 20 front-panel buttons + 8 mod buttons + 6 encoder
  pushes + 6 encoders = **184** (56 besides the main pads). The code maps all but the 8 mod buttons: **176**.
- Deluge outputs mapped by the code: 144 pad colors, 20 button LEDs, the OLED. Not mapped: the 8 mod LEDs and the 8
  gold knob indicator LEDs.
- Push 2 controls the code uses: 64 pads, 6 encoders and 46 buttons: 8 scene-launch, 8 upper-row, 8 lower-row,
  2 arrows, 2 page buttons, the 16 front-panel buttons not on the lower row, master, metronome.

## Conflicts

1. **"4 gold knobs".** The Deluge has 2 gold knobs (`kNumModEncoders` 2, `deluge/hid/encoders.h`: `mod0`, `mod1`),
   each with 4 indicator LEDs (`kNumGoldKnobIndicatorLEDs` 4). This doc maps 2 knobs and lists the 8 LEDs apart.
2. **Mod buttons are unmapped.** `surface_mapping.cpp` has no place for the Deluge's 8 mod buttons, which choose
   what the gold knobs control. Without them the gold knobs reach only the mode the song starts in.
3. **The mute column lies on its side.** The Deluge's mute column is vertical, beside its row; the upper row is
   horizontal, above the display. Button 1 is the top row, so reading left to right is reading top to bottom. This
   follows Eric's decision.
4. **Push labels that mean something else.** See [Input for the UX spec](#input-for-the-ux-spec).
5. **Press-and-turn takes two hands.** A Deluge encoder push is on the knob itself; on the Push it is a separate
   button (lower row, master, metronome). Encoder touch can't stand in for it: every turn starts with a touch.
6. **Gold knob indicators have nowhere to go.** The Push has no LED rings.
7. **Pad velocity.** Push pads send velocity (*Push doc*, "2.8 Pads"); the Deluge's PIC link carries none. Eric's
   decision (7t1js4ih, 2026-12-12): left out of the PIC seam, a host hook later. A Deluge player gets the Deluge's
   behavior meanwhile.
8. **Select at boot.** The master button is the select push; holding it at boot is a factory reset.
9. **Doc discrepancy.** The *Push doc*'s Examples table in "2.9 Encoders" gives 0x90 0x47 (note 71) for "leftmost
   track encoder touched"; its figure ([nn0] over CC 71) and `doc/Push2-map.json` give 0, and Appendix A lists only
   "0-10, 12". Matters only if touches are used.

## Decisions (Eric 2026-12-12)

Eric's answers to the 7 questions this doc first asked, recorded as inputs for the UX spec.

> **Superseded.** docs/push2-ux-spec.md, section 12.1, replaces every answer in this table (Eric, 2026-12-12). The
> table and the notes under it are kept as the record of what the spec started from.

| Q | Question | Answer |
|---|---|---|
| Q1 | Where do the 8 mod buttons go? | B: the lower row, CC 20-27, with each pair name on the display |
| Q2 | How are the gold knob indicators shown? | A: meters on the Push display beside the OLED image |
| Q3 | Mute column order; Page Left/Right? | C: keep the code's order (upper button 1 is the top row), and Page Left/Right page the grid too |
| Q4 | Up and down arrows? | B: one y-encoder detent a press |
| Q5 | Encoder pushes: buttons or touch? | A: separate buttons |
| Q6 | Track encoders 3-6 and swing? | B: copies of the gold knobs |
| Q7 | Where is the switch that lifts the Deluge limits? | A: a host setting only |

- **Q1 collides with the code.** The lower row now carries SYNTH, KIT, MIDI, CV (CC 22-25) and the upper gold,
  lower gold, X and Y pushes (CC 20, 21, 26, 27). All eight need new homes.
- **Q6.** 5 encoders over 2 knobs don't split evenly, and the swing encoder's own label suggests swing, which the
  Deluge edits with Shift + tempo (see below).

## Input for the UX spec

- **Principle (Eric, 2026-12-12 20:49):** "If there are more intuitive ways of mapping Deluge controls to the Push
  2, we should do that." A Push-native, intuitive mapping beats a literal 1:1 copy of the Deluge's layout.
- **Soft keys (Eric, 2026-12-12 20:54):** "The push2's screen and buttons below open options." The display and the
  lower (and upper) button rows act as soft keys whose labels change with the view and open options, menus and
  parameter pages; Q1's mod-pair select is one use of them.
- **Push labels that mean something else in the current code:** New is SAVE, Undo is BACK, Repeat is TRIPLETS,
  Shift + Device is AFFECT_ENTIRE, Layout is CROSS_SCREEN_EDIT, Automate is LEARN, lower-row
  buttons 3-6 are SYNTH, KIT, MIDI, CV, and Metronome is the tempo encoder's push.
- **Deluge functions that match a Push label** (firmware, as upstream has them):
  - Undo/redo is BACK and Shift + BACK (`View::buttonAction()`, `deluge/gui/views/view.cpp`), so Undo is a match.
  - Metronome on/off is Shift + TAP_TEMPO (`View::buttonAction()`, calling `PlaybackHandler::toggleMetronomeStatus()`,
    `deluge/playback/playback_handler.cpp`). The TAP_TEMPO LED shows it (`PlaybackHandler::setLedStates()`).
  - Swing is Shift + a tempo turn (`PlaybackHandler::tempoEncoderAction()`, `commandEditSwingAmount()`).
  - Delete is SAVE while a clip or note row is held (`InstrumentClipView::buttonAction()`,
    `SessionView::buttonAction()`); SAVE with an audition pad held saves a kit row instead.
  - Solo, in the grid layout, is a clip pad pressed while the X encoder is held
    (`SessionView::gridHandlePadsLaunchToggleArming()`, `deluge/gui/views/session_view.cpp`).
  - The Deluge has no Mute or Duplicate button: mute is the sidebar column, and cloning is done with pads.
- **A full parameter page on the 8 track encoders** would need the parameters behind the gold knobs. The surface sees
  only what the front panel sees (LEDs, pad colors, the OLED), so it needs an engine patch (ADR 0006): a seam that
  lets the host give each encoder a parameter of its own.

## Start and stop

Dex 59jyduv9. Each command with a reply waits for the reply before the next goes (*Push doc* "General Command Format":
"Otherwise, pending replies might be dropped"), or for 300 ms at most: Set MIDI Mode to User, then the identity
request, then the palette reads one entry at a time. A palette entry whose reply doesn't come is asked for again, up
to 3 times, then the read is given up and the palette left as it is.

- **Start:** User mode, the identity request, then every pad (notes 36-99) and every button with an LED (the 65
  buttons in `doc/Push2-map.json`) black, so nothing an earlier run or Ableton lit stays lit, then what the firmware
  shows: the window's pads, the sidebar, the lit LEDs and the window arrows, and the touch strip's mode for the view
  (`Core::start()`).
- **Stop:** the palette's factory colors put back, the palette reapplied, the touch strip's default mode put back
  (`F0 00 21 1D 01 01 17 68 F7`), every pad and button LED black, then Set MIDI
  Mode to Live (`F0 00 21 1D 01 01 0A 00 F7`), last, all within 700 ms: out of the port's buffer to the driver, whose transfers under way the port waits for as it
  closes.
  SIGTERM (`systemctl stop` or `restart`, the run scripts' board
  pause), SIGINT and SIGHUP run this same stop (`host_stop.h`).
- **The factory colors** (`PushPalette`, `push_palette.h`; Dex 1ju3sf73): the doc lists only some stock entries and has no
  reset command, and palette edits are RAM only (7t1js4ih), so they are learned from a Push 2 that has been power-cycled
  and kept in a file (`DELUQ_PUSH_PALETTE`; `push_palette_file.h`). Each port opened is read afresh. A read is taken for
  the factory colors only if none of its 63 entries holds its Deluge color; the first one is kept for good. With
  them known, every clean stop puts them back, whatever the read found and however far it got. Without, the stop puts
  back what was read if some of it was the Push 2's own, and the run logs one line.

## Not covered here

- The interaction spec: the UX design lane writes it.
- Encoder feel (acceleration) and pad colors beyond the palette scheme: 7t1js4ih decisions stand.
- The hardware half (Push 2 I/O thread, User mode, the PIC RX queue and TX tap): quut810b's implementation.
