# The Push all evening: Master, Mute and Solo, the lower keys, and loading a song

The build design for four things the walk through an evening on the Push found (`docs/push-first-evening.md`): the Master knob does something
unexpected, Mute and Solo work on two pages only, the eight keys under the display have no names, and loading a song
throws the last one away without a word. It is a sister of [the Mix page](push-mix-page.md) and [the Device
page](push-device-page.md): same grid, font, colors and name keys. **Nothing here is built or tried on a real Push 2.**

![All cases at 2x](push-everyday/contact-sheet-2x.png)

The pictures are made by [push_everyday.py](push_everyday.py) (standard library only); `push_everyday_test.py` checks the
rules. The Deluge's own OLED picture in them is a stand-in. If this text and a picture disagree, this text is right.

## 1. The OLED view gets a frame

Off the Mix and Device pages the display shows the Deluge's OLED at 3x with black on both sides. Those sides and a strip below now say
what the Push's own controls do. All four parts of this design use them.

![Song view](push-everyday/song-view.png)

| Element | x, y, w, h | Rule |
|---|---|---|
| OLED picture | 288, 5, 384, 129 | 3x, as now, but only the OLED's rows 5 to 47. Rows 0 to 4 are behind a Deluge's bezel (`OLED_MAIN_TOPMOST_PIXEL` 5), so the firmware's layouts leave them free. That gives the 15 px the strip needs. The build must check that no screen draws there |
| Track number, name | 10, 26 and 12 px after it | 2x, DIM and TEXT: the selected track, to x 271, cut by the Mix page's rule |
| Track's color | 10, 44, 260, 4 | Track color, 3/5 of it when the engine wouldn't play the track |
| Why it is silent | 10, 59 | 2x: `MUTED`, `CLIP OFF` (AMBER), `OTHER SOLO` (BLUE), as on the Device page. Nothing when it sounds |
| Master panel | x 690 to 949, y 26 to 121 | Section 2 |
| Key names | X+2, 140, 116, 20, eight of them | Section 4 |

- The WAV take's tag keeps its place, x 0-151, y 0-19, and its banner still goes over everything.
- With no song: no track and no Master panel. With no track selected: no track.
- What changes is drawn at most 10 times a second, as on the pages; the OLED picture as now.

## 2. The Master knob: the song's volume

Eric decided: **outside menus and browsers Master is the song's volume.** What it did there moves to Shift + Master.
Until now it was the Deluge's select knob everywhere, so in song view a turn to the right launched the next section, or stopped everything.

### What it does

| Where | Master | Shift + Master |
|---|---|---|
| Song view, Performance view | Song volume | While playing: the next section, or once something is armed, how many loops until then |
| Arranger | Song volume | The loops until a launch into the arrangement, while one is armed; else nothing |
| A synth's or kit's clip, Note view | Song volume | The next or previous preset |
| A MIDI or CV clip | Song volume | The channel |
| An audio clip | Song volume | The audio track's mode |
| The automation view | Song volume | Which parameter (see the question in section 6) |
| **A menu, a browser, a question, a song being loaded** | The Deluge's select, as now | The same, with the Deluge's Shift |
| **A pad, or a button the Deluge knows, is held** | The Deluge's select, as now | The same, with the Deluge's Shift |

- **Shift + Master is the Deluge's plain select turn**: the engine must not see Shift with it (`ShiftUsed`, and Shift lifted around the turn, as
  Shift + Device does). Otherwise the automation view would jump five parameters at a time, and an audio clip would change
  its track instead of its mode. That last gesture, Shift + select in an audio clip, has no place on the Push after this.
- **The firmware's thread decides which it is**, not the surface: the turn is one command with its steps, and at the moment it is
  taken the engine looks whether the root view is up with no UI mode. A turn right after Browse must scroll the list even if
  the surface hasn't heard yet that the browser is open.
- **"Held" excludes Shift and the Push's own buttons** (Mute, Solo, Delete, Setup, Mix, Device): with one of those Master stays the volume.
- **Pressing Master is unchanged** everywhere: it opens and confirms menus.
- **The volume** is the song's own volume parameter (`params::UNPATCHED_VOLUME` of `Song::paramManager`), through the parameter-edit seam. So it is saved with the
  song and undo takes a turn back. It isn't the EVO 4's level, and a loaded song brings its own.
- **Speed**: the Mix page's, two knob positions for three steps, 0.9 of a turn from end to end. Shift + Master keeps the Deluge's 8 steps a detent.
- No Deluge popup is raised: the value is in the panel or the box below.

### Where it shows: the OLED view

![Volume turned](push-everyday/volume-turned.png)

| Element | x, y, w, h | Rule |
|---|---|---|
| Label | 690, 26 | 2x, DIM: `MASTER`, or `SHIFT + MASTER` while Shift is held |
| What it does | 690, 46 | 2x, WHITE: `SONG VOLUME`. While Master is touched or turned: black on a WHITE box 686, 43, 138, 20 |
| Value | 690, 70 | 3x, WHITE: 0 to 50, as the Deluge numbers it and as the Mix page numbers the tracks |
| Bar | 740, 74, 200, 12 | TROUGH with DIM ends, TEXT fill, WHITE pointer 3 px wide and 16 high in a 2 px black gap |
| What Shift would do | 690, 108 | 2x, DIM: `SHIFT: NEXT SECTION`, `SHIFT: PRESET`, `SHIFT: CHANNEL`, `SHIFT: MODE`, `SHIFT: PARAMETER`. Nothing where it does nothing, song view while stopped included |

The panel is always there, so the volume can be read without touching anything. In a menu or browser, or with a pad or button held, the
panel says `SELECT` at 3x (690, 49), and under it (690, 84, DIM) `PRESS: OPEN` in a list or `FOR WHAT YOU HOLD`
([browser](push-everyday/browser.png), [pad-held](push-everyday/pad-held.png)).

### Shift + Master says what it will do, before it does

Holding Shift is enough: the panel changes at once, and nothing happens until the knob turns.

![Shift in song view, on the last section](push-everyday/shift-stop-all.png)

| Then | 3x, at 690, 49 | 2x DIM, at 690, 84 |
|---|---|---|
| A section follows, with clips in it | `SECTION 3` | `WHEN THE LOOP ENDS` |
| None follows, or it has no clip, so everything would stop | `STOP ALL`, black on a RED box 27 high | `NO SECTION AFTER 4` |
| Something is armed already | `2 LOOPS`, the number the knob changes | `THEN SECTION 3`, or `THEN STOP ALL` |
| A clip | `PRESET`, `CHANNEL`, `MODE`, `PARAMETER` | `CAN'T BE UNDONE` for a preset or a channel: the Deluge clears its undo history there |
| Nothing to do (song view stopped, solo on, sections mixed) | `NOTHING NOW` | `PLAY FIRST`, or `NO ONE SECTION PLAYS` |

A section is numbered from 1 in the Deluge's order. The build must take the answer from the same search the launch
uses (`Session::armNextSection()`, which differs in rows and grid layout), without arming anything, so the word can't be wrong.

### Where it shows: the Mix and Device pages

![Mix page, volume turned](push-everyday/mix-volume.png)

One box at the right end of the top strip, the end the Master knob is at: 842, 0, 116, 20, text 2x centered at y 3. It covers the bank (`9-16/24`) while it shows.

| When | Box |
|---|---|
| Master touched or turned, until 1.5 s after the last of either | WHITE, black text: `VOL 31` |
| Shift held, where Shift + Master does something | 1 px WHITE frame, white text: `SECTION 3` (from 10 on `SECT 10`), `2 LOOPS`, `PRESET`, `CHANNEL`, `MODE`, `PARAM` |
| Shift held, and a turn would stop everything | RED, black text: `STOP ALL` |
| A menu, or a pad or button held | None: the OLED dock shows what select changes |

At rest there is nothing: these pages are full, and the OLED view teaches it.

### How the change is learned

The habit to unlearn is turning Master for the next section or preset. A turn that expects one now moves the volume by a little (8 steps are 5 of
128 positions), and the panel or box lights with `SONG VOLUME` or `VOL` under the eyes. The line `SHIFT: NEXT SECTION` stands beside it at all times on
the OLED view. There is no start-up message or tutorial: it would be read once, on the wrong day. `docs/push-first-evening.md` lines 5 and 9 and the
manual's Encoders table change with the build.

## 3. Mute and Solo: a tap, and everywhere

Today they work only held, and only on the Mix and Device pages.

| Gesture | What it does, on every page and view |
|---|---|
| **Tap Mute** (pressed and let go within 0.4 s, no lower key between) | Mutes the selected track, or takes it back |
| **Tap Solo** | Solos the selected track, or takes it back |
| Hold Mute or Solo, press a lower key | That key's track, as on the Mix page now |
| Held past 0.4 s and let go without a key | Nothing: the way out after changing one's mind |
| Shift + Mute | Latches Mute, as now. While latched a tap of Mute only ends the latch |

- **It acts on the release.** Only then is it known that it was a tap. What a mute does is unchanged: in Session the track's clip goes off or on at once, in
  the Arranger the track is muted; Mute on a soloed track ends the solo.
- **It shows**: the track's silence word under its name on the OLED view, the dimmed strip on the Mix page, the preset's place on the Device page.

![A tap of Mute in song view](push-everyday/mute-tapped.png)

- **With no track selected** a tap does nothing, and the two buttons still work held.

**Held where the display is the OLED's picture**, the strip below turns into the Mix page's eight name keys, for the same window of tracks, and the panel on
the left says what a press does: `MUTE` in an AMBER box or `SOLO` in a BLUE one (text 10, 59; box 4 px wider on each side, y 56, h 20), and
`PRESS A TRACK BELOW` (2x, WHITE, 10, 84). The OLED picture stays. It comes at once with the press, also for a tap: that is 0.4 s at most, and waiting would make a hold feel slow.

![Mute held in song view](push-everyday/mute-held.png)

- Meanwhile the lower buttons are the tracks', with the Mix page's lights, and don't reach the Deluge. A lower button pressed before Mute is still the Deluge's
  until it is let go.
- It works with a menu open and with a pad held: neither muting nor soloing needs the view.

| Button | Light, on every page |
|---|---|
| Mute (60) | 123 (light gray). Bright amber while held or latched, and when a tap would take the selected track's mute (or its clip's off) back |
| Solo (61) | 123. Bright blue while held, and when the selected track is soloed |

So Mute's light answers for the selected track, as on Ableton's Push. Whether it is held is on the display.

## 4. Names for the eight lower keys

Off the Mix and Device pages the buttons below the display are eight Deluge buttons whose names stand nowhere on the Push. Now they stand over them.

![A synth clip](push-everyday/clip-view.png)

| Key | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Name | `PRESS 1` | `PRESS 2` | `SYNTH` | `KIT` | `MIDI` | `CV` | `PRESS X` | `PRESS Y` |
| Is | Encoder 1's push (upper gold knob) | Encoder 2's push (lower) | SYNTH | KIT | MIDI | CV | Encoder 7's push (X knob) | Encoder 8's push (Y knob) |

`PRESS`, because the Push's encoders can't be pressed and these stand in for it; `X` and `Y` are the Device page's `SCROLL X` and `SCROLL Y`.

| State | Key | When |
|---|---|---|
| Available | 1 px DIM frame, white text | The button is dim |
| Acting | Filled WHITE, black text | The button is bright: SYNTH, KIT, MIDI, CV while the Deluge's light is lit, the four pushes while held |

- **The key and its button always agree**: both come from the same value (`Core::ledValue()`), a Deluge blink included.
- They look like the pages' name keys, but white where those have a track's color, so a row of tracks and a row of functions can't be mistaken for each other.
- **Honest limit**: the frame says the button reaches the Deluge, not that it does something here. SYNTH in song view with nothing held does nothing.
  The surface can't tell (push-button-leds.md, section 1.1), and the light has the same limit.
- While Mute or Solo is held the tracks' names take the strip (section 3). In a menu whose items the four type buttons choose, the names stay the buttons' own.
- **The buttons above the display get no names here**: they are the Deluge's mute or status column in its colors, and the display has no room over them beside
  the OLED picture.

## 5. Loading a song over changes that aren't saved

Pressing Master on a song in the browser replaces the one that is loaded, playing or not. If it has changed since it was loaded or saved, the Push asks, once.

![The question](push-everyday/load-question.png)

| Element | x, y, w, h | Rule |
|---|---|---|
| Title | centered, y 14 | 3x, WHITE: `NIGHT BUS ISN'T SAVED`, the name cut to 24 characters. For a song never saved: `THIS SONG ISN'T SAVED` |
| Why | centered, y 48 | 2x, TEXT: `IT HAS CHANGED SINCE IT WAS LOADED OR SAVED`; never saved: `IT HAS NO FILE YET` |
| What comes | centered, y 70 | 2x, DIM: `TO LOAD: FOUR ENGINES` |
| Consequences | centered over the first and second key, y 118 | 2x: `AS NIGHT BUS 2`, TEXT; `THE CHANGES ARE LOST`, RED |
| Keys | x 2, 362 and 722; y 140, 236 x 20 | `SAVE, THEN LOAD`, `LOAD ANYWAY`, `CANCEL`. The one Master would press: WHITE fill. The others: DIM frame |

| Choice | How | What happens |
|---|---|---|
| **Save, then load** | Lower button 1 or 2, or press Master | Saves under the next free name, then loads |
| **Load anyway** | Lower button 4 or 5, or turn Master to it and press | Loads |
| **Cancel** | Lower button 7 or 8, or Undo, or turn and press | Back in the browser on the same song. Nothing has changed |

- **It asks when a song is chosen, not when Browse is pressed.** Looking at the list costs nothing.
- **Once**: after Save it goes on to load without another press or question.
- **Save never overwrites.** It takes the name the Deluge itself fills in when New is pressed, which is a free one (the build checks that again before writing), and the question shows it. So there is no
  second question ("Overwrite?") and no typing, and the file on the card stays as it was.
- **Save is the first choice**, so a second press of Master by habit saves too much, never too little.
- **If saving fails, nothing is loaded.** The question stays with the reason as its title, such as `NOT SAVED: THE CARD IS FULL`
  ([load-save-failed](push-everyday/load-save-failed.png)). Overdubs still pending refuse a save too; then the title is `NOT SAVED: OVERDUBS PENDING`.
- **The song plays on** while it asks and while it saves. The new song starts as it does now: at the end of the loop, or at once if stopped.
- The six buttons that choose are lit (122 for the chosen pair, 123 for the others), lower 3 and 6 are dark. The pads do nothing meanwhile.
- **The HDMI screen** shows the Deluge's own menu with the same three choices, since a menu is what it is in the engine.
- **What doesn't ask**: loading a preset, kit or sample; the start song at switch-on; the Deluge's own move to the next song in a list. New song (Shift + Browse) has
  the Deluge's own question, `Clear song?`, already. Asking there in the same words is worth doing next.

### What the engine has to know

**Whether the song has changed.** The firmware has no such mark. The undo history can't stand in for it: `ActionLogger::getNewAction()` gives nothing for an edit
made in a menu, and loading a preset, among others, empties the history. So it needs a mark of its own, `songChanged`:

| | |
|---|---|
| **Cleared** | When a song has finished loading, when a new one is made, and when a save has succeeded |
| **Set** | By anything that would make the saved file differ: an undoable action (`ActionLogger`), a sound edited (`Instrument::beenEdited()`), a value changed in the sound editor or the song's menus, a clip or track made, deleted, moved, recorded, muted or launched, tempo, swing, scale, song volume |
| **Not set** | By looking: scrolling, zooming, changing view or selection, though the file holds these too; by playing; by automation as it plays |
| **After an undo** | Still set. Comparing with the start isn't worth it for one press |

**If in doubt, set it.** A question too many costs one press; one too few costs an evening. The song's volume counts, so an evening with the Master knob ends in the question. That is
right, since the file would differ, and the answer is one press.

**The test that keeps it honest:** the engine's tests can save a song to memory before and after each kind of edit. Wherever the two files differ in more than the view's
own fields, the mark must be set. Run over the stress test's gestures, that finds the hook that was forgotten.

| Also needed | State |
|---|---|
| The question, in `LoadSongUI` before `performLoad()`, as a `ContextMenu` with three options | An engine patch. `performLoad()` deletes the old song at once when stopped, so it must come before the call. The Deluge's hold-to-launch (Master kept down, the load armed on release) works as now when nothing asks; after the question it is as if let go |
| A save under the next free name, called from there, that says whether it worked | `SaveSongUI::performSave()` works on its own open UI; it needs a way in for a given name. `false` also means that it opened a question, so its result isn't enough |
| The question, its names and the choice, in the snapshot | Missing |
| A command for each choice | Missing |

For sections 2 to 4 the snapshot needs: the song's volume; whether select is a menu's, a held thing's or free; what Shift + Master would do (kind, section, loops, stop); and the
selected track's muted, soloed and off, which it has. New commands: turn Master, and `SwitchTrack` for the selected track instead of a strip. Master's touch is note 8.

## 6. Open question for Eric

**In the automation view, should Master stay the parameter chooser?** There it is the main way to move between parameters, more than a preset or section is
elsewhere. *Recommendation: no, the same rule everywhere*: volume, and Shift + Master chooses the parameter, which the panel says. A knob that is the volume in all views but
one is a trap in the dark. If Shift + Master proves too slow there, this one view can go back to select without touching the rest.

## 7. In what order to build

Each stands alone: the frame of the OLED view with the key names (1, 4); Mute and Solo (3); Master (2), which wants the panel first; the question before a load
(5), the only one with an engine patch, and the one that saves work from being lost.

| Case | Picture |
|---|---|
| Song view at rest; volume turned | [song-view](push-everyday/song-view.png), [volume-turned](push-everyday/volume-turned.png) |
| Shift held in song view: a section, stop, armed | [shift-section](push-everyday/shift-section.png), [shift-stop-all](push-everyday/shift-stop-all.png), [shift-armed](push-everyday/shift-armed.png) |
| A clip, and Shift held there | [clip-view](push-everyday/clip-view.png), [shift-preset](push-everyday/shift-preset.png) |
| Select stays: a pad held, a browser | [pad-held](push-everyday/pad-held.png), [browser](push-everyday/browser.png) |
| Mute held, Solo held, Mute tapped | [mute-held](push-everyday/mute-held.png), [solo-held](push-everyday/solo-held.png), [mute-tapped](push-everyday/mute-tapped.png) |
| The box on the Mix and Device pages | [mix-volume](push-everyday/mix-volume.png), [mix-shift-section](push-everyday/mix-shift-section.png), [mix-shift-stop-all](push-everyday/mix-shift-stop-all.png), [device-volume](push-everyday/device-volume.png) |
| Loading over changes | [load-question](push-everyday/load-question.png), [load-save-failed](push-everyday/load-save-failed.png) |
