# The Device page's settings: a whole drum on the knobs

Eric, 2026-12-25: "I want to be able to edit drum synth sounds on the knobs." [The Device page](push-device-page.md) has a hosted synth's eight live controls. This is the design for
everything else of its sound: the DRUM synth's other params (ten, and five since), how to get to them, and how to go through a kit's sixteen drums without leaving the page. Any drum can then be made from
any other by hand. It is written for DRUM, and the page takes what it shows from the engine, so FM1-8P, the 303 and MINI can use it later.

**The first two builds are built; nothing here has been tried on a real Push 2.** What they settled is at the end of section 8.

![All cases at 2x](push-device-page-2/contact-sheet-2x.png)

The pictures are made by [push_device_page_2.py](push_device_page_2.py) with the Device page's own drawing code and presets of the engine; `push_device_page_2_test.py` checks the rules. If this text and a picture disagree,
this text is right. What isn't said here is as on the Device page.

**It is built in three steps**, and each part below says which it belongs to:

| Build | What |
|---|---|
| **First** | The three pages (sections 1 to 5). The lower keys stay the tracks. Undo for settings from the first day |
| **Second** | The kit's drums on the lower keys (section 6) |
| **Third** | Saving and loading a drum from its key, marks that outlast the song's file, the drum's name and choke group (section 7) |

## 1. Controls and settings (first build)

| | Live controls | Settings |
|---|---|---|
| What | The eight on the first page | The rest of the sound: eleven for DRUM |
| Turned while recording | Recorded as automation | Changed, not recorded |
| With a step held | Written over that step | Nothing |
| Belongs to | The clip: another clip of the kit keeps its own value | The drum: every clip hears the change |
| Saved | With the clip and the preset | With the sound |
| Heard | From the next hit (DRUM) | From the next hit |

**Whose value it is** is the difference one can't see, so the page says it: `THIS CLIP` on MAIN, `ALL CLIPS` on SHAPE and TRIM, in the name's place for 1.5 s. It comes when the page is changed and at the first turn after the
page or the drum has changed, and only if the kit has more than one clip.

![A turn on MAIN](push-device-page-2/this-clip.png)
![A turn on SHAPE](push-device-page-2/all-clips.png)

## 2. Three pages (first build)

![SHAPE](push-device-page-2/shape.png)

| Encoder | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| **MAIN** | PITCH | DROP | DROPTIME | T DECAY | N FILTER | N DECAY | MIX | DRIVE |
| **SHAPE** | WAVE | T ATTACK | VIB RATE | VIB DPTH | FLT TYPE | FLT RES | N ATTACK | CLAP |
| **TRIM** | FINE | CLICK | EQ FREQ | EQ GAIN | N WIDTH | N SLOPE | | LEVEL |

**The tone is on the left and the noise on the right**, on MAIN and on SHAPE. The filter's type and resonance are around the encoder that turns its frequency on MAIN.

**Why a third page for two.** SHAPE's eight are what makes a kick into a cowbell, four of the tone and four of the noise, and they fill it exactly. FINE and LEVEL are left: they don't change what a drum is, only fit it to the song
and to the other drums. On TRIM, FINE is under PITCH's encoder and LEVEL under DRIVE's, so the hand stays where it was. The other ways, weighed:

- *Shift and turn for FINE and LEVEL*: hidden, and LEVEL is wanted for every drum of a kit. Five of the sixteen presets that have a tone are tuned with FINE.
- *Drop one or join two*: with either gone some presets can't be made by hand. Two in one knob (CLAP on N ATTACK's end, say) would hide one of them.
- *Fill TRIM's empty columns*: they were dark at first. Four have been filled since: the EQ peak's two, and the noise's width and slope, N SLOPE under N DECAY's encoder ([first-build-trim](push-device-page-2/first-build-trim.png)). Column 7 is still dark.

### Getting there

**The first three buttons above the display are the pages**, drawn as the Mix page's VOLUME and PAN: MAIN, SHAPE, TRIM. The one shown is filled. The same two fingers that choose what the encoders turn on Mix do it here,
and the keys say that there is more.

- Not Page Left and Right: they move the clip by a bar, and with this page open one still edits the clip.
- Device opens the page on MAIN. The chosen page stays as one goes from drum to drum or track to track, which is how sixteen levels get set in a row. A synth without that page shows MAIN; the choice comes back with the next that has it.
- **A synth with no settings keeps the page as it is today**, without keys. For now that is FM1-8P, the 303 and MINI.
- **A small square after a key's word** says that something on its page isn't the preset's. From MAIN one sees that SHAPE was changed ([main-shape-changed](push-device-page-2/main-shape-changed.png)).

| Button | Light |
|---|---|
| Upper 1 to 3 (102 to 104) | The page shown 122 (white), the others 123 (light gray); 0 for a page the synth doesn't have |
| Upper 4 to 8 | 0. From the second build upper 8 (109) is 123 in a kit of more than eight drums (section 6) |

## 3. The top strip (first build)

| Element | x, y, w, h | Rule |
|---|---|---|
| Page keys | X+2, 0, 116, 20 in columns 1 to 3 | The Mix page's keys. Two for a synth with one page of settings; the names then begin at x 244 |
| A changed page's mark | X+104, 7, 6 x 6 in its key | TEXT, black in the filled key. A square, since the triangle points at a place on a bar |
| Synth | 364, 3 | 2x, WHITE: `DRUM` |
| Preset or drum | 14 px after it, y 3 | 2x, TEXT, to x 593 |
| A notice for a moment (1 to 5 below) | 366, 3; a box from 362, 4 px wider than the words on each side, y 0, h 20 | 2x, in place of synth and name. At most 12 characters, so it ends by x 512 and an alarm stays whole beside it |
| A lasting notice (6 and 7) | 364, 3 | 2x, in place of the synth only. The name stays, 14 px after it, TEXT, cut by the usual rule: `NO AUTO KICK`, `MUTED KICK`, `CLIP OFF KICK`, `OTHER SOLO KICK` |
| Play state, position | from x 606 | The Mix page's, in the same places. The BPM's is the key `SONG`'s ([push-song-compressor.md](push-song-compressor.md)) |
| Right end | 842, 0, 116, 20 | The bank of tracks, as now; from the second build which drums (section 6) |

**What gives way:** the track's number, since the filled key below names the track or drum, and the three health readouts while they are quiet. **One that isn't quiet shows** at x 512, w 81, the
most serious if there are several (an underrun, then CLIP, then load), and the name is cut at x 503 for it ([alarm](push-device-page-2/alarm.png), [alarm-delete-held](push-device-page-2/alarm-delete-held.png)).

**The notice** is the first of these that is so. The Device page's order, with more in it:

| Order | When | Words | Look |
|---|---|---|---|
| 1 | Delete held, something on this page set | `TOUCH: RESET` | WHITE box |
| 2 | Mute or Solo held | `MUTE A TRACK`, `SOLO A TRACK` | AMBER, BLUE box. Not a drum: a tap of Mute mutes the whole kit |
| 3 | Shift held on a kit's drum | `DEVICE: KIT` | WHITE box |
| 4 | A step held | `STEP` on MAIN, `NOT PER STEP` on the others | WHITE box |
| 5 | The page has just changed, or its first turn (section 1) | `THIS CLIP`, `ALL CLIPS` | WHITE, no box, for 1.5 s |
| 6 | Record on, and not MAIN | `NO AUTO`, then the name | AMBER, no box |
| 7 | The track can't sound | `MUTED`, `CLIP OFF`, `OTHER SOLO`, then the name | as now |

None of these: the synth and the name.

**Why the name stays beside a lasting notice:** in the first build the lower keys are the tracks, so nothing else on the page says which drum is being turned, and a turn on SHAPE changes it in every clip. Beside an alarm the name is cut at x 503, and after `OTHER SOLO` there is no
room left for it.

## 4. The settings' columns (first build)

They are drawn as the Device page's controls: name, value, bar, an outline for the preset's own, solid with the mark once changed. Never AUTO.

| Setting | Shown | Bar |
|---|---|---|
| WAVE | `SINE`, `TRI`, `SAW`, `SQUARE` | 4 positions |
| T ATTACK, N ATTACK | `OFF`, `0.5 MS` to `128 MS` | From the left |
| VIB RATE | `1.0 HZ` to `2.02 KHZ` | From the left |
| VIB DPTH | `OFF`, `0.1 ST` to `12.7 ST` | From the left |
| FLT TYPE | `LOW`, `BAND`, `HIGH` alone at 3x. Between them two lines at 2x, as OSC MIX has: `LOW 60` over `BAND 40`, `BAND 39` over `HIGH 61` | **From the center**, which is BAND: left is lower, right is higher |
| FLT RES | `0.5 Q` to its most | From the left |
| CLAP | `OFF`, `1 BURST` to `4 BURSTS` | 5 positions, cells 16 wide |
| FINE | `-50 CT` to `+49 CT` | From the center |
| CLICK | `OFF`, `1 %` to `100 %` | From the left |
| EQ FREQ | `41 HZ` to `16.7 KHZ` | From the left |
| EQ GAIN | `-15 DB` to `+15 DB`, in tenths up to `9.8`, `0 DB` none | From the center |
| N WIDTH | `MONO`, `1 %` to `100 %` | From the left |
| N SLOPE | `CURVE`, `1 %` to `99 %`, `LINE` | From the left |
| LEVEL | `0` to `127` | From the left |

- **CLICK**, added after the first build, is a short burst at the hit for kicks, `OFF` in every preset that was there before it. It is on TRIM, beside FINE, since SHAPE is full, and it is never idle: it is in neither the tone nor the noise ([trim-click](push-device-page-2/trim-click.png)).
- **EQ FREQ, EQ GAIN, N WIDTH and N SLOPE** came after CLICK (2026-12-31), all doing nothing in every preset from before them ([trim-peak](push-device-page-2/trim-peak.png)). EQ FREQ says `NO GAIN` while EQ GAIN is at 0 dB; the noise's two say `MIX TONE`. EQ GAIN rests at its center as FINE does.
- The two lines are drawn from the engine's text `BAND:39 HIGH:61`, by the rule OSC MIX's `1:86 2:86` has. A label of more than one character loses its colon: the word DIM, the numbers WHITE under each other, one empty cell after the longer word. Together they are always 100.
- **Steps beside knobs that glide:** cells against one long bar, as CHORUS has them today. A setting with positions moves one every 12 steps, about 20 degrees, and stops at its ends.
- FLT TYPE and FINE rest at their center for 12 steps, as a pan does: pure BAND and no detuning are found without looking.
- The other settings turn at the page's speed, end to end in 0.9 of a turn.

![SHAPE, changed, in the first build](push-device-page-2/first-build.png)

**A setting that changes nothing now is dim, says why, and its encoder does nothing**, as GATE does:

![All noise](push-device-page-2/mix-noise.png)

| Words, in the bar's place (X+10, 93, 2x, DIM) | When | On |
|---|---|---|
| `MIX NOISE` | MIX is all noise | WAVE, FINE, T ATTACK, both VIBs; on MAIN PITCH, DROP, DROPTIME, T DECAY |
| `MIX TONE` | MIX is all tone | FLT TYPE, FLT RES, N ATTACK, CLAP, N WIDTH, N SLOPE; on MAIN N FILTER, N DECAY |
| `NO DEPTH` | VIB DPTH is off | VIB RATE |
| `NO GAIN` | EQ GAIN is 0 dB | EQ FREQ |
| `NO DROP` | DROP is 0 | DROPTIME, on MAIN |

The value stays, DIM, so one sees what will be there. The reason matters here more than on MAIN: the knob that wakes these up, MIX, is on another page, so the words name it. MAIN says it too from now on ([main-mix-noise](push-device-page-2/main-mix-noise.png)).

## 5. Recording, steps, Delete, undo (first build)

- **With Record on**, playing or not, SHAPE and TRIM say `NO AUTO` before the drum's name, before anything is turned ([record-on](push-device-page-2/record-on.png)). A turn still works: it changes the sound, from the next hit, for good.
- **With a step held** the settings are all dim, `NOT PER STEP`, and turn nothing ([step-held](push-device-page-2/step-held.png)). A turn then is meant for the step, and would change every hit instead.
- **Hold Delete and touch**: the setting goes back to the sound as it was loaded, one undo step, as on MAIN ([delete-held](push-device-page-2/delete-held.png)). Only this page's: a finger can't reset what isn't shown.
- **What was loaded is kept in memory only**, in the first build. **After the song is loaded again SHAPE and TRIM have no marks and no solid bars, and Delete is dark there**: the sound as saved is then what was loaded. MAIN's marks are still there, since the Deluge saves those apart.
  The manual has to say it. The third build keeps them.
- **Undo** takes back a turn, from the first day: a setting changes every clip, and without Undo a slip of the hand would be for good. Touching an encoder starts a new step, as on MAIN.
- **Automation of the live eight goes on** while SHAPE or TRIM is shown.

## 6. From drum to drum

### By playing it (works with the first build)

**A drum that is struck is the selected one, and the page follows.** Session, Clip and Note keep the page open. Two ways, and until the second build they are the only ones:

- **In the clip's view, the scene buttons** play and select the eight rows on the pads. The touch strip moves to the other rows. This is the way through a kit: hit, turn, hit, turn.
- **In Note view** the kit's pads do it too, but as it opens each drum has 4 x 4 pads, so the Push's 8 x 8 show four drums at a time. For sixteen drums that is more scrolling than playing.

It needs nothing new but a test that it holds.

### By name: drums on the lower keys (second build)

What is missing then are the names, more than eight at hand, and a way to choose one in a playing song without an extra hit. So **while the page shows a drum of a kit, the eight keys below the display are the kit's drums, not the tracks.**
For any drum, hosted or of samples ([sample-drum](push-device-page-2/sample-drum.png)).

![The other eight drums](push-device-page-2/other-eight.png)

| | |
|---|---|
| Order | The kit's rows from the bottom, as the pads have them; the first eight on the left |
| Key | X+2, 140, 116, 20: the drum's name, 9 characters. All in the kit's track color, the selected one filled. Eight keys of one color are one kit; tracks are of many |
| Press | Selects the drum. **Stopped, it also sounds** for as long as it is held. **Playing, it doesn't**, since the drum is heard in the beat, **unless it can't be heard there**: it has no notes in this clip, or its row is muted. Then it sounds. **It is never recorded** |
| Upper 8 | `DRUMS 1/2`, a key in a DIM frame: the next eight, and after the last the first. With eight drums or fewer the word `DRUMS`, DIM, no frame, and the button is dark ([small-kit](push-device-page-2/small-kit.png)) |
| A drum struck outside these eight | The keys go to its eight |
| The other eight shown, nothing pressed | The page stays on its drum, and no key is filled |
| Lights | The track's color, a third of it for those not selected; dark without a drum, and all while a menu is open or a pad is held, as for tracks |

**The tracks are under Shift.** Hold Shift and the lower keys are the tracks, with their names; press one and it is selected ([shift-held-tracks](push-device-page-2/shift-held-tracks.png)). Affect Entire isn't touched by that, and Shift, used, doesn't latch. Shift + Device stays what it
is, the kit's own knobs, and there the keys are the tracks without Shift. The Mix page has them too. **Mute or Solo held also brings them** ([mute-held](push-device-page-2/mute-held.png)): a tap or a key mutes a track, never a drum.

**Delete held and the lit drum key put the whole drum back**: every setting and every live control on all pages, the live ones' automation in this clip too. The key says so, `RESET ALL`, black on WHITE, while Delete is held and anything on any page is set. On the other keys
Delete does nothing. It is **one undo step**, so Undo and Shift + Undo flip between the loaded sound and one's own while the beat plays: the quickest way to hear whether the change was for the better.

![Delete held](push-device-page-2/delete-key.png)

## 7. Saving a drum, and what else belongs to it (third build)

**By the code it can be saved from the Push today**, though the manual doesn't say so and nobody has tried it: in a kit's clip view, hold the drum's scene button and press New. The Deluge opens *Save synth preset* with
the drum's name filled in (`SaveKitRowUI`). Under that name it asks to overwrite; for another one types it on the pads. A preset is loaded into a row with the scene button held and SYNTH, lower button 3. With Browse in SYNTH's place it is the
browser of samples.

What this page wants is the same from the drum's own key, in the middle of a beat:

| Hold the drum's key below and press | |
|---|---|
| **New** | Saves it under the next free name beside its preset, `KICK 2` for `KICK`, and never over a file. A banner says where, `SAVED: SYNTHS/DRUM/KICK 2`, or why not, `NOT SAVED: THE CARD IS FULL`. Nothing else opens and the beat goes on |
| **Browse** | Opens the presets for this row, not the samples. The page comes back when the browser closes |

![Saved](push-device-page-2/saved.png)

- After a save the drum is the preset just saved: it has its name, as the Deluge does it, its bars are outlines again and the squares in the page keys are gone.
- With no key held New and Browse are the Deluge's, as now.
- **The top line says it** while a drum's key is held: `NEW: SAVE DRUM` at x 362, where `TOUCH: RESET` stands while Delete is held. It is no banner, which would hide the values. TRIM's middle, where the words were to stand at first, has had settings since 2026-12-31 ([trim](push-device-page-2/trim.png)).
- **Marks that outlast the file:** the sound as loaded is saved with the song while it differs from the edited one, so squares, outlines and Delete are there the next day.
- **The drum's name and choke group** are the two things of a drum that are still only in the Deluge's menus. TRIM has room for one of them, column 7, where CHOKE could stand, its groups as positions; the name needs another place. Both need a picture of their own first.

## 8. What the engine has to give

| Build | What | State |
|---|---|---|
| First | **The settings on the seam:** pages by name, and for each slot its name, bipolar, positions, text, value and whether it is idle, as `controlInfo()` has them for the eight. An empty slot has no name. The page must hold no list of DRUM's | Missing |
| First | **Why a control is idle**, a word of at most 9 characters with the flag | Only the flag |
| First | **The sound as loaded**, a copy in memory beside the edited record | Missing: a turned setting is written into the record, and nothing knows the old value |
| First | **An undo step** for a change of the record | Missing: the Deluge's are for its params. It is also unsaved work, for the question before a song is loaded |
| First | How many clips the kit has | Not in the snapshot |
| Second | A drum's reset as **one** undo step over params, automation and record | Missing |
| Second | Whether a drum has notes in this clip and whether its row is muted | Not in the snapshot |
| Third | A save under a free name from a command, with an answer that says whether it worked | Missing; the question before a load wants the same (`push-everyday.md`, section 5) |
| Third | Whether `SaveKitRowUI`'s path writes the settings and the turned live controls | To be tried. Wanted: a turned control goes into the record, unless it is automated, so the saved drum opens with outlines |
| Third | The sound as loaded, in the song's file | Missing |

Also missing in the snapshot: the pages' slots (first), the kit's drums in order with their names and which is selected (second). Missing commands: turn a setting and reset it (first), select a drum with or without sound and reset it whole (second), save a drum (third).

Tests to add, first build: a struck pad and a pressed scene button change the page's drum, and the page chosen survives it; a held step or an idle setting writes nothing; Delete and undo of a setting; a setting turned in one clip is heard in another, a live control isn't.
Second: Shift, Mute and Solo held and let go with drums on the keys, and a key pressed under one and let go under the other; a drum key's sound is not in the clip after recording; the whole reset, undone and redone while playing.

**The first build is built.** Its cases below are compared pixel for pixel with the page's own drawing (`push_device_page_tests.cpp`, references in `push_device_page_2_reference.inc`, written by `push_device_page_2_reference.py`). What the build settled: the engine's values of a setting are its own (0 to its count less one), not Deluge positions, and an engine names up to three pages of eight; FLT TYPE's two numbers are the engine's own rounding, so the pictures say `BAND 39` over `HIGH 61` where an earlier render said 40 and 60; undo is the Deluge's own action log with a step of the host's in it, so no patch of the engine was needed; while recording into the arranger the Deluge gives no undo step, and a setting's turn is then made without one.

**The second build is built**, with its cases compared the same way. What it settled:

- The keys are the drums in every kit with Affect Entire off, whatever the page shows of it: in Session a drum of samples leaves the page on the song's knobs, and keys that turned into tracks there would lose the way back to the other drums. With no drum selected none is filled.
- Delete is lit, while the drums are on the keys, for anything set on any page, since the drum's own key puts all of it back; `TOUCH: RESET` is still said only for the page shown.
- A drum struck again while it is the selected one doesn't bring its eight back: the page hears of a selection that changes, not of a hit.
- A key's sound uses the kit's default velocity. The first 64 rows with a drum have a key.
- What an undo of a setting is for is told by a number each sound's slot has, not by its address alone, which a later sound can be given.

## 9. Cases

| Case | Build | Picture |
|---|---|---|
| SHAPE changed, encoder 5 touched; TRIM; TRIM with CLICK turned; TRIM with the peak, width and slope set; the lower keys are tracks | First | [first-build](push-device-page-2/first-build.png), [first-build-trim](push-device-page-2/first-build-trim.png), [trim-click](push-device-page-2/trim-click.png), [trim-peak](push-device-page-2/trim-peak.png) |
| Whose value a turn changes | First | [this-clip](push-device-page-2/this-clip.png), [all-clips](push-device-page-2/all-clips.png) |
| Delete held; with a readout that isn't quiet | First | [delete-held](push-device-page-2/delete-held.png), [alarm-delete-held](push-device-page-2/alarm-delete-held.png) |
| MAIN; with SHAPE changed too | First, with the second's keys | [main](push-device-page-2/main.png), [main-shape-changed](push-device-page-2/main-shape-changed.png) |
| SHAPE of a kick, of a cowbell | the same | [shape](push-device-page-2/shape.png), [cowbell-shape](push-device-page-2/cowbell-shape.png) |
| Idle: all noise, all tone, MAIN with all noise | the same | [mix-noise](push-device-page-2/mix-noise.png), [mix-tone](push-device-page-2/mix-tone.png), [main-mix-noise](push-device-page-2/main-mix-noise.png) |
| Record on | First | [record-on](push-device-page-2/record-on.png) |
| A step held; an alarm | First, with the second's keys | [step-held](push-device-page-2/step-held.png), [alarm](push-device-page-2/alarm.png) |
| Mute held, Shift held: the tracks | Second | [mute-held](push-device-page-2/mute-held.png), [shift-held-tracks](push-device-page-2/shift-held-tracks.png) |
| Delete held: the drum's own key | Second | [delete-key](push-device-page-2/delete-key.png) |
| The kit's other eight; a kit of eight; a drum of samples | Second | [other-eight](push-device-page-2/other-eight.png), [small-kit](push-device-page-2/small-kit.png), [sample-drum](push-device-page-2/sample-drum.png) |
| TRIM; saved | Third | [trim](push-device-page-2/trim.png), [saved](push-device-page-2/saved.png) |

A popup hides the values, as on the Device page. The OLED dock over columns 4 and 5 is the Device page's too.

No question is open for Eric.
