# The Device page's settings: a whole drum on the knobs

Eric, 2026-12-25: "I want to be able to edit drum synth sounds on the knobs." [The Device page](push-device-page.md) has a hosted synth's eight live controls. This is the design for
everything else of its sound: the DRUM synth's other ten params, how to get to them, and how to go through a kit's sixteen drums without leaving the page. Any drum can then be made from
any other by hand. It is written for DRUM, and the page takes what it shows from the engine, so FM1-8P, the 303 and MINI can use it later.

**Nothing here is built or tried on a real Push 2.** The DRUM engine is pull request 260.

![All cases at 2x](push-device-page-2/contact-sheet-2x.png)

The pictures are made by [push_device_page_2.py](push_device_page_2.py) with the Device page's own drawing code and presets of the engine; `push_device_page_2_test.py` checks the rules. If this text and a picture disagree,
this text is right. What isn't said here is as on the Device page.

## 1. Controls and settings

| | Live controls | Settings |
|---|---|---|
| What | The eight on the first page | The rest of the sound: ten for DRUM |
| Turned while recording | Recorded as automation | Changed, not recorded |
| With a step held | Written over that step | Nothing |
| Saved | With the clip and the preset | With the sound |
| Heard | From the next hit (DRUM) | From the next hit |

## 2. Three pages

![SHAPE](push-device-page-2/shape.png)

| Encoder | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| **LIVE** | PITCH | DROP | DROPTIME | T DECAY | N FILTER | N DECAY | MIX | DRIVE |
| **SHAPE** | WAVE | T ATTACK | VIB RATE | VIB DPTH | FLT TYPE | FLT RES | N ATTACK | CLAP |
| **TRIM** | FINE | | | | | | | LEVEL |

**The tone is on the left and the noise on the right**, on LIVE and on SHAPE. The filter's type and resonance are around the encoder that turns its frequency on LIVE.

**Why a third page for two.** SHAPE's eight are what makes a kick into a cowbell, four of the tone and four of the noise, and they fill it exactly. FINE and LEVEL are left: they don't change what a drum is, only fit it to the song
and to the other drums. On TRIM, FINE is under PITCH's encoder and LEVEL under DRIVE's, so the hand stays where it was. The other ways, weighed:

- *Shift and turn for FINE and LEVEL*: hidden, and LEVEL is wanted for every drum of a kit. Five of the sixteen presets that have a tone are tuned with FINE.
- *Drop one or join two*: with either gone some presets can't be made by hand. Two in one knob (CLAP on N ATTACK's end, say) would hide one of them.
- *Fill TRIM's six empty columns*: with what? They stay dark, and the middle says how to save the drum (section 7).

### Getting there

**The first three buttons above the display are the pages**, drawn as the Mix page's VOLUME and PAN: LIVE, SHAPE, TRIM. The one shown is filled. The same two fingers that choose what the encoders turn on Mix do it here,
and the keys say that there is more.

- Not Page Left and Right: they move the clip by a bar, and with this page open one still edits the clip.
- Device opens the page on LIVE. The chosen page stays as one goes from drum to drum or track to track, which is how sixteen levels get set in a row. A synth without that page shows LIVE; the choice comes back with the next that has it.
- **A synth with no settings keeps the page as it is today**, without keys. For now that is FM1-8P, the 303 and MINI.
- **A key with the preset's mark** (the small triangle) has something on its page that isn't the preset's. From LIVE one sees that SHAPE was changed ([live-shape-changed](push-device-page-2/live-shape-changed.png)).

| Button | Light |
|---|---|
| Upper 1 to 3 (102 to 104) | The page shown 122 (white), the others 123 (light gray); 0 for a page the synth doesn't have |
| Upper 8 (109) | 123 in a kit of more than eight drums (section 6), else 0 |
| Upper 4 to 7 | 0 |

## 3. The top strip

| Element | x, y, w, h | Rule |
|---|---|---|
| Page keys | X+2, 0, 116, 20 in columns 1 to 3 | The Mix page's keys. Two for a synth with one page of settings; the names then begin at x 244 |
| A changed page's mark | X+10, 8, 9 x 5 in its key | The preset's mark: TEXT, black in the filled key |
| Synth | 364, 3 | 2x, WHITE: `DRUM` |
| Preset or drum, or a notice | 14 px after it, y 3 | 2x, TEXT, to x 593 |
| Play state, position, BPM | from x 606 | The Mix page's, in the same places |
| Which drums | 842, 0, 116, 20 | Section 6. On a track: the bank of tracks, as now |

**What gives way:** the track's number, since the filled key below names the track or drum, and the three health readouts while they are quiet. **One that isn't quiet shows** at x 512, w 81, the
most serious if there are several (an underrun, then CLIP, then load), and the name is cut at x 503 for it ([alarm](push-device-page-2/alarm.png)).

**What stands in the name's place**, the first that is so. The Device page's order, with three more:

| Order | When | Words | Look |
|---|---|---|---|
| 1 | Delete held, something on this page set | `TOUCH TO RESET` | WHITE box |
| 2 | Mute or Solo held | `MUTE`, `SOLO` | AMBER, BLUE box |
| 3 | Shift held on a kit's drum | `DEVICE: THE KIT` | WHITE box. In place of the small `SHIFT+DEVICE` hint, which has no room beside the keys |
| 4 | A step held | `STEP` on LIVE, `NOT PER STEP` on the others | WHITE box |
| 5 | Record on, and not LIVE | `NOT RECORDED` | AMBER, no box |
| 6 | The track can't sound | `MUTED`, `CLIP OFF`, `OTHER SOLO` | as now |
| 7 | Otherwise | The name | TEXT |

## 4. The settings' columns

They are drawn as the Device page's controls: name, value, bar, an outline for the preset's own, solid with the mark once changed. Never AUTO.

| Setting | Shown | Bar |
|---|---|---|
| WAVE | `SINE`, `TRI`, `SAW`, `SQUARE` | 4 positions |
| T ATTACK, N ATTACK | `OFF`, `0.5 MS` to `128 MS` | From the left |
| VIB RATE | `1.0 HZ` to `2.02 KHZ` | From the left |
| VIB DPTH | `OFF`, `0.1 ST` to `12.7 ST` | From the left |
| FLT TYPE | `LOW`, `L-B 40 %`, `BAND`, `B-H 60 %`, `HIGH` | **From the center**, which is BAND: left is lower, right is higher |
| FLT RES | `0.5 Q` to its most | From the left |
| CLAP | `OFF`, `1 BURST` to `4 BURSTS` | 5 positions, cells 16 wide |
| FINE | `-50 CT` to `+49 CT` | From the center |
| LEVEL | `0` to `127` | From the left |

- `L-B 40 %` is 40 % of the way from lowpass to bandpass. The font has no `>`.
- **Steps beside knobs that glide:** cells against one long bar, as CHORUS has them today. A setting with positions moves one every 12 steps, about 20 degrees, and stops at its ends.
- FLT TYPE and FINE rest at their center for 12 steps, as a pan does: pure BAND and no detuning are found without looking.
- The other settings turn at the page's speed, end to end in 0.9 of a turn.

![SHAPE, changed](push-device-page-2/shape-turned.png)

**A setting that changes nothing now is dim, says why, and its encoder does nothing**, as GATE does:

![All noise](push-device-page-2/all-noise.png)

| Words, in the bar's place (X+10, 93, 2x, DIM) | When | On |
|---|---|---|
| `ALL NOISE` | MIX is all noise | WAVE, FINE, T ATTACK, both VIBs; on LIVE PITCH, DROP, DROPTIME, T DECAY |
| `ALL TONE` | MIX is all tone | FLT TYPE, FLT RES, N ATTACK, CLAP; on LIVE N FILTER, N DECAY |
| `NO DEPTH` | VIB DPTH is off | VIB RATE |
| `NO DROP` | DROP is 0 | DROPTIME, on LIVE |

The value stays, DIM, so one sees what will be there. The reason matters here more than on LIVE: the knob that wakes these up, MIX, is on another page. LIVE says it too from now on ([live-all-noise](push-device-page-2/live-all-noise.png)).

## 5. Recording, steps, Delete, undo

- **With Record on**, playing or not, SHAPE and TRIM say `NOT RECORDED` before anything is turned ([record-on](push-device-page-2/record-on.png)). A turn still works: it changes the sound, from the next hit, for good.
- **With a step held** the settings are all dim, `NOT PER STEP`, and turn nothing ([step-held](push-device-page-2/step-held.png)). A turn then is meant for the step, and would change every hit instead.
- **Hold Delete and touch**: the setting goes back to the preset's value, one undo step, as on LIVE ([delete-held](push-device-page-2/delete-held.png)). Only this page's: a finger can't reset what isn't shown.
- **Undo** takes back a turn. Touching an encoder starts a new step, as on LIVE.
- **"The preset's value"** is what was loaded, from a preset or with the kit. See question 2 to the engine: it has to outlast saving the song.
- **Automation of the live eight goes on** while SHAPE or TRIM is shown.

## 6. From drum to drum

**Striking a drum already shows it.** In Note view a kit's pads are its drums, and in a clip's view the scene buttons are: play one and it is the selected drum, and the page follows. Session, Clip and Note keep the page open. So the
quickest way through sixteen drums is Note view with this page over it: hit, turn, hit, turn, next pad. Nothing new is needed for that but a test that it holds.

What is missing is their names, and a way to choose one without sounding it in a playing song. So:

**While the page shows a drum of a kit, the eight keys below the display are the kit's drums, not the tracks.** For any drum, hosted or of samples ([sample-drum](push-device-page-2/sample-drum.png)).

![The other eight drums](push-device-page-2/other-eight.png)

| | |
|---|---|
| Order | The kit's rows from the bottom, as the pads have them; the first eight on the left |
| Key | X+2, 140, 116, 20: the drum's name, 9 characters. All in the kit's track color, the selected one filled. Eight keys of one color are one kit; tracks are of many |
| Press | Selects the drum. **Stopped, it also sounds** for as long as it is held; playing, it doesn't, since the drum is heard in the beat and an extra hit would be too |
| Upper 8 | `1-8/16`, framed as a key: the other eight. After the last come the first. It is drawn only for more than eight drums |
| A drum struck outside these eight | The keys go to its eight |
| The other eight shown, nothing pressed | The page stays on its drum, and no key is filled |
| Lights | The track's color, a third of it for those not selected; dark without a drum, and all while a menu is open or a pad is held, as for tracks |

**And the tracks?** The keys are always what lies beside the thing shown: beside a drum the other drums, beside a kit the other tracks. **Shift + Device** goes from the drum to its kit (Affect Entire, as today) and the keys are the tracks;
again, and they are the drums. The Mix page has the tracks at any time. **Mute or Solo held brings the tracks back** for as long as it is held, with their names, on this page as on all others
([mute-held](push-device-page-2/mute-held.png)): a tap or a key mutes a track, never a drum.

The cost is real: with a drum shown, another track is two presses away instead of one. It is worth it because making a kit is many drums and one track, and the pads can't show names.

## 7. Saving a drum

![TRIM](push-device-page-2/trim.png)

**It can be done from the Push today, by the code**, though the manual doesn't say so and nobody has tried it: in a kit's clip view, hold the drum's scene button and press New. The Deluge opens *Save synth preset* with
the drum's name filled in (`SaveKitRowUI`). Under that name it asks to overwrite; for another one types it on the pads.

What this page wants is the same without typing, in the middle of a beat:

- **Hold the drum's key below and press New.** The drum is saved under the next free name beside its preset, `KICK 2` for `KICK`, and never over a file. A banner says where: `SAVED: SYNTHS/DRUM/KICK 2` ([saved](push-device-page-2/saved.png)), or why
  not: `NOT SAVED: THE CARD IS FULL`. Nothing else opens and the beat goes on.
- With no key held New is the Deluge's SAVE, as now. So is New with the scene button held, for a name of one's own.
- TRIM says it in its empty middle, 2x, DIM, centered in x 120-839 at y 72 and 94: `TO SAVE THIS DRUM AS A PRESET:` and `HOLD ITS KEY BELOW AND PRESS NEW`. For a synth's own track, where the keys are tracks, nothing is written there.
- After saving, the drum's preset is the new one: its bars are outlines again.
- Getting one back into a drum: with the scene button held, the Deluge's LOAD opens its drum creator, for samples first. Whether the Push's Browse gets there, and from there to a synth preset, has to be tried; if not, it is the other half of this and needs a gesture of its own.

## 8. Questions to the engine

For the builder, not for Eric. Each with what this design wants.

1. **The settings on the seam.** Pages by name, and for each slot its name, bipolar, positions, text, value and whether it is idle, as `controlInfo()` has them for the eight. An empty slot has no name. The page must hold no list of DRUM's.
2. **What the preset had.** A setting is written into the engine's record, so after a turn nothing knows the old value: the mark, the outline and Delete need it. Wanted: the record as loaded, kept beside the edited one, and **saved with the song** while the two differ. If it
   isn't, every changed drum looks like its preset after the next switch-on, while LIVE's marks are still there.
3. **Undo.** A change of the record needs an undo step of its own kind; the Deluge's are for its params. And it is unsaved work, for the question before a song is loaded.
4. **Why a control is idle**, as a word of at most 9 characters with the flag, instead of the flag alone.
5. **A preset saved from a drum.** Does `SaveKitRowUI`'s path write the settings and the turned live controls? And should a turned control be written into the record, so that the saved drum opens with outlines? Wanted: yes, unless it is automated.
6. **Save under a free name from a command**, with an answer that says whether it worked: the same need as the question before a load has (`push-everyday.md`, section 5).
7. **Several clips.** The live eight belong to the clip, the settings to the drum, so a change here is heard in every clip of the kit. That is right for a sound, but it should be tested, and the manual must say it.

Missing in the snapshot: the kit's drums in order with their names, which is selected and whether each is there; the pages' slots. Missing commands: turn a setting, reset it, select a drum with or without sound, save a drum.

Tests to add: a struck pad and a pressed scene button change the page's drum; the page chosen survives it; a held step or an idle setting writes nothing; Delete and undo of a setting, also after saving and loading the song; Mute held and let go with drums on the keys.

## 9. Cases

| Case | Picture |
|---|---|
| LIVE; with SHAPE changed too | [live](push-device-page-2/live.png), [live-shape-changed](push-device-page-2/live-shape-changed.png) |
| SHAPE of a kick; changed, encoder 5 touched; of a cowbell | [shape](push-device-page-2/shape.png), [shape-turned](push-device-page-2/shape-turned.png), [cowbell-shape](push-device-page-2/cowbell-shape.png) |
| TRIM | [trim](push-device-page-2/trim.png) |
| Idle: all noise, all tone, LIVE with all noise | [all-noise](push-device-page-2/all-noise.png), [all-tone](push-device-page-2/all-tone.png), [live-all-noise](push-device-page-2/live-all-noise.png) |
| Record on; a step, Delete, Shift, Mute held | [record-on](push-device-page-2/record-on.png), [step-held](push-device-page-2/step-held.png), [delete-held](push-device-page-2/delete-held.png), [shift-held](push-device-page-2/shift-held.png), [mute-held](push-device-page-2/mute-held.png) |
| The kit's other eight; a drum of samples | [other-eight](push-device-page-2/other-eight.png), [sample-drum](push-device-page-2/sample-drum.png) |
| A readout that isn't quiet | [alarm](push-device-page-2/alarm.png) |
| Saved | [saved](push-device-page-2/saved.png) |

A popup hides the values, as on the Device page, and TRIM's words with them. The OLED dock over columns 4 and 5 is the Device page's too.

No question is open for Eric. The one to try with his hands first is section 6: whether drums on the lower keys help him more than the tracks he gives up.
