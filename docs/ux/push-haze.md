# HAZE: one texture effect for the whole song

Dex zh7q7n6i. Eric heard clips of the effect and said to build it, and decided three things (2026-12-26): the name HAZE,
FREEZE on Convert, and the delay in note values only. This is how it is played on the Push and what the HDMI screen shows.
It is built as written here (section 11 has the few differences). **Nothing of it has been tried on a real Push 2 or on the
board.**

![The main states, for a phone](push-haze/contact-sheet.png)

The pictures are made by `push_haze.py` with the other pages' own renderers, and `SurfaceTests` compares the built pages with
them pixel for pixel (`push_haze_reference.py`). **No new color and no new type size.** The values in them come from the
formulas in section 10. What isn't said here is as on the song's compressor page (`push-song-compressor.md`), the Device page
and the Mix page. "The source" is the open-source code the effect comes from (`deluge/hosted/haze/PIN.md`).

## 1. In short

- **A track sends to HAZE** on the Mix page: press the third button above the display, `HAZE`, and the eight encoders are the sends. All are `OFF` in every song until turned.
- **HAZE has a page of eight controls.** Shift + Convert opens it, or Device, SONG, HAZE. Its first two buttons choose `GRANULAR` or `DELAY`.
- **Convert is FREEZE**, everywhere. A tap holds the last second until the next tap. Held, it freezes only until the finger lifts.
- While it is frozen the button blinks and a white box says so on every page of the Push and on the HDMI screen.

## 2. The name

| Name | For | Against |
|---|---|---|
| **HAZE** (Eric's choice) | Four letters, so `HAZE FROZEN` fits anywhere. Says what a send to it does: things behind the song get less sharp. Not used anywhere in DeluQ, the Deluge's menus or the presets | Says nothing of the delay |
| WASH | A musician's own word for it | Close to "reverb wash", and there is a reverb |
| VEIL | Short, quiet | Less plain |
| MIST | As HAZE | Weaker word, no gain |

Rejected because they are taken: TEXTURE (a group of models in M24), SWARM, DUST, SCATTER, GLASS (M24), GRAIN (the Deluge's own effect). SMEAR is a word M24 prints as a value.

The Deluge's effect stays `Grain` in its MOD FX menu. HAZE's first mode is `GRANULAR`: that word stands only on HAZE's own page, beside the name HAZE. In messages, the manual and the HDMI screen the effect is always HAZE, never "the granular effect".

## 3. HAZE's page

![GRANULAR](push-haze/01-granular.png)

### Where it is

**It is another page of the song in the Device page**, beside COMP and KNOBS, since there is one for the whole song.

| Way | What |
|---|---|
| **Shift + Convert** | Opens it from any page and view; again closes it and goes back (below). Shift doesn't latch, as with Shift + Device |
| Device, SONG, then upper 3, `HAZE` | From the song's page ([27](push-haze/27-song-page.png)). COMP and KNOBS keep their places. In a clip's view KNOBS is dark as today, and HAZE stays on the third |
| Upper 7 wherever it says `FROZEN` | Section 5. Upper 7 is then `BACK` on HAZE's page |

**Going back restores where one was, as it was left**: the OLED view; the Mix page with VOLUME, PAN or HAZE chosen; the Device page with its sound's page (SHAPE, say) and its eight drums; or the song's COMP or KNOBS. It is noted when HAZE's page opens, whichever way it opens. Shift + Convert goes back always, and so does `BACK`.

- `BACK` ([36](push-haze/36-from-frozen-back.png)) stands only if the FROZEN key opened the page, and stays when the freeze ends. So the same button goes there and back: sound, FROZEN, `BACK`, sound.
- What was noted is forgotten when HAZE's page is left in any other way, and when another song is loaded. With nothing noted, going back shows the OLED view.
- Going back shows the sound of the track that is selected now. If that synth lacks the page, it shows MAIN; if KNOBS isn't there in a clip's view, COMP: the rules of those pages.
- **Mix pressed by its own button still opens on VOLUME, and Device on MAIN.** A latched Mute isn't restored.

**The song's page moves for its new key** ([27](push-haze/27-song-page.png)): with `HAZE` in column 3, `SONG` and the song's name go from x 244 to **364**, and COMP's notices with them (their boxes from 242 to **362**). A name is cut as before, at x 593, or at 503 beside a readout.

**Other ways out:** `SONG` (upper 7, unfilled here) goes to COMP or KNOBS, whichever was last shown; a key below the display selects that track and shows its sound; Device closes the page. Session, Clip and Note leave it open.

### The top strip and the keys

| Element | x, y, w, h | Rule |
|---|---|---|
| Mode keys | X+2, 0, 116, 20 in columns 1 and 2 | `GRANULAR`, `DELAY`. The Mix page's keys, the one that plays filled WHITE. The square for something changed is at **X+110**, 7, 6 x 6 (the other pages have X+104, which would touch the R of GRANULAR) |
| Column 3 | x 242 to 357 | Black, its button dark. It is `STRETCH`'s ([28](push-haze/28-later-stretch.png)); nothing else moves when that comes |
| Name | 364, 3 | 2x WHITE: `HAZE` |
| `FROZEN` | box 420, 0, 78, 20; text 424, 3 | WHITE box, black text |
| Notices | below | |
| A readout that isn't quiet | x 512, w 81 | As on the settings' pages |
| Play state, position | from x 606 | As everywhere |
| `SONG`, or `BACK` | 722, 0, 116, 20 | 1 px DIM frame, never filled here |
| `DRUMS` | 842, 0, 116, 20 | Only while the selected track is a kit (section 4). Else black, its button dark |
| Color bar | 4, 44, 952, 4 | TEXT, as for everything of the song |
| Keys below | y 140 | The tracks, as on COMP: the selected one has the 2 px outline |

| Notice, the first that holds | Look |
|---|---|
| Delete held and something here is changed: `TOUCH: RESET` | WHITE box from x 362 to 511, in place of the name |
| Mute or Solo held: `MUTE A TRACK`, `SOLO A TRACK` | AMBER, BLUE box, the same place |
| A step held: `NOT PER STEP` | WHITE box, the same place |
| Convert held for more than 0.4 s: `LET GO: ENDS` | WHITE box, the same place ([33](push-haze/33-let-go-ends.png)) |
| None of these | `HAZE`, then `FROZEN` if it is, then **one** of: `NO AUTO` (AMBER) if Record is on; the kit and its send on DRUMS, if not frozen; `NO TRACK SENDS` (DIM) if nothing is sent and it isn't frozen. It begins at x 424, or at x 512 after `FROZEN` |

- **What would reach into a readout isn't drawn at all**, neither cut nor moved: `NO TRACK SENDS` always, `NO AUTO` only after `FROZEN` ([32](push-haze/32-no-track-sends-alarm.png)). A kit's name is cut as names are.
- **While one of the first three stands and it is frozen, `FROZEN` is at 516, 0, 78, 20** ([39](push-haze/39-frozen-delete-held.png)). If a readout is there it isn't shown for that long, and the button goes on blinking.
- **One line at most stands under the bars**, centered at y 119, 2x, WHITE, and while it does nothing else is drawn at y 118: no `AT FREEZE`, `FOR 1/4` or `LIMITED`. Frozen with RETURN at OFF it is `HAZE'S RETURN IS OFF: TURN RETURN UP`; else, if nothing is sent and it isn't frozen, `TO HEAR IT: PRESS MIX, THEN HAZE, AND TURN A TRACK UP`. On DRUMS there is none. **Under the dock of a menu nothing stands in that row**, which it would cut ([45](push-haze/45-no-track-sends-menu.png), [46](push-haze/46-frozen-return-off-menu.png)).

| Button | Light |
|---|---|
| Upper 1, 2 (102, 103) | The mode that plays 122, the other 123 |
| Upper 3 to 6 (104 to 107) | 0 |
| Upper 7 (108) | 123 |
| Upper 8 (109) | 123 with a kit selected, 122 while the drums show, else 0 |

### The eight controls

Each mode has **its own eight values**, RETURN too, so its key flips between two whole sounds. The columns keep their meaning: where, how long, pitch, how thick, what color, feedback, reverb, level.

| Encoder | GRANULAR | Shown | A new song | DELAY | Shown | A new song |
|---|---|---|---|---|---|---|
| 1 | **POSITION**: how far back grains are taken | `0 MS` to at most `982 MS` | 15 %, `102 MS` | **TIME**: the echo, in time with the song | `1/32` to `1/2` | `1/8.` |
| 2 | **SIZE**: how long a grain is | `32 MS` to `338 MS` | `171 MS` | **LOOP**: what FREEZE repeats | `1/32` to `1/2` | `1/4` |
| 3 | **PITCH** | `-24 ST` to `+24 ST` | `0 ST` | **PITCH**, of the echoes | the same | `0 ST` |
| 4 | **DENSITY** | `0 %` to `100 %` | `50 %` | **BLUR**: smears the echoes | `0 %` to `100 %` | `0 %` |
| 5 | **SMOOTH**: hard edges to soft; from 75 % also a smear | `0 %` to `100 %` | `70 %` | **TONE**: left darker, right thinner | `LP 31` to `OPEN` to `HP 8.0K` | `OPEN` |
| 6 | **FEEDBACK** | `0 %` to `100 %` | `25 %` | **FEEDBACK** | the same | `35 %` |
| 7 | **REVERB**, HAZE's own | `0 %` to `100 %` | `35 %` | **REVERB** | the same | `10 %` |
| 8 | **RETURN**: how loud it comes back | `OFF`, `-48 DB` to `+6 DB` | `0 DB` | **RETURN** | the same | `0 DB` |

![DELAY](push-haze/03-delay.png)

- **GRANULAR's defaults are clip 6's**, the one made as a send, so the first track turned up sounds as Eric heard it.
- **The values are what sounds, not the knob.** A pitch upward shortens grains, since they use up the memory faster: at `+12 ST` no grain is longer than `128 MS`, and SIZE says so while its bar stays ([02](push-haze/02-granular-turned.png)). POSITION's milliseconds are what the memory still has room for, so they can change when SIZE or PITCH turns.
- **SIZE stops at 338 ms**, though the source goes to 512: at 512 a grain fills the memory and POSITION does nothing.
- **DENSITY has no silent place.** In the source the middle of its range is silence, the left half a steady pulse and the right half random. This knob is the random part alone, from a grain now and then (0 %) to a solid sheet of them.
- **PITCH moves in semitones** and rests at 0 for 12 steps, as pans rest at the center. TONE rests at `OPEN` in the same way.
- **There is no knob for SPREAD.** It would be a ninth, and only GRANULAR has it. The engine keeps the value and the song stores it, fixed at 90 % as in clip 6. If it is wanted later it goes on a second press of the mode's key, not in place of one of these.
- **FEEDBACK's name in the mode DELAY** is the repeats.
- Bars, speed (0.9 of a turn from end to end), touch, the outline for the loaded value and the solid bar with a mark for a changed one: as on COMP. TIME, LOOP and a frozen delay's POSITION move one value every 12 steps, on an ordinary bar, since twelve cells don't fit in 100 px.

### TIME and LOOP are note values

- The list: `1/32`, `1/16T`, `1/16`, `1/8T`, `1/16.`, `1/8`, `1/4T`, `1/8.`, `1/4`, `1/2T`, `1/4.`, `1/2`. `T` is a triplet, the point dotted.
- **It ends with the longest that fits in the one second at the present tempo**: `1/2` from 119 BPM, `1/4.` from 89, `1/4` from 60. A longer one is never offered.
- **They follow the tempo.** When it falls so far that the chosen value no longer fits, half of it plays, or half again, which is still in time. Where the half isn't in the list (`1/16.` under 23 BPM) the next shorter value that is plays, and under 8 BPM, where not even `1/32` fits, the whole memory, shown as `MAX`. At the other end, a tempo so fast that a value is too short for the echo's own path (TIME) or for a loop, the next longer one plays, and with none long enough the shortest there can be, shown as `MIN`. The page shows what sounds, and `FOR 1/2` (2x, DIM, X+10, 118) for what is chosen and comes back with the tempo ([11](push-haze/11-tempo-too-slow.png)).
- **The bar shows the place among the values that fit now**, the first at the left end and the last at the right, so it moves when the tempo does. The mark of the loaded value is at its place, or at the right end if that doesn't fit.
- **A turn starts from the value that sounds** and chooses the next one, so `FOR` goes at the first step.
- There are no free milliseconds: Eric's decision.
- Under LOOP it says `AT FREEZE` (2x, DIM, X+10, 118) until it is frozen: it is lit and can be set beforehand, but one doesn't hear it yet. **`FOR` goes before it** where both apply, as for a new song's `1/4` under 60 BPM ([37](push-haze/37-loop-too-slow.png)).

## 4. Who sends: the Mix page, and a kit's drums

![Sends](push-haze/19-mix-sends.png)

**Mix, then the third button above the display, `HAZE`.** It works as VOLUME and PAN do: the eight encoders are the eight tracks' sends.

| Element | x, y, w, h | Rule |
|---|---|---|
| `HAZE` key | **242, 0, 100, 20** | 16 px narrower than the others, since AUDIO LOAD's box begins at x 346. It takes the place of the song's name (`UNSAVED SONG` too), which the HDMI screen has whole |
| Send | right edge X+74, y 25, 2x | `OFF`, then `1` to `50`, as volumes are numbered. WHITE; `OFF` is DIM; both DIM on a dimmed track. In the volume's place while HAZE is chosen. A send that isn't 0 never says `OFF` or `0` |
| Track number from 100 | 1x at y 32 | As while PAN is chosen |
| MIDI, CV | | None, as for volume |
| Button 104 | | 122 chosen, else 123 |

- Meters, peaks and fader marks stay as they are. Mix still opens on VOLUME.
- **The send comes after the track's volume**, as the reverb's does: turned down or muted, a track sends less or nothing.
- **It belongs to the track**, not the clip, and can't be automated in the first version (section 7). Only while HAZE is chosen, since volumes and pans are:
  - **Record on: `NO AUTO`**, 2x AMBER, right edge x 956, y 3, in the bank's place ([42](push-haze/42-mix-sends-record-on.png)), beside `FROZEN` ([43](push-haze/43-mix-sends-record-on-frozen.png)). `LET GO: ENDS` goes over it.
  - **A step held: `NOT PER STEP`** in a WHITE box 722, 0, 236, 20, black text centered at y 3, and all sends DIM: none turns ([44](push-haze/44-mix-sends-step-held.png)). It goes over `FROZEN`, and `LET GO: ENDS` over it. While one of Master's boxes shows it isn't drawn.
- **The reverb's send** isn't on the Mix page yet: it is on a gold knob and in the menus. When it gets the key the spec plans, that is the fourth, beside this one; LOAD and UNDERRUNS then have to give way, which is that page's own design.

### In a kit

A kick is mostly one drum of a kit, so a send for the whole kit isn't enough. With a kit selected, HAZE's page has `DRUMS` over the last button.

![DRUMS](push-haze/17-drums.png)

- It shows the kit's drums eight at a time, under them their names as on the Device page: **SHARE**, how much of the kit's send each drum gets, `OUT` or `1 %` to `100 %`. All start at `100 %`, so one turns the kit up on Mix and the kick to `OUT` here.
- The strip says the kit and its send, `TR-808: 12`, TEXT, at x 424. The name is cut by the usual rule and the send never ([47](push-haze/47-drums-long-name-alarm.png)); FROZEN, a notice or a readout takes its place. The bars are in the kit's color, since these are the kit's values.
- Each press of the last button goes on: `DRUMS 1/2`, `DRUMS 2/2`, and back to HAZE's eight controls. A kit of eight or fewer says `DRUMS`. The mode keys aren't shown here and their buttons are dark.
- The keys below are the drums, with the rules of the Device page: a press selects, and sounds it where the song doesn't.
- **Delete and a touch** put a share back as loaded. **Delete and a drum's key do nothing here**: on the Device page that resets the whole drum's sound, so the key doesn't say `RESET ALL` either.
- **A drum with no sound of its own** (MIDI, gate) has its key and, where `KIT OFF` stands, `NO SEND`, 2x DIM ([48](push-haze/48-drums-midi-drum.png)).
- With the kit's own send off all eight are dim and say `KIT OFF` ([18](push-haze/18-drums-kit-off.png)).

## 5. FREEZE

![Frozen](push-haze/05-granular-frozen.png)

### The button: Convert (decided)

**CC 35, the topmost of the column at the far left, right under Mute, Solo and Stop Clip** ([30](push-haze/30-where-freeze-is.png)).

- It does nothing today. The spec plans only a rare thing for it, turning a clip into an audio clip in one layout, and that can go to a menu.
- It is a full-size button, at the corner of its column with a gap above, so a finger finds it without looking.
- It is nearest to encoder 1, POSITION, which is what one turns while it is frozen. One hand does both, or the left holds it while the right plays pads.
- What it isn't, and why: **Select** is free too, but beside Shift, and a slip for Shift would freeze the song. **Accent** and **Stop Clip** have better jobs coming. A pad or a key of the display wouldn't be there on every page. The touch strip bends in Note view.

| Gesture | What it does |
|---|---|
| Press, not frozen | **Freezes at once, on the press.** Nothing waits for the beat |
| Let go within 0.4 s | It stays frozen (a tap; the same 0.4 s as Mute's) |
| Let go later | It ends: held for as long as one wants. **From 0.4 s on the display says so, `LET GO: ENDS`** (below) |
| Press while it stays frozen | It ends at once, on the press; the release does nothing. The second is gone: no undo and no question |
| With Shift held | HAZE's page. Freezes nothing |
| Nothing is sent, and it isn't frozen | Nothing is frozen. A Deluge popup of two lines for 1.5 s, `NOTHING TO FREEZE:` and `NO TRACK SENDS` ([26](push-haze/26-oled-nothing-sent.png)). The pages and the HDMI screen join its lines by themselves, 33 characters, which fits both banners ([40](push-haze/40-mix-nothing-to-freeze.png)) |
| RETURN is OFF, and it isn't frozen | Nothing is frozen. The popup `HAZE'S RETURN IS OFF`, one line. If nothing is sent either, the row above |

**Nothing is sent** when every track's send is OFF. A kit whose drums are all `OUT` counts as OFF. A muted track with a send counts as sending: it is about what is set, not what sounds, so the light doesn't change with every mute.

It works in every view, with a menu or the browser open, with pads held and while playing in Note view. Not while the question before loading a song is up.

| Light of CC 35 (white LED), the first that holds | Value |
|---|---|
| No song | 0 |
| Frozen, and still held from the press that froze it | 127 |
| Frozen and staying so | 127 and 16 in turn, half a second each, beginning with 127: it goes on without the hand. Shift doesn't change it |
| Shift held | 127 while HAZE's page shows, else 16, with nothing sent too |
| Nothing is sent, or RETURN is OFF | 0 |
| Ready | 16 |

### What it does to the sound

- **It holds the last second that was sent**, up to the press. Nothing new goes in until it ends. The dry song goes on: FREEZE holds the effect, not the tracks.
- **GRANULAR** plays on from that second. POSITION moves through it, and everything but FEEDBACK works.
- **DELAY** repeats the last LOOP of it, in time from the press. **Encoder 1 is then POSITION**: `NEWEST`, `-1/16`, `-2/16` and so on, how many sixteenths further back the loop is, as far as the memory has room ([06](push-haze/06-delay-frozen.png)). It begins at `NEWEST` at every freeze and TIME is kept apart, so nothing jumps when it ends. A new LOOP or POSITION shows at once and is heard from the loop's end. With no room for even one step it is dim, `NO ROOM` ([41](push-haze/41-no-room.png)). PITCH changes the pitch and not the loop's length.
- **That POSITION is performance**, like the freeze itself: no undo step, no unsaved work, not in the song's file, gone when the freeze ends. Its bar is always an outline without a mark, it doesn't light Delete or put a square in the mode's key, and Delete with a touch puts it to `NEWEST`. **Turns of the ordinary eight, GRANULAR's POSITION too, are as when it isn't frozen**: undo, unsaved work and the song's file.
- **A longer LOOP** that leaves no room for the chosen step takes POSITION to the furthest that has room. It stays there when LOOP gets shorter again.
- **A tempo change** makes the loop and its sixteenths the new length from the loop's end on; the held sound isn't stretched. If LOOP no longer fits, half of it plays, as above, and POSITION goes by what plays.
- **FEEDBACK is dim and says `FROZEN`**: nothing goes in, so nothing can go round. (The source turns it into more reverb while frozen. Here REVERB alone is the reverb. That makes a freeze a little drier than in the clips; Eric heard it and it stays.)
- **The other mode's key keeps the second held** and plays it that mode's way. No mode key ever ends a freeze.
- **RETURN at OFF while it is frozen**, by hand or by the other mode's key: it stays frozen and is silent. `FROZEN` and the blinking stay on every page, and HAZE's page says under the bars `HAZE'S RETURN IS OFF: TURN RETURN UP` ([38](push-haze/38-frozen-return-off.png)). All seven others say `NO RETURN`, FEEDBACK too, since that is what brings them back. RETURN turned up, the same second is heard again. A press of Convert ends the freeze here too.
- **The song stopped: it plays on**, and the page says both, `FROZEN` and `STOP` ([07](push-haze/07-frozen-stopped.png)). That is a way to end a song or bridge two. A tap ends it.
- **It isn't saved, isn't an undo step and isn't unsaved work.** When another song has been loaded and starts, it fades out within 50 ms. After a restart it is off.
- With all sends turned off while it is frozen it stays, since the second is there.

### How it shows, wherever one is

| Where | x, y, w, h | What |
|---|---|---|
| HAZE's page | 420, 0, 78, 20 | `FROZEN` beside the name; at x 516 beside a notice (section 3) |
| **Mix page and every other state of the Device page** | 722, 0, 116, 20 | `FROZEN`, WHITE box, black text: on Mix in the BPM's place, on Device in SONG's. **The button over it, upper 7 (122), opens HAZE's page**: one press from any page to POSITION ([21](push-haze/21-mix-frozen.png), [22](push-haze/22-synth-frozen.png), [23](push-haze/23-m24-frozen.png)). The Master knob's boxes go over it |
| Round the Deluge's OLED | 6, 121, 138, 18; text 10, 123 | `HAZE FROZEN`, WHITE box ([24](push-haze/24-oled-frozen.png), [25](push-haze/25-oled-frozen-mute-held.png)). Hidden with the strip while the OLED shows whole; the button still says it. The buttons above the display are the Deluge's there, so the way is Shift + Convert |
| HDMI | section 6 | |

**Held for more than 0.4 s, the box says what letting go does**, in Mute's words, until it is let go. A freeze that a tap keeps never says it.

| Where | Box | Words |
|---|---|---|
| HAZE's page | 362, 0, 150, 20; text 366, 3 | `LET GO: ENDS`, in place of the name and FROZEN ([33](push-haze/33-let-go-ends.png)) |
| Mix and Device | 722, 0, 236, 20, centered, y 3; x 720 to 959 is cleared first | `LET GO: ENDS`, as wide as Master's box with Shift: it covers the bank or `DRUMS` ([34](push-haze/34-mix-let-go-ends.png)). Upper 7 and 8 do what they do. While one of Master's boxes shows, this one is the narrow `FROZEN` under it |
| Round the OLED | 6, 121, 210, 18; text 10, 123 | `HAZE LET GO: ENDS` ([35](push-haze/35-oled-let-go-ends.png)) |
| HDMI | | Stays `HAZE FROZEN`: the hand is at the Push |

White, as for everything held: blue is SOLO, amber MUTE and warnings, red alarms. `FROZEN` never stands in a banner, where the engine's own error (`E123: PRESS MASTER...`) stands.

## 6. The HDMI screen

![HDMI](push-haze/29-hdmi-frozen.png)

**Only while it is frozen:** `HAZE FROZEN` at 24, 115, scale 5, black in a WHITE box 16, 110, 341, 45. It takes the line SELECTED, which the framed name key says too. While a WAV file records it takes that block's second line, the file's name; its first line, the time, stays. Under a menu or a popup it stays, since they are lower.

Not frozen, the screen is as it is today: no send, no level, no cell. What one sets is on the Push, and the only thing somebody must not miss across a room is that it is held.

## 7. States

| State | What shows | Picture |
|---|---|---|
| **A song without it**: every send OFF | Nothing of it but the keys that lead to it: `HAZE` on Mix and on the song's page. Tracks, meters, HDMI and Convert's light (0) are as before. The effect isn't run, so the sound is the same to the sample, and **the song's file is the same to the byte** while every value is a new song's | [20](push-haze/20-mix-without-it.png) |
| **No track sends**, on its page | All eight can be set. `NO TRACK SENDS` in the strip and the line under the bars (section 3), which has that row alone, in DELAY too | [08](push-haze/08-no-track-sends.png), [31](push-haze/31-delay-no-track-sends.png), [32](push-haze/32-no-track-sends-alarm.png) |
| **Off**: RETURN at OFF | The other seven DIM with `NO RETURN`, and they turn nothing, as with the compressor's BLEND. RETURN is never dim. It isn't run and costs nothing; turned up again it starts with an empty memory, unless it is frozen (section 5) | [09](push-haze/09-return-off.png), [38](push-haze/38-frozen-return-off.png) |
| Playing | | [01](push-haze/01-granular.png), [03](push-haze/03-delay.png) |
| **Frozen**; frozen and stopped | Section 5 | [05](push-haze/05-granular-frozen.png), [06](push-haze/06-delay-frozen.png), [07](push-haze/07-frozen-stopped.png) |
| **Too much for the engine** | GRANULAR plays fewer grains than DENSITY asks for, before any voice of the song is dropped: `LIMITED`, 2x AMBER, X+10, 118 in DENSITY's column. DENSITY keeps its value, and `LIMITED` goes 1.5 s after the last grain was held back. The load's own readout says how bad it is. DELAY has nothing to give, so there only the readout | [10](push-haze/10-limited.png), [15](push-haze/15-frozen-alarm.png) |
| Tempo too slow for TIME or LOOP | `FOR 1/2` | [11](push-haze/11-tempo-too-slow.png), [37](push-haze/37-loop-too-slow.png) |
| Record on | `NO AUTO`: a turn is heard and kept, not recorded. FREEZE neither | [12](push-haze/12-record-on.png) |
| A step held | `NOT PER STEP`, all dim, and they turn nothing, a frozen delay's POSITION too. FREEZE works | [14](push-haze/14-step-held.png) |
| Delete held | Touch puts a control back to the song as it was loaded, one undo step | [13](push-haze/13-delete-held.png) |
| No song | `NO SONG` as today; Convert dark | |
| A popup, an open menu | The banner and the dock as on COMP | |

**Saved with the song:** the mode, both modes' eight values, spread, the sends and the shares. **Undo:** a step for each touch of an encoder, a send's too, and for a change of mode. All of these are unsaved work. A freeze and a frozen delay's POSITION are none of it.

## 8. What was left out, on purpose

SPREAD; free milliseconds (Eric's decision); DENSITY's steady half; automation; sends in steps; a dry/wet control (it is a send); a tap tempo of its own; the memory drawn as a wave; anything on HDMI while it isn't frozen.

## 9. Still open

Where the sends are kept, where they are tapped, where the return joins and what an older DeluQ does with a song's file are
the engine half's (`deluge/hosted/haze/haze_song.h`, `haze.h`). The freeze stays as dry as
it is: Eric heard it (2026-12-26). By ear, on the board: the lows below 180 Hz taken out ahead of GRANULAR; and the cost of both modes, which sets when `LIMITED`
begins.

## 10. The numbers, for tests

`push_haze.py` has these as functions, and `check()` its worked examples. v is a knob from 0 to 1. The memory M is 1022 ms (`hosted::haze::kMemory`). r = 2^(PITCH / 12).

| | |
|---|---|
| SIZE | g = 32 x 2^(3.4 v) ms; for r > 1 at most M / 4r. v 0, 0.71, 1: 32, 171, 338. At `+12 ST` at most 128 |
| POSITION, GRANULAR | v x (M - g x (1 + r)) ms. With the longest grain at `0 ST` it still reaches 346; the most is 982, SIZE 0 at `-24 ST` |
| DENSITY | The source's density = 0.62 + 0.38 v |
| SMOOTH, BLUR, FEEDBACK, REVERB | v, the source's texture, density, feedback, reverb |
| TONE | v < 0.5: lowpass at 16000 x 2^(18 (v - 0.5)) Hz. v > 0.5: highpass at 8000 x 2^(18 (v - 1)). Below 1000 whole Hz, then `1.0K` to `9.9K`, then `10K` |
| RETURN | 0: OFF. Else -48 to +6 dB in whole steps, the bar at (dB + 49) / 55 |
| TIME, LOOP | Fits if its length is at most M - 6 ms. At 126 BPM the last is `1/2`, at 100 `1/4.`. `1/2` at 100 sounds as `1/4`, `1/4.` at 60 as `1/8.`, `1/4` at 58 as `1/8`, `1/16.` at 20 as `1/16T`, anything at 7 as `MAX`. Bar: the place among those that fit, over their number less one |
| POSITION, frozen DELAY | 0 to floor((M - LOOP as it sounds) / a sixteenth) steps. At 126 BPM, LOOP `1/8`: 6; `1/4`: 4; `1/2`: 0 |
| Send | 0 to 50, the volume's own numbering and speed |

## 11. As built

- **`push_haze_page.*`** draws the page and FROZEN on the others, `surface_core.*` has the keys, the encoders and Convert,
  `haze_command_engine.*` what they do in the engine, and `engine_status::Haze` what the engine says of it. The tests are
  `haze_core_tests.cpp`, `push_haze_page_tests.cpp`, and the engine's `haze_song_tests.cpp`.
- **The pointer of a value exactly in the middle** stands on the bar's middle; the design's first pictures had it 1 px left,
  a rounding slip of the renderer.
- **DRUMS shows with Affect Entire on too**, since a kit's shares don't depend on it.
- **The HDMI screen while a WAV take has failed:** `HAZE FROZEN` takes that block's second line, the reason, as it takes the
  file's name. A first line on red or amber is then 4 px less high, and ends where the box begins.
- **Convert is taken as done at once**, for its light and the words, and the engine's own word counts from half a second
  later, or as soon as it agrees.
- **While a loaded song waits for its start** everything here works on the song that still plays. The new one starts with its
  own HAZE, unfrozen. **While the question before a load is up** nothing here does anything, but a held freeze ends when
  Convert is let go, however soon. **With a menu or the browser open** the page's encoders, its upper keys and Convert work,
  under the dock; the keys below are dark, as on the other pages. Browse leaves the page, and closing the browser shows the
  Device page, as from the compressor's.
