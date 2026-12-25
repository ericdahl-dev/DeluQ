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
| Preset | 14 px after the synth, y 3 | 2x, TEXT: the track's name, which for a loaded synth is its preset's. As many characters as end by x 341 (18 after a one-digit number and `FM1-8P`), cut by the Mix page's rule, which keeps a number at the end |
| Audio load, underruns, output, play state, position, BPM, clock, bank | x 346 and on | Exactly the Mix page's (its sections 2 and 6), in the same places |

There is no song name: the Mix page and the HDMI screen have it, and the preset needs the room.

### Each control's column

| Element | x, y, w, h | Rule |
|---|---|---|
| Name | X+10, 25, up to 94, 14 | 2x, WHITE: `ControlInfo::name`, at most 8 characters |
| Color bar | 4, 44, 952, 4 | Once for the whole page, in the track color; the dimmed track color (3/5) when the engine wouldn't play the track |
| Value | X+10, 55, up to 107, 21 | WHITE. The text of `controlText()` split at its space: the number at 3x, then 4 px on, the unit at 2x, y 62, so both stand on one baseline. The widest, `4.18 KHZ`, ends at X+116 |
| Two values (OSC MIX) | X+10, y 50 and y 67 | 2x, WHITE, one above the other: `1:86` and `2:86`. For any text with a `:` in its second part. `1:100 2:100` at 2x is 130 px, wider than a column |
| Bar, continuous | X+10, 90, 100, 20 | TROUGH, with a 1 px DIM line at each end, which is what shows how far the control goes. Then the fill (section 3) |
| Place on the bar | X+10+n | n = `(up(position) x 99 + 2^31) >> 32`, 0 to 99, where `up()` is `hosted::curve::up()`. Bottom 0, center 50, top 99 |
| Fill | from X+10 to the place, y 90, h 20 | Bipolar controls (`ControlInfo::bipolar`): from the center, X+60, to the place |
| Center line | X+60, 88, 1, 24 | WHITE, only on a bipolar control |
| Pointer | place - 1, 90, 3, 25 | WHITE. It ends 5 px under the bar. The one thing that is always there, so a control at 0 still has a sign |
| Preset's mark | tip at the preset's place, y 83-87 | TEXT. A triangle over the bar, pointing down: 9, 7, 5, 3, 1 px wide. Only on a control that has been set (section 3) |
| Bar, positions | cells from X+10, y 90, h 20, 4 px apart | `ControlInfo::choices` n: each cell `floor(104 / n) - 4` wide, so 22 for CHORUS's 4 and 48 for WAVE's 2. Cells not chosen: TROUGH in a 1 px DIM frame. The chosen one: the fill, and in place of the pointer a WHITE line under it, y 112, h 3, as wide as the cell. The preset's mark is over the middle of the preset's cell |
| AUTO | box X+6, 117, 54, 20; text X+10, 120 | WHITE box, black 2x text, in the place the Mix page has MUTE. Only on an automated control |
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
| **Automated** | Solid, and moving with the automation | The same | **AUTO** | The param has automation (`AutoParam::isAutomated()`) |
| **Does nothing here** | none | none | the value says why, DIM: `GATE`, `--` | Section 4 |

- **The value is white in all three.** The preset's own values are as live as any other: opening the page on a fresh
  preset must not look like a page of switched-off controls. DIM stays what it is on the Mix page: not in play.
- **None of it is color alone**: outline against solid, a mark that is there or not, a word.
- **Where the fill has no width** (0, or a bipolar control at its center) outline and solid look alike. The mark still
  tells: it is there on a set control, over the pointer, and absent on one that is the preset's own. See RES and OSC MIX in
  [ends](push-device-page/ends.png).
- **Turned back to the mark**, a control plays the preset's value but stays set, and the song saves it. Undo of the first
  turn should bring back *unset*; the build has to test that (section 9). A gesture for it is question 2.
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
- **Speed**: the Mix page's, two knob positions for three steps, so 0.9 of a turn from end to end (`mix_command::Carry`).
- **A control with positions** moves one position every 12 steps, about 20 degrees (spec 6.2: "one option per 12 steps"),
  and lands on the middle of its zone (`choicePosition()`). At the speed above WAVE would need 96 steps.
- **A bipolar control rests at its center** for 12 steps, as the pan does (`mix_command::CenterStop`): ENV AMT at 0 and
  OSC MIX with both oscillators full.
- **Touching** an encoder inverts its name: a WHITE box X+2, 21, 116, 21, with the name in black. It says which column the hand is
  on, without looking down. Nothing opens and nothing is hidden: the spec's overlay (4.1) would cover four other
  controls to show a value that is 3x already. Touch changes nothing in the sound.

![Touched](push-device-page/touched.png)

- Master, tempo and swing do what they always do.

## 6. Buttons and what lies over the page

**Device** opens the page, and pressed again closes it. Mix goes to the Mix page. A view button (Session, Clip, Note,
Automate, Browse, Setup) leaves it and does its own job, as on the Mix page. Whether the page is open doesn't depend on the track:
selecting another track shows that one's.

**Shift + Device is AFFECT ENTIRE**, on this page and off it, and neither opens nor closes the page. Three things the build
has to get right:

- Its press *and its release* both go to the engine: in the sound menu of a kit's drum the Deluge uses the button held.
  The release goes to whichever function took the press, whatever Shift does meanwhile.
- The engine must not see Shift with it: a held AFFECT ENTIRE with the select knob could otherwise turn as a shifted one.
- Shift was used, so it must not latch (`ShiftUsed`, as Shift + Mute on the Mix page).

**Above the display** (CC 102 to 109): all dark, and they do nothing. The strip over them has no key drawn, so nothing
there asks to be pressed. Question 1 is about them.

**Below the display** (CC 20 to 27): the Mix page's row, whole. They select the track over them, and with Mute or Solo
held they mute or solo it; the same lights, the same dark ones (a column without a track; all eight while a menu is open
or a pad is held). One row, one behavior, on both pages.

| Button | Light |
|---|---|
| Device (110) | 127 with the page open, else 16. While Shift is held: 127 or 16 as the Deluge's AFFECT ENTIRE light is |
| 102 to 109 | 0 |
| 20 to 27, 60 Mute, 61 Solo | As on the Mix page (its section 14) |
| Mix (112) | 16 |

Affect Entire's own state then shows only with Shift held. For a kit it decides what the gold knobs turn, and the page
says that in words (section 7).

**A muted track** plays nothing however its controls are turned. Its color bar dims and its name key is the Mix page's outline
with DIM text. The controls stay bright: they still turn ([muted-track](push-device-page/muted-track.png)).

**A popup** is the Mix page's banner, y 44 to 71, over the values while it shows. The names, the bars and their pointers
stay visible ([popup](push-device-page/popup.png)).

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
| Name, first word | X+10, 25 | Columns 1 (upper knob) and 2 (lower). 2x, WHITE: the Deluge's name up to its first space, 9 characters |
| Name, the rest | X+10, 50 | 2x, WHITE, 9 characters. Together `LPF FREQUENCY`, `ENV1 ATTACK`, `DELAY AMOUNT` |
| Value | X+10, 70 | 3x, WHITE: the Deluge's number, 0 to 50; a pan as `L13`, `C`, `R25`, as on the Mix page |
| Bar | X+10, 96, 100, 20 | As section 2, 6 px lower. Always solid, without a mark: these params have no preset's value to go back to. Track color; TEXT when the knobs turn the song |
| First line | centered in 240-719, y 72 | 2x, WHITE: `NO DEVICE PAGE FOR THIS TRACK` |
| Second line | centered in 240-719, y 96 | 2x, DIM: whose knobs they are, below |
| Encoders 7 and 8 | 730, 25 and 850, 25 | 2x, WHITE: `SCROLL X`, `SCROLL Y` |

What the gold knobs turn depends on the Deluge's view, not on the selected track. In song view they are the song's, and the page
must not claim otherwise ([song-view](push-device-page/song-view.png)). The second line says it, from
`view.activeModControllableModelStack`:

| Track or view | Second line | Columns 1 and 2 |
|---|---|---|
| Synth or audio clip's view | `GOLD KNOBS 1 AND 2 TURN THIS TRACK` | The pair |
| Kit, Affect Entire on | `GOLD KNOBS 1 AND 2 TURN THE KIT` | The kit's pair |
| Kit, Affect Entire off | `GOLD KNOBS 1 AND 2 TURN THIS DRUM` | The selected drum's pair; empty with none selected |
| MIDI | `GOLD KNOBS 1 AND 2 SEND CCS` | The two CCs, as the Deluge names them; empty where none is assigned |
| CV | `A CV TRACK HAS NO GOLD KNOBS` | Empty ([cv-track](push-device-page/cv-track.png)) |
| Song view, Arranger | `GOLD KNOBS 1 AND 2 TURN THE SONG` | The song's pair, in TEXT, not the track color |

**A kit's drum with a hosted synth** is a sound like any other: with Affect Entire off and that drum selected, the page
shows its eight controls, with the drum's name as the preset. With Affect Entire on, it is the kit, as above.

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
| Encoder touched | Section 5 | [touched](push-device-page/touched.png) |
| Muted, clip off | Section 6 | [muted-track](push-device-page/muted-track.png) |
| No hosted engine | Section 7 | [no-hosted-engine](push-device-page/no-hosted-engine.png), [song-view](push-device-page/song-view.png), [cv-track](push-device-page/cv-track.png) |
| A song, but no track selected | `SELECT A TRACK BELOW`, 3x, TEXT, centered at y 81; no identity, no color bar. The encoders do nothing | [no-track](push-device-page/no-track.png) |
| No song | As the Mix page: `NO SONG`, 3x, centered at y 81, after 0.5 s without one, with the health readouts; the lower keys dark, the encoders do nothing | [no-song](push-device-page/no-song.png) |
| Nothing from the engine yet | As no song, but `STARTING` | none |
| The selected track is outside the window of 8 | No name key is filled; its number, synth and preset are in the top strip | none |
| Popup, menu | Section 6 | [popup](push-device-page/popup.png), [menu-dock](push-device-page/menu-dock.png) |

Colors and font are the Mix page's (its sections 3 and 4): WHITE 21:1 on black, TEXT 13.1:1, DIM 6.4:1, and every track color
at least 7:1, so names, values, outlines and marks all pass WCAG AA. TROUGH is decoration: the DIM lines at a bar's ends say where it ends.
1x text is only in the readouts' fixed labels, never a value.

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
| Set, automated | `Slot::isUnset()` and `AutoParam::isAutomated()`; not in the snapshot |
| **Whether a control does anything now** (`GATE`, `--`) | Missing in the seam. A `bool` from the engine, not a comparison of its text |
| Gold knobs: whose, names, positions, bipolar | Missing in the snapshot; the calls are in section 7 |
| A command to turn a control | Missing: a sibling of `TurnParam`, for a control of the current track, which starts an unset param from the preset's position |
| Encoder touch | The Push sends it (notes 0 to 7); the surface doesn't read it yet |

All of it must be read on the firmware's thread and published in the snapshot; the page never calls an engine.

Tests the build should add beside the pictures: the first turn of an unset control moves from the preset's position; undo of that
turn makes it unset again; a GATE control's encoder writes nothing; Device's release after Shift was let go; AFFECT ENTIRE held in a
drum's sound menu.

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

## 11. Open questions for Eric

1. **Should the eight buttons above the display choose the gold knobs' pair on tracks without a hosted synth?** The Deluge has eight
   parameter buttons for that and the Push has no place for them yet, so encoders 1 and 2 are stuck on the pair the song was saved
   with. *Recommendation: yes, as the next step after this page.* There are exactly eight dark keys over exactly that display, and
   it makes Device useful on every track. On FM1-8P and 303 tracks they stay dark.
2. **How do you put a control back to the preset's own value?** Undo does it only right after the turn. *Recommendation: hold
   Delete and touch the encoder*, as Ableton's Push does. Delete does nothing on DeluQ today. It would also clear that
   control's automation in the clip, in one undo step.
