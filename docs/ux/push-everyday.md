# The Push all evening: Master, Mute and Solo, the lower keys, and loading a song

The build design for four things the walk through an evening on the Push found (`docs/push-first-evening.md`): the Master knob does something
unexpected, Mute and Solo work on two pages only, the eight keys under the display have no names, and loading a song
throws the last one away without a word. It is a sister of [the Mix page](push-mix-page.md) and [the Device
page](push-device-page.md): same grid, font, colors and name keys. **Built so far: the frame round the OLED
(section 1), the Master knob (section 2), Mute and Solo (section 3), and loading a song (section 5). Nothing here is tried on a real Push 2.**

![All cases at 2x](push-everyday/contact-sheet-2x.png)

The pictures are made by [push_everyday.py](push_everyday.py) (standard library only); `push_everyday_test.py` checks the
rules, and `push_everyday_reference.py` turns those of the frame into the numbers the C++ view is compared with (`push_oled_view_tests.cpp`). The Deluge's own OLED picture in them is a stand-in, but for three real frames of the firmware's (section 1). If this text and a picture disagree, this text is right.

## 1. The OLED view gets a frame

Off the Mix and Device pages the display shows the Deluge's OLED at 3x with black on both sides. Those sides and a strip below now say
what the Push's own controls do. All four parts of this design use them.

![Song view](push-everyday/song-view.png)

| Element | x, y, w, h | Rule |
|---|---|---|
| OLED picture | 288, 3, 384, 132 | 3x, as now: the OLED's rows 4 to 47. Rows 0 to 3 are left out while they are black, which gives the strip its room |
| OLED picture, whole | 288, 0, 384, 144 | With anything lit in rows 0 to 3: all 48 rows, and **the strip is hidden meanwhile**, its buttons and their lights unchanged |
| Track number, name | 10, 26 and 12 px after it | 2x, DIM and TEXT: the selected track, to x 271, cut by the Mix page's rule |
| Track's color | 10, 44, 260, 4 | Track color, 3/5 of it when the engine wouldn't play the track |
| Why it is silent | 10, 59 | 2x: `MUTED`, `CLIP OFF` (AMBER), `OTHER SOLO` (BLUE), as on the Device page. Nothing when it sounds |
| Master panel | x 690 to 949, y 26 to 121 | Section 2 |
| Key names | X+2, 140, 116, 20, eight of them | Section 4 |

The firmware's layouts begin at row 5 (`OLED_MAIN_TOPMOST_PIXEL`: the rows above are behind a Deluge's bezel), but some frames reach higher. A context menu has its border on
row 4 (`ContextMenu::renderOLED()`), and a popup of four lines starts at row 0, one of five at row 1 (`OLED::setupPopup()`). So the picture decides, frame by frame, and
nothing the firmware draws is ever cut. These three are real frames, drawn by the firmware in a throwaway test on the headless engine and kept as hex (`push-everyday/oled/`; the popup's words are the test's):

![A full horizontal menu](push-everyday/oled-horizontal-menu.png)
![A context menu, its border on row 4](push-everyday/oled-context-menu.png)
![A popup of four lines: all rows, no strip](push-everyday/oled-popup.png)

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
| The automation view | Song volume | Which parameter |
| **A menu, a browser, a question, a song being loaded** | The Deluge's select, as now | The same, with the Deluge's Shift |
| **A playing pad in Note view is held** | Song volume: it is a note, not a hold | Nothing until the pads are let go |
| **Any other pad, or a button the Deluge knows, is held** | The Deluge's select, as now | The same, with the Deluge's Shift |

- **Shift + Master is the Deluge's plain select turn**: the engine must not see Shift with it (`ShiftUsed`, and Shift lifted around the turn, as
  Shift + Device does). Otherwise the automation view would jump five parameters at a time, and an audio clip would change
  its track instead of its mode. That last gesture, Shift + select in an audio clip, has no place on the Push after this.
- **The firmware's thread decides which it is**, not the surface: the turn is one command with its steps, and at the moment it is
  taken the engine looks whether the root view is up with no UI mode, or with only Note view's playing pads held. A turn right after Browse must scroll the list even if
  the surface hasn't heard yet that the browser is open.
- **What Master was scrolling doesn't spill into the volume.** When a browser, a menu or a load closes, its steps are dropped until the finger lifts from it (touch
  note 8) or it has rested for 0.3 s. Choosing a song with one last flick must not turn the next one up.
- **"Held" excludes Shift and the Push's own buttons** (Mute, Solo, Delete, Setup, Mix, Device): with one of those Master stays the volume.
- **Pressing Master is unchanged** everywhere: it opens and confirms menus.
- **The volume** is the song's own volume parameter (`params::UNPATCHED_VOLUME` of `Song::paramManager`), through the parameter-edit seam. So it is saved with the
  song and undo takes a turn back. It isn't the audio interface's level, and a loaded song brings its own.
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
panel says `SELECT` at 3x (690, 49), and under it (690, 84, DIM) `PRESS: LOAD` on a file (`PRESS: SAVE` in a browser that saves, also for a new name), `PRESS: OPEN` on a
folder or a menu's item that a press opens (nothing on a toggle or a value), `PRESS: CHOOSE` in a question or a list of choices (`ContextMenu`, such as CLEAR SONG?), or `FOR WHAT YOU HOLD` ([browser](push-everyday/browser.png), [browser-folder](push-everyday/browser-folder.png), [oled-context-menu](push-everyday/oled-context-menu.png), [pad-held](push-everyday/pad-held.png)).

### Shift + Master says what it will do, before it does

Holding Shift is enough: the panel changes at once, and nothing happens until the knob turns.

![Shift in song view, on the last section](push-everyday/shift-stop-all.png)

| Then | 3x, at 690, 49 | 2x DIM, at 690, 84 |
|---|---|---|
| A section follows, with clips in it | `SECTION 3` | `WHEN THE LOOP ENDS` |
| None follows, or it has no clip, so everything would stop | `STOP ALL`, RED in a 1 px RED frame, 27 high. **Filled RED, black text, once Master is touched**: the finger is on it now | `NO SECTION AFTER 4` |
| Something is armed already | `2 LOOPS`, the number the knob changes | `THEN SECTION 3`, or `THEN STOP ALL` |
| A clip | `PRESET`, `CHANNEL`, `MODE`, `PARAMETER` | `CAN'T BE UNDONE`, in AMBER, for a preset or a channel: the Deluge clears its undo history there |
| Nothing to do (song view stopped, solo on, sections mixed) | `NOTHING NOW` | `PLAY FIRST`, or `NO ONE SECTION PLAYS` |
| Note view with playing pads held | `NOTHING NOW` | `LET GO OF THE PADS` |

A section is numbered from 1 in the Deluge's order. The build must take the answer from the same search the launch
uses (`Session::armNextSection()`, which differs in rows and grid layout), without arming anything, so the word can't be wrong.

### Where it shows: the Mix and Device pages

![Mix page, volume turned](push-everyday/mix-volume.png)

One box at the right end of the top strip, the end the Master knob is at. The volume's, 842, 0, 116, 20, covers the bank (`9-16/24`) while it shows. Shift's is wider, 722, 0, 236, 20, and
covers the BPM too, only while Shift is held. Text 2x, centered, y 3.

| When | Box |
|---|---|
| Master touched or turned, until 1.5 s after the last of either | WHITE, black text: `SONG 31`. Not `VOL`: on the Mix page VOLUME is the tracks' |
| Shift held, where Shift + Master does something | 1 px WHITE frame, white text: `MASTER: SECTION 3`, `MASTER: 2 LOOPS`, `MASTER: PRESET`, `MASTER: CHANNEL`, `MASTER: MODE`, `MASTER: PARAMETER` |
| The same, Master touched | WHITE, black text |
| Shift held, and a turn would stop everything | 1 px RED frame, red text: `MASTER: STOP ALL`. RED, black text, once Master is touched |
| A menu, or a pad or button held | None: the OLED dock shows what select changes |

At rest there is nothing: these pages are full, and the OLED view teaches it.

### How the change is learned

The habit to unlearn is turning Master for the next section or preset. A turn that expects one now moves the volume by a little (8 steps are 5 of
128 positions), and the panel or box lights with `SONG VOLUME` or `SONG` under the eyes. The line `SHIFT: NEXT SECTION` stands beside it at all times on
the OLED view. There is no tutorial at the start: it would be read once, on the wrong day (the start screen, section 8, says only what this is). `docs/push-first-evening.md` lines 5, 7, 9 and 20 and the
manual's Encoders table change with the build.

## 3. Mute and Solo: a tap, and everywhere

Today they work only held, and only on the Mix and Device pages.

| Gesture | What it does, on every page and view |
|---|---|
| **Tap Mute** (pressed and let go within 0.4 s, no lower key between) | Mutes the selected track, or takes it back |
| **Tap Solo** | Solos the selected track, or takes it back |
| Hold Mute or Solo, press a lower key | That key's track, as on the Mix page now |
| Held past 0.4 s and let go without a key | Nothing: the way out after changing one's mind |
| Any lower key pressed meanwhile, a dark one too | No tap any more: the hand went for a key and missed |
| Shift + Mute | Latches Mute, as now. While latched a tap of Mute only ends the latch |

- **It acts on the release.** Only then is it known that it was a tap. What a mute does is unchanged: in Session the track's clip goes off or on at once, in
  the Arranger the track is muted; Mute on a soloed track ends the solo.
- **It shows**: the track's silence word under its name on the OLED view, the dimmed strip on the Mix page, the preset's place on the Device page.

![A tap of Mute in song view](push-everyday/mute-tapped.png)

- **A tap of Mute on a track whose clip is off starts it at once**, in the middle of the loop, so the display says so before the finger lifts: `START NOW`.
- **With no track selected** a tap does nothing, and the two buttons still work held.

**Held where the display is the OLED's picture**, the strip below turns into the Mix page's eight name keys, for the same window of tracks, and the panel on
the left says what a press does: `MUTE` in an AMBER box or `SOLO` in a BLUE one (text 10, 59; box 4 px wider on each side, y 56, h 20), and
`PRESS A TRACK BELOW` (2x, WHITE, 10, 84). Under it (2x, DIM, 10, 104) it says what letting go does. The OLED picture stays. It comes at once with the press, also for a tap: that is 0.4 s at most, and waiting would make a hold feel slow.

![Mute held in song view](push-everyday/mute-held.png)

| Letting go now | Line at y 104 |
|---|---|
| Is a tap | `TAP: T17 SOUNDTRACK`, its target, at most 16 characters |
| Is a tap of Mute, and the track's clip is off | `TAP: START NOW` ([mute-held-clip-off](push-everyday/mute-held-clip-off.png)) |
| Is no tap any more: 0.4 s are over, or a lower key was pressed | `LET GO: NOTHING` ([mute-held-late](push-everyday/mute-held-late.png)) |

**On the Mix and Device pages** the target is its name key: WHITE with black text for as long as letting go is a tap, then as before. It says `START NOW` where a tap would start the clip
([mix-mute-held](push-everyday/mix-mute-held.png), [device-mute-clip-off](push-everyday/device-mute-clip-off.png)). With the target outside the window of eight, no key lights.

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
| Name | `KNOB 1` | `KNOB 2` | `SYNTH` | `KIT` | `MIDI` | `CV` | `KNOB X` | `KNOB Y` |
| Is | Encoder 1's push (upper gold knob) | Encoder 2's push (lower) | SYNTH | KIT | MIDI | CV | Encoder 7's push (X knob) | Encoder 8's push (Y knob) |

The Push's encoders can't be pressed, so these buttons are the press of the Deluge's knobs; `X` and `Y` are the Device page's `SCROLL X` and `SCROLL Y`.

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

Pressing Master on a song in the browser replaces the one that is loaded, playing or not. If work in it isn't saved, the Push asks, once.

![The question](push-everyday/load-question.png)

| Element | x, y, w, h | Rule |
|---|---|---|
| Title | centered, y 14 | 3x, WHITE: `NIGHT BUS ISN'T SAVED`, the name cut to 24 characters. For a song never saved: `THIS SONG ISN'T SAVED` |
| Why | centered, y 48 | 2x, TEXT: `IT HAS CHANGED SINCE IT WAS LOADED OR SAVED`; never saved: `IT HAS NO FILE YET` |
| What comes | centered, y 70 | 2x, DIM: `TO LOAD: FOUR ENGINES` |
| Consequences | centered over the first and second key, y 118 | 2x: `AS NIGHT BUS 2`, TEXT; `LOSES THE CHANGES`, RED |
| Keys | x 2, 362 and 722; y 140, 236 x 20 | `SAVE, THEN LOAD`, `LOAD ANYWAY`, `CANCEL`. The one Master would press: WHITE fill. The others: DIM frame |

| Choice | How | What happens |
|---|---|---|
| **Save, then load** | Lower button 1 or 2, or press Master | Saves under the next free name, then loads |
| **Load anyway** | Lower button 4 or 5, or turn Master to it and press | Loads |
| **Cancel** | Lower button 7 or 8, or Undo, or turn and press | Back in the browser on the same song. Nothing has changed |

- **It asks when a song is chosen, not when Browse opens the list.** Looking costs nothing. In the list Browse also loads the chosen song (the Deluge's LOAD), so it asks too.
- **A hand still moving doesn't answer.** As the question opens, Master's turns are ignored until the finger lifts or it rests for 0.3 s, and presses of Master and
  Browse for 0.4 s. Browse does nothing in the question afterward either. Turning stops at the first and last choice; it doesn't wrap from CANCEL to SAVE.
- **Once**: after Save it goes on to load without another press or question.
- **Save never overwrites.** It takes the name the Deluge itself fills in when New is pressed, which is a free one (the build checks that again before writing), and the question shows it. So there is no
  second question ("Overwrite?") and no typing, and the file on the card stays as it was.
- **Save is the first choice**, so a second press of Master by habit saves too much, never too little.
- **If saving fails, nothing is loaded.** The question stays with the reason as its title, `NOT SAVED: CHECK THE CARD` (the firmware doesn't tell which failure it was), and **CANCEL is now the first choice**: a press by habit changes nothing
  ([load-save-failed](push-everyday/load-save-failed.png)). Overdubs still pending refuse a save too; then the title is `NOT SAVED: OVERDUBS PENDING`.
  A song saved while a recording of it couldn't be moved out of `SAMPLES/CLIPS/TEMP` keeps the question open too: `SAVED WITHOUT A RECORDING`.
- **The song plays on** while it asks and while it saves. The new song starts as it does now: at the end of the loop, or at once if stopped.
- The six buttons that choose are lit (122 for the chosen pair, 123 for the others), lower 3 and 6 are dark. The pads do nothing meanwhile.
- **The HDMI screen** shows the Deluge's own menu with the same three choices, since a menu is what it is in the engine.
- **What doesn't ask**: loading a preset, kit or sample; the start song at switch-on; the Deluge's own move to the next song in a list. New song (Shift + Browse) has
  the Deluge's own question, `Clear song?`, which stays while no work is unsaved. With work unsaved this display takes its place, with
  `FOR A NEW SONG` for what comes and `SAVE, THEN NEW`, `NEW ANYWAY`, `CANCEL` on the keys; then `SAVING NIGHT BUS 2`, `THEN A NEW SONG`, and `NEW SONG`.

### While it saves, loads and waits

![Waiting for the loop's end](push-everyday/load-armed.png)

Three screens in the question's place, with no keys. Title 3x WHITE centered at y 34, then 2x centered at y 74 (TEXT), 98 (DIM) and 122 (AMBER).

| While | Title | Lines |
|---|---|---|
| Saving | `SAVING NIGHT BUS 2` | `THEN LOADING FOUR ENGINES` |
| Loading | `LOADING FOUR ENGINES` | `NIGHT BUS PLAYS ON`, if it does |
| Loaded, waiting for the loop's end | `FOUR ENGINES` | `STARTS IN 2 LOOPS`; `TURN MASTER: MORE OR FEWER`, which the Deluge does here; `CHANGES FROM HERE ARE LOST` |

The last line matters because the old song still plays and can still be played with, and the question isn't asked again. The first two and the third come for every song load, asked or not.

### What the engine has to know

**Whether the song has changed, and in which way.** The firmware has no such mark. The undo history can't stand in for it: `ActionLogger::getNewAction()` gives nothing for an edit
made in a menu, and loading a preset, among others, empties the history. So it needs marks of its own, two of them, because playing a song also changes what a save would write:

| Mark | Set by | What it does |
|---|---|---|
| **Work** | Notes, automation (recorded song volume or tempo automation too), sounds and presets, the song's menus, a track's volume or pan, a clip or track made, deleted, moved or recorded, the arrangement, scale, swing | **Asks** |
| **Performance** | Clips switched on or off (launches, mutes in Session), a track's mute in the Arranger, solo, a row muted inside a clip (a kit's drum, say: Eric's decision, 2026-12-26; pinned by `SongChanges.LaunchesMutesTheSongsVolumeAndTempoArePerformance`, "a row muted"), the song's volume, tempo | **Never asks** |

Without the second, every evening would end in a question about nothing but the Master knob, and a question that always comes is one nobody reads.

With performance alone unsaved, the song browser's left panel says it, for whoever wants to keep the state: `NOT SAVED:` (2x, TEXT, 10, 84) and under it (10, 104) those of `MUTES`, `VOLUME`, `TEMPO` that changed.
`MUTES` stands for clips, mutes and solos.

![Only the performance isn't saved](push-everyday/browser-not-saved.png)

| | |
|---|---|
| **Both cleared** | When a song has finished loading, when a new one is made, and when a save has succeeded |
| **Neither set** | By looking: scrolling, zooming, changing view or selection, though the file holds these too; by playing; by automation as it plays |
| **After an undo** | Still set. Comparing with the start isn't worth it for one press |

**If it isn't clear which, it is work.** A question too many costs one press; one too few costs an evening.

**The test that keeps it honest:** the engine's tests can save a song to memory before and after each kind of edit. Wherever the two files differ in more than the view's
own fields, a mark must be set, and in more than the performance's fields, the work mark. Run over the stress test's gestures, that finds the hook that was forgotten.

| Also needed | State |
|---|---|
| The question, in `LoadSongUI` before `performLoad()`, as a `ContextMenu` with three options | An engine patch. `performLoad()` deletes the old song at once when stopped, so it must come before the call. The Deluge's hold-to-launch (Master kept down, the load armed on release) works as now when nothing asks; after the question it is as if let go |
| A save under the next free name, called from there, that says whether it worked | `SaveSongUI::performSave()` works on its own open UI; it needs a way in for a given name. `false` also means that it opened a question, so its result isn't enough |
| The question, its names and the choice, in the snapshot | Missing |
| A command for each choice | Missing |

For sections 2 to 4 the snapshot needs: the song's volume; whether select is a menu's, a held thing's or free; what Shift + Master would do (kind, section, loops, stop); and the
selected track's muted, soloed and off, which it has; the two marks and what performance changed; and what a load is doing, with the loops left. New commands: turn Master, and `SwitchTrack` for the selected track instead of a strip. Master's touch is note 8.

## 6. Decided on the way

**The automation view follows the same rule**: Master is the song's volume there too, and Shift + Master picks the parameter ([shift-parameter](push-everyday/shift-parameter.png)). It is the view where select is used
most, but a knob that is the volume in all views but one is a trap in the dark.

No question is open.

## 7. In what order to build

Each stands alone: the frame of the OLED view with the key names (1, 4); Mute and Solo (3); Master (2), which wants the panel first; the question before a load
(5), the only one with an engine patch, and the one that saves work from being lost.

| Case | Picture |
|---|---|
| Song view at rest; volume turned | [song-view](push-everyday/song-view.png), [volume-turned](push-everyday/volume-turned.png) |
| Shift held in song view: a section, stop, stop with Master touched, armed | [shift-section](push-everyday/shift-section.png), [shift-stop-all](push-everyday/shift-stop-all.png), [shift-stop-all-touched](push-everyday/shift-stop-all-touched.png), [shift-armed](push-everyday/shift-armed.png) |
| A clip, and Shift held there | [clip-view](push-everyday/clip-view.png), [shift-preset](push-everyday/shift-preset.png) |
| Note view, playing pads and Shift held; the automation view | [note-pads-held](push-everyday/note-pads-held.png), [shift-parameter](push-everyday/shift-parameter.png) |
| Select stays: a pad held, a browser on a song, on a folder, with performance unsaved | [pad-held](push-everyday/pad-held.png), [browser](push-everyday/browser.png), [browser-folder](push-everyday/browser-folder.png), [browser-not-saved](push-everyday/browser-not-saved.png) |
| Mute held, for longer, on a clip that is off; Solo held; Mute tapped | [mute-held](push-everyday/mute-held.png), [mute-held-late](push-everyday/mute-held-late.png), [mute-held-clip-off](push-everyday/mute-held-clip-off.png), [solo-held](push-everyday/solo-held.png), [mute-tapped](push-everyday/mute-tapped.png) |
| The box on the Mix and Device pages | [mix-volume](push-everyday/mix-volume.png), [mix-shift-section](push-everyday/mix-shift-section.png), [mix-shift-stop-all](push-everyday/mix-shift-stop-all.png), [mix-shift-stop-all-touched](push-everyday/mix-shift-stop-all-touched.png), [device-volume](push-everyday/device-volume.png) |
| Mute held on those pages | [mix-mute-held](push-everyday/mix-mute-held.png), [device-mute-clip-off](push-everyday/device-mute-clip-off.png) |
| Loading over changes | [load-question](push-everyday/load-question.png), [load-save-failed](push-everyday/load-save-failed.png), [load-saving](push-everyday/load-saving.png), [load-loading](push-everyday/load-loading.png), [load-armed](push-everyday/load-armed.png) |
| Real frames of the firmware's | [oled-horizontal-menu](push-everyday/oled-horizontal-menu.png), [oled-context-menu](push-everyday/oled-context-menu.png), [oled-popup](push-everyday/oled-popup.png) |

## 8. The start screen

![The start screen](push-everyday/start.png)

What this is and which build, for whoever switches it on. RXL's source asks for it too: the start-up screen must show that the firmware is modified (`deluge/hosted/rxl/NOTICE.md`,
additional term 2; `PIN.md` there says how the rest is met).

| Element | y | Rule |
|---|---|---|
| Name | 10 | 6x, WHITE, centered as all of it: `DELUQ` |
| Build | 62 | 2x, DIM: `BUILD` and the commit's first 8 characters, a `+` after them if the files had changes of their own. **Left out if it isn't known** |
| What it is | 88 | 3x, WHITE: `THE DELUGE FIRMWARE, MODIFIED` |
| RXL | 126 | 2x, TEXT: `RXL: MODIFIED DRUM VOICES, SEE THE MANUAL`. No other maker's name on any screen |

- **From the engine's start until the song is up, and at least 3 s.** An engine that comes up with no song ends it too, after the half second the pages wait before `NO SONG`.
- **Gone at any press, touch or turn on the Push**, which does what it always does, and at a popup or an error of the firmware's.
- A Push plugged in later gets it as it comes, unless something has been pressed before. Plugged in again: no.
- Its picture is one, drawn on the surface's thread. The song's load doesn't wait for it.
- The HDMI screen has the same words: [its section 10](hdmi-mix-page.md).
