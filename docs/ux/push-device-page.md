# The Push's Device page: eight live controls of a hosted synth

The build design for the page that opens with **Device**: the eight live controls of the synth on the selected track,
one under each encoder above the display, for the two synths DeluQ hosts, FM1-8P and the 303. It is the sister of
[the Mix page](push-mix-page.md) and takes its grid, font, colors, status readouts and lower row from there. The controls
themselves exist in the engine already (`deluge/hosted/hosted_engine.h`, engine patch 0020). **Nothing here is built, and
nothing has been tried on a real Push 2.**

![All cases at 2x](push-device-page/contact-sheet-2x.png)

The pictures are made by [push_device_page.py](push_device_page.py) (standard library only) with the Mix page's drawing
code, the factory presets on the card and the engines' own curves, so a value in a picture is what the engine says. If
this text and a picture disagree, this text is right. `push_device_page_test.py` checks the rules.

## 1. The screen

960 x 160, 8 columns of 120. Column i starts at X = 120i, under encoder i. One pixel is about 0.25 mm.

| Band (y) | Mix page | Device page |
|---|---|---|
| 0-19 | VOLUME and PAN keys, song, readouts, transport | What is being turned: track number, synth, preset. From x 346 on, the Mix page's readouts and transport, unchanged |
| 20-43 | Track number and volume | The control's name |
| 44-47 | A color bar for each track | One unbroken color bar: all eight columns are one track |
| 48-139 | Meter, peak, fader mark, MUTE, SOLO | The value, its bar, AUTO |
| 140-159 | Track names | The same |

![FM1-8P, SOUNDTRACK as the preset has it](push-device-page/fm18p.png)

## 2. Exact layout

Positions are x, y, width, height in pixels. Text positions are the top left of the first glyph. Draw in the order
listed, on black: readouts, identity, color bar, controls, name keys, then the popup or the dock.

### Top strip

| Element | x, y, w, h | Text and rule |
|---|---|---|
| Track number | 10, 3 | 2x, DIM: the track's place in the Session grid, from 1, as on the Mix page |
| Synth | 12 px after the number, y 3 | 2x, WHITE: the engine's `menuName` (`FM1-8P`, `303`). Without a hosted engine the track's kind: `SYNTH`, `KIT`, `AUDIO`, `MIDI`, `CV` |
| Preset, or a notice | 14 px after the synth, y 3 | 2x, TEXT: the track's name, which for a loaded synth is its preset's. As many characters as end by x 341 (18 after a one-digit number and `FM1-8P`), cut by the Mix page's rule, which keeps a number at the end. A notice can stand in its place: below |
| A drum's way out | 270, 2 and 270, 11 | 1x, DIM: `SHIFT+DEVICE` over `THE KIT`. Only on the page of a kit's drum (section 7); the preset or notice then ends by x 263 |
| Audio load, underruns, output, play state, position, BPM, clock, bank | x 346 and on | Exactly the Mix page's (its sections 2 and 6), in the same places; but for the BPM, whose place is the key `SONG`'s since [the song's page](push-song-compressor.md) |

**What stands in the preset's place.** One thing at a time, the first of these that is so:

| Order | When | Words | Look |
|---|---|---|---|
| 1 | Delete is held, and at least one of the eight is set | `TOUCH A CONTROL TO RESET` | WHITE box, black text. It is 286 px wide, so it takes the number's, the synth's and the drum hint's place too: text 10, 3, box 6, 0, 294, 20 |
| 2 | Mute or Solo is held, or Mute is latched | `MUTE`, `SOLO` | AMBER or BLUE box, black text |
| 3 | A step is held | `STEP` | WHITE box, black text |
| 4 | The track can't sound | `MUTED` (Arranger), `CLIP OFF` (Session), `OTHER SOLO` | AMBER text, BLUE for the solo; no box |
| 5 | Otherwise | The preset | TEXT |

A box means something is held in the hand and what the controls or keys do has changed; plain words say how the track is. So the
hand comes before the track's state: the notice must answer the gesture being made, and it goes when the hand lets go. Delete is
first because a touch then clears something. Mute and Solo come before a step because they change the row of keys under the
other hand. In 4 the track's own mute or clip comes before another's solo, since ending the solo wouldn't make it sound; a soloed track
always sounds. A box is 4 px wider than its text on each side, y 0, h 20. The preset is never lost: the start of its name is on the
filled name key.

There is no song name: the Mix page and the HDMI screen have it, and the preset needs the room.

### Each control's column

| Element | x, y, w, h | Rule |
|---|---|---|
| Name | X+10, 25, up to 94, 14 | 2x, WHITE: `ControlInfo::name`, at most 8 characters |
| Color bar | 4, 44, 952, 4 | Once for the whole page, in the track color; the dimmed track color (3/5) when the engine wouldn't play the track; TEXT when the encoders turn the song (section 7) |
| Value | X+10, 55, up to 107, 21 | WHITE. The text of `controlText()` split at its space: the number at 3x, then 4 px on, the unit at 2x, y 62, so both stand on one baseline. The widest, `4.18 KHZ`, ends at X+116 |
| Two values (OSC MIX) | X+10, y 50 and y 67 | 2x, one above the other: `1:86` and `2:86`, the `1:` and `2:` DIM, the numbers WHITE from X+34. For any text with a `:` in its second part. `1:100 2:100` at 2x is 130 px, wider than a column |
| Bar, continuous | X+10, 90, 100, 20 | TROUGH, with a 1 px DIM line at each end, which is what shows how far the control goes. Then the fill (section 3) |
| Place on the bar | X+10+n | n = `(up(position) x 99 + 2^31) >> 32`, 0 to 99, where `up()` is `hosted::curve::up()`. Bottom 0, center 50, top 99 |
| Fill | from X+10 to the place, y 90, h 20 | Bipolar controls (`ControlInfo::bipolar`): from the center, X+60, to the place. An outline whose place is under 10 px from its start isn't drawn: it would have no inside to see and read as solid |
| Center line | X+60, 88, 1, 24 | WHITE, only on a bipolar control |
| Gap | 2 px each side of the pointer, y 90, h 20 | BLACK, cut to the bar's 100 px. White on a yellow or green fill has little contrast; the gap is what shows the pointer there |
| Pointer | place - 1, 90, 3, 25 | WHITE. It ends 5 px under the bar. The one thing that is always there, so a control at 0 still has a sign |
| Preset's mark | tip at the preset's place, y 83-87 | TEXT. A triangle over the bar, pointing down: 9, 7, 5, 3, 1 px wide. Only on a control that has been set (section 3) |
| Bar, positions | cells from X+10, y 90, h 20, 4 px apart | `ControlInfo::choices` n: each cell `floor(104 / n) - 4` wide, so 22 for CHORUS's 4 and 48 for WAVE's 2. Cells not chosen: TROUGH in a 1 px DIM frame. The chosen one: the fill, and in place of the pointer a WHITE line under it, y 112, h 3, as wide as the cell. The preset's mark is over the middle of the preset's cell |
| AUTO | box X+6, 116, 54, 18; text X+10, 118 | 2x. The track color, with black text; overridden, a 1 px outline and the text in the track color (section 3). Only on an automated control. 6 px clear of the name key, 1 px of the pointer |
| Name key | X+2, 140, 116, 20 | The Mix page's: the 8 tracks of the window |

Nothing of a control is outside X+2 to X+118. In columns 3 and 6 nothing is where the OLED dock reaches into them
(section 6), unless a value there is wider than 101 px. None of today's controls in those columns has one: only CUTOFF,
in column 1, shows kHz, and only WAVE and OSC MIX, in columns 7 and 8, are near it.

**Why a bar, lying down.** The Mix page's standing bars are levels, measured. These are settings, turned: lying down they
move the way the encoder does, left and right, and leave the column's width to a number 21 px high (5 mm), which is what
reads at 50 cm in the dark. A dial of the same height would be 40 px across with an arc 4 px thick, harder to read
in a font and a frame without gray edges, and its center and its ends are less plain.

## 3. The preset's own, set, automated

A control nobody has touched is *unset*: it plays the value of the preset's record. Eric has to see which of the eight he
has changed, and where they were.

![Five turned](push-device-page/fm18p-turned.png)

| State | Bar | Preset's mark | Word | When |
|---|---|---|---|---|
| **The preset's own** | Hollow: a 2 px outline in the track color, black inside | none: the pointer is on it | | `Slot::isUnset()`: never set, no automation |
| **Set** | Solid, in the track color | Over the place the preset has it | | Turned, or saved so in the song or preset |
| **Automated** | Solid, and moving with the automation | The same | **AUTO**, solid | The param has automation (`AutoParam::isAutomated()`) |
| **Overridden** | Solid, where the player's turn put it | The same | **AUTO**, an outline | Automated, and a turn is overriding it for now (`AutoParam::getOverridingTime()` not 0). Solid again when the automation takes over |
| **Does nothing here** | none | none | the value says why, DIM: `GATE`, `--` | Section 4 |

- **The value is white in all three.** The preset's own values are as live as any other: opening the page on a fresh
  preset must not look like a page of switched-off controls. DIM stays what it is on the Mix page: not in play.
- **None of it is color alone**: outline against solid, a mark that is there or not, a word.
- **Solid always means set**: a preset's own fill too short to be hollow isn't drawn at all, only the pointer (and the center line),
  as ENV AMT at `+13 %` on [the gate tone](push-device-page/gate-tone.png).
- **Where a set control's fill has no width** (0, or a bipolar control at its center) the mark tells: it is there, over the pointer, and
  absent on a control that is the preset's own. See RES and OSC MIX in
  [ends](push-device-page/ends.png).
- **Turned back to the mark**, a control plays the preset's value but stays set, and the song saves it. Undo of the first
  turn should bring back *unset*; the build has to test that (section 9). The gesture for it is Delete (section 5).
- **Automation while the song is stopped**: the value where the song stands, as the Deluge keeps it. AUTO stays.

![Automated](push-device-page/automated.png)

## 4. The two synths' controls

Names and texts are the engines' (`Fm18p::controlInfo()`, `Open303::controlInfo()` and their `controlText()`). The page
has no list of its own: a third hosted synth gets its page with no work here, and a slot with an empty name is an empty column
whose encoder does nothing.

**FM1-8P**

| Encoder | Name | Shown | Bar |
|---|---|---|---|
| 1 | CUTOFF | `8 HZ` to `31.3 KHZ`, then `OPEN` at the top | From the left |
| 2 | RES | `0 %` to `100 %` | From the left |
| 3 | ENV AMT | `-100 %` to `+100 %` | From the center |
| 4 | ATTACK | `0 MS` to `40.0 S`; `GATE` | From the left |
| 5 | DECAY | `0 MS` to `32.0 S`; `GATE` | From the left |
| 6 | RELEASE | `0 MS` to `32.0 S`; `GATE` | From the left |
| 7 | OSC MIX | `1:100` over `2:0`, to `1:0` over `2:100`; `--` | From the center |
| 8 | CHORUS | `OFF`, `I`, `II`, `FAST` | 4 positions |

ATTACK, DECAY and RELEASE turn the loudness envelope (Eric, 2026-12-24).

**303**

| Encoder | Name | Shown | Bar |
|---|---|---|---|
| 1 | CUTOFF | `314 HZ` to `2.39 KHZ` | From the left |
| 2 | RES | `0 %` to `100 %` | From the left |
| 3 | ENV MOD | `0 %` to `100 %` | From the left |
| 4 | DECAY | `200 MS` to `2.00 S` | From the left |
| 5 | ACCENT | `0 %` to `100 %` | From the left |
| 6 | DRIVE | `OFF`, `1 %` to `100 %` | From the left |
| 7 | SLIDE | `2 MS` to `360 MS` | From the left |
| 8 | WAVE | `SAW`, `SQUARE` | 2 positions |

ENV MOD is the env amount: the engine calls it what a 303 does, and the automation editor already shows that name.

![303](push-device-page/303.png)

**Gate tones.** Some FM1-8P tones (T10 ORGAN 2 and T15 E. BASS of the factory's) use the loudness envelope as a gate, so
its three times shape nothing. The three show `GATE`, name and value DIM, with no bar and no AUTO, **and their encoders do
nothing**. A turn there would be inaudible, but it would be written into the clip and saved, a change Eric could neither see
nor hear. The same goes for OSC MIX as `--`, when a tone has both oscillators at 0.

![Gate tone](push-device-page/gate-tone.png)

## 5. Encoders

- **Turning** encoder i sets control i through the parameter-edit seam (`View::modEncoderActionForParam()`), as the Mix
  page's volumes: recording, undo, and a held step (which writes automation over that step) are the Deluge's own. It
  raises **no popup**: the value is above the bar.
- **The first turn starts from the preset's place.** The param of an unset control holds a marker, in the middle of the
  range, so the command must put `Slot::controlPosition()` in it before it turns. Without that, a cutoff at 442 Hz would jump
  to 523 Hz at the first click.
- **A held step.** While a step is held in a clip, the page shows the step's own values, the ones a turn changes, and `STEP` in the
  preset's place. With several steps held, those of the one the Deluge's own knobs follow (`View::modPos`). Let go, the page shows the
  playing values again ([held-step](push-device-page/held-step.png)).
- **Back to the preset's own value: hold Delete and touch the encoder** (as on Ableton's Push). The control becomes unset: its bar goes hollow, its
  mark goes, and its automation in this clip goes too, all in one undo step. While Delete is held the top strip says `TOUCH A CONTROL TO
  RESET`, if any of the eight is set; an automated control is set. Touching one that is the preset's own, or a GATE one, does nothing. With
  Delete held a turn doesn't also turn the control ([delete-held](push-device-page/delete-held.png)).
- **Speed**: the Mix page's, two knob positions for three steps, so 0.9 of a turn from end to end (`mix_command::Carry`).
- **A control with positions** moves one position every 12 steps, about 20 degrees (spec 6.2: "one option per 12 steps"),
  and lands on the middle of its zone (`choicePosition()`). At the speed above WAVE would need 96 steps.
- **A bipolar control rests at its center** for 12 steps, as the pan does (`mix_command::CenterStop`): ENV AMT at 0 and
  OSC MIX with both oscillators full.
- **Touching** an encoder inverts its name: a WHITE box X+2, 21, 116, 21, with the name in black. It says which column the hand is
  on, without looking down. Nothing opens and nothing is hidden: the spec's overlay (4.1) would cover four other
  controls to show a value that is 3x already. Without Delete, touch changes nothing in the sound.

![Touched](push-device-page/touched.png)

- Master, tempo and swing do what they always do.

## 6. Buttons and what lies over the page

**Device** opens the page, and pressed again closes it. **Session, Clip and Note keep it open** and do their own job: they change what the
pads are, and the page goes on showing the sound, as on Ableton's Push. (They leave the Mix page, as before.) Mix goes to the
Mix page. Automate, Browse and Setup leave the page and do their own job. **After Browse it comes back** when the browser closes, with a
sound loaded or not, unless another page was opened meanwhile: having loaded a preset, the controls are what one turns next. Whether the page is open doesn't depend on the track:
selecting another track shows that one's.

**Shift + Device is AFFECT ENTIRE**, on this page and off it, and neither opens nor closes the page. Three things the build
has to get right:

- Its press *and its release* both go to the engine: in the sound menu of a kit's drum the Deluge uses the button held.
  The release goes to whichever function took the press, whatever Shift does meanwhile.
- The engine must not see Shift with it: a held AFFECT ENTIRE with the select knob could otherwise turn as a shifted one.
- Shift was used, so it must not latch (`ShiftUsed`, as Shift + Mute on the Mix page).

**Above the display** (CC 102 to 109): all dark, and they do nothing. The strip over them has no key drawn, so nothing
there asks to be pressed. Later they choose the gold knobs' pair on tracks without a hosted synth (section 11).

**Below the display** (CC 20 to 27): the Mix page's row, whole. They select the track over them, and with Mute or Solo
held they mute or solo it, and the top strip says `MUTE` or `SOLO` ([mute-held](push-device-page/mute-held.png)); the same lights, the same dark ones (a column without a track; all eight while a menu is open
or a pad is held). One row, one behavior, on both pages.

| Button | Light |
|---|---|
| Device (110) | 127 with the page open, else 16. While Shift is held: 127 or 16 as the Deluge's AFFECT ENTIRE light is |
| 102 to 109 | 0 |
| 20 to 27, 60 Mute, 61 Solo | As on the Mix page (its section 14) |
| Mix (112) | 16 |
| Delete (118) | 16 with a control to reset, else 0. Held: 127 |

Affect Entire's own state then shows only with Shift held. For a kit it decides what the gold knobs turn, and the page
says that in words (section 7).

**A muted track** plays nothing however its controls are turned. Its color bar dims and its name key is the Mix page's outline
with DIM text, and the preset's place says why: `MUTED`, `CLIP OFF` or `OTHER SOLO`. The controls stay bright: they still turn
([muted-track](push-device-page/muted-track.png), [other-solo](push-device-page/other-solo.png)).

**A popup** is the Mix page's banner, y 44 to 71. While it shows no value is drawn, or their lower rows would stick out under it: y 72 to
82 is black. The names, marks, bars and pointers stay ([popup](push-device-page/popup.png)).

**A menu open over the page** is the Mix page's OLED dock: image 352, 44, 256, 96 with its frame at 351, 44, 258, 96. It covers
the values and bars of columns 4 and 5 and nothing of the others. All eight encoders still turn, so **a covered column shows its
value in the name's place while its encoder is touched**: `2.10S` for ATTACK, without the space, at 2x. 9 characters
fit, and no control in columns 4 and 5 has a longer text today.

![Menu open, encoder 4 touched](push-device-page/menu-dock.png)

## 7. A track without its own page

Device always opens something: Eric must not press it and land on nothing.

![A Deluge synth](push-device-page/no-hosted-engine.png)

Off the page, encoders 1, 2, 7 and 8 are the Deluge's upper and lower gold knobs and its X and Y knobs. **For any track without a hosted
engine they keep those jobs with the page open**, and the page shows the two gold knobs' parameters. The engine has the parts: the param behind a
gold knob (`getParamFromModEncoder()`), its name (`getParamDisplayName()`), its position, and the number its popup shows
(`View::calculateKnobPosForDisplay()`). So it is a display of what the encoders do today, not a new function.

| Element | x, y, w, h | Rule |
|---|---|---|
| Name, last word | X+10, 25 | Columns 1 (upper knob) and 2 (lower). 2x, WHITE, 9 characters: the word that tells the two apart (`FREQUENCY` and `RESONANCE`, `LEVEL`). A MIDI CC with no name of its own stays whole here (`CC 74`), with nothing under the bar: its number alone, over the value, would read as a second value ([midi-cc](push-device-page/midi-cc.png)) |
| Name, what comes before | X+10, 50 | 2x, DIM, 9 characters: `LPF`, `MASTER`. Nothing for a name of one word (`PAN`) |
| Value | X+10, 70 | 3x, WHITE: the Deluge's number, 0 to 50; a pan as `L13`, `C`, `R25`, as on the Mix page |
| Bar | X+10, 96, 100, 20 | As section 2, 6 px lower. Always solid, without a mark: these params have no preset's value to go back to. Track color; TEXT when the knobs turn the song |
| Line | centered in 240-719, y 84 | 2x, WHITE: whose parameters they are, below |
| Kits: the other way | centered in 240-719, y 104 | 2x, DIM: `SHIFT + DEVICE: THE KIT` or `SHIFT + DEVICE: THIS DRUM`, whichever the encoders don't turn now. Only in the kit's clip view |
| Encoders 7 and 8 | 730, 25 and 850, 25 | 2x, WHITE: `SCROLL X`, `SCROLL Y` |

What the gold knobs turn depends on the Deluge's view, not on the selected track. In song view they are the song's, and the page
must not claim otherwise: the line says so, and the color bar and the bars are TEXT, not the track's color. That is the song's own page now, KNOBS ([the song on the Device page](push-song-compressor.md), section 7), which comes up there by itself. It comes from
`view.activeModControllableModelStack`:

| Track or view | Line | Columns 1 and 2 |
|---|---|---|
| Synth or audio clip's view | `ENCODERS 1 AND 2 TURN THIS TRACK` | The pair |
| Kit, Affect Entire on | `ENCODERS 1 AND 2 TURN THE KIT` | The kit's pair |
| Kit, Affect Entire off | `ENCODERS 1 AND 2 TURN THIS DRUM` | The selected drum's pair; empty with none selected ([kit](push-device-page/kit.png)) |
| MIDI | `ENCODERS 1 AND 2 SEND CCS` | The two CCs, as the Deluge names them; empty where none is assigned |
| CV | `NOTHING TO TURN ON A CV TRACK` | Empty ([cv-track](push-device-page/cv-track.png)) |
| Song view, Arranger | `ENCODERS 1 AND 2 TURN THE SONG` | The song's pair |
| Song view, Arranger, the song's Affect Entire off | `ENCODERS 1 AND 2 TURN NOTHING NOW`, and under it at y 104, 2x, DIM: `SHIFT + DEVICE: THE SONG` | Empty; the color bar TEXT, as in song view |
| Anywhere else the Deluge has nothing under them | `ENCODERS 1 AND 2 TURN NOTHING NOW` | Empty ([nothing-to-turn](push-device-page/nothing-to-turn.png)). The CV words are for a CV track only |

**A kit's drum with a hosted synth** is a sound like any other: with Affect Entire off and that drum selected, the page
shows its eight controls, with the drum's name as the preset and, beside it, the way back to the kit: `SHIFT+DEVICE` over `THE KIT`
([hosted-drum](push-device-page/hosted-drum.png)). It is 1x, since 2x would need the whole strip and hide which drum this is; the kit's own page says the same at 2x. With Affect Entire on, it is the kit, as above.

**A hosted synth in song view** shows its eight controls: they belong to the selected track, not to the view. The encoders 7 and 8 are
controls there too. To scroll, use the arrows and Page, or leave the page.

## 8. Cases

| Case | What shows | Picture |
|---|---|---|
| Fresh preset | Eight outlines | [fm18p](push-device-page/fm18p.png) |
| Some turned | Section 3 | [fm18p-turned](push-device-page/fm18p-turned.png) |
| 303 | CUTOFF and WAVE turned | [303](push-device-page/303.png) |
| Gate tone | Section 4 | [gate-tone](push-device-page/gate-tone.png) |
| Automated | Section 3 | [automated](push-device-page/automated.png) |
| Both ends, zero and center | Pointer and mark where the fill has no width | [ends](push-device-page/ends.png) |
| A turn overrides the automation | CUTOFF's AUTO an outline, the others solid | [overridden](push-device-page/overridden.png) |
| A held step, Delete held | Section 5 | [held-step](push-device-page/held-step.png), [delete-held](push-device-page/delete-held.png) |
| A preset loaded over a sound with controls turned | The new preset's name and values, and the bars go hollow: the turns belonged to the sound that was replaced. A preset saved with controls set shows those solid. **This can't be undone**: loading a preset clears the Deluge's undo history (`load_instrument_preset_ui.cpp`), so what was turned is only kept if it was saved | as [fm18p](push-device-page/fm18p.png) |
| A yellow track | The pointer's gap | [yellow-track](push-device-page/yellow-track.png) |
| Encoder touched | Section 5 | [touched](push-device-page/touched.png) |
| Muted, clip off, another's solo | Section 6 | [muted-track](push-device-page/muted-track.png), [other-solo](push-device-page/other-solo.png) |
| Mute or Solo held | Section 6 | [mute-held](push-device-page/mute-held.png) |
| Kit, and a hosted synth on its drum | Section 7 | [kit](push-device-page/kit.png), [hosted-drum](push-device-page/hosted-drum.png) |
| No hosted engine | Section 7 | [no-hosted-engine](push-device-page/no-hosted-engine.png), [cv-track](push-device-page/cv-track.png), [nothing-to-turn](push-device-page/nothing-to-turn.png), [midi-cc](push-device-page/midi-cc.png) |
| A song, but no track selected | `SELECT A TRACK BELOW`, 3x, TEXT, centered at y 81; no identity, no color bar. The encoders do nothing | [no-track](push-device-page/no-track.png) |
| No song | As the Mix page: `NO SONG`, 3x, centered at y 81, after 0.5 s without one, with the health readouts; the lower keys dark, the encoders do nothing | [no-song](push-device-page/no-song.png) |
| Nothing from the engine yet | As no song, but `STARTING` | none |
| The selected track is outside the window of 8 | No name key is filled; its number, synth and preset are in the top strip | none |
| Popup, menu | Section 6 | [popup](push-device-page/popup.png), [menu-dock](push-device-page/menu-dock.png) |

Colors and font are the Mix page's (its sections 3 and 4): WHITE 21:1 on black, TEXT 13.1:1, DIM 6.4:1, and every track color
at least 7:1, so names, values, outlines and marks all pass WCAG AA. TROUGH is decoration: the DIM lines at a bar's ends say where it ends.
1x text is only fixed labels, in the readouts and the drum's hint, never a value.

**What redraws when**: a value, bar or mark at the next frame after the Push's encoder turned it, as the Mix page's volume; everything else at most
10 times a second and only if it changed. While automation plays, that is the whole cost. Draw on the Push screen's thread (ADR 0007).

## 9. What the page needs from the engine

| Field | State |
|---|---|
| Track number, name, hue, muted, soloed, off, selection, window, health, transport, menu, popup | There: what the Mix page reads |
| The hosted engine of the selected track, or of the selected drum | Missing in the snapshot; `Slot::kind()` and `infoOf()` have it |
| For each control: name, bipolar, choices | `Engine::controlInfo()`; not in the snapshot |
| Position | `Slot::controlPosition()`; not in the snapshot |
| The preset's position | `Engine::patchPosition()`; not in the snapshot |
| Text | `Engine::controlText()`; not in the snapshot. 16 bytes hold today's longest |
| Set, automated, overridden | `Slot::isUnset()`, `AutoParam::isAutomated()` and `getOverridingTime()`; not in the snapshot |
| Whether a step is held, and the values there | `View::modLength` and `modPos`, `AutoParam::getValueAtPos()`; not in the snapshot |
| Affect Entire of a kit's clip | `InstrumentClip::affectEntire`; not in the snapshot |
| **Whether a control does anything now** (`GATE`, `--`) | Missing in the seam. A `bool` from the engine, not a comparison of its text |
| Gold knobs: whose, names, positions, bipolar | Missing in the snapshot; the calls are in section 7 |
| A command to turn a control | Missing: a sibling of `TurnParam`, for a control of the current track, which starts an unset param from the preset's position |
| A command to reset a control | Missing: unset it and delete its automation in the clip, as one undoable change |
| Encoder touch | The Push sends it (notes 0 to 7); the surface doesn't read it yet |

All of it must be read on the firmware's thread and published in the snapshot; the page never calls an engine.

Tests the build should add beside the pictures: the first turn of an unset control moves from the preset's position; undo of that
turn makes it unset again; a GATE control's encoder writes nothing; Device's release after Shift was let go; AFFECT ENTIRE held in a
drum's sound menu; Delete and a touch, then undo, with and without automation; the page back after Browse.

## 10. Where this departs from the spec, and why

Against [push2-ux-spec.md](../push2-ux-spec.md) sections 4 to 6.

1. **One page of eight, not banks.** A hosted synth has eight live controls. Banks (spec 6.3) are for the Deluge's own synth, later;
   they would take the upper keys, which this page leaves free.
2. **The value is big and in the content band**, not small in the header beside a 52 px bar. There is one value for each column, so it can be 21 px high.
3. **Bars lie down** (section 2); the spec's stand, 40 px wide.
4. **Touch inverts the name and opens nothing** (section 5).
5. **AUTO is a word**, not a dot after the name: a dot of the host's font is 2 px.
6. **The lower row selects tracks**; the spec leaves it empty here. It is the Mix page's row, and saves a trip to it.
7. **Affect Entire moves to Shift + Device** (Eric's decision). [push-button-leds.md](push-button-leds.md) section 3.1 and the manual change when
   it is built.

## 11. Decided, and later

The first version's two questions are settled as it recommended:

1. **Delete and a touch put a control back to the preset's own value**: section 5, part of this page.
2. **The eight buttons above the display will choose the gold knobs' pair** on tracks without a hosted synth: the next step after this
   page, not part of it. The Deluge has eight parameter buttons for that and the Push has no place for them yet, so encoders 1 and 2
   stay on the pair the song starts with. Until then those buttons are dark, and on FM1-8P and 303 tracks they stay dark.

No question is open.
