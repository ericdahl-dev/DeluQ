# Push 2 button LEDs: dim when a button does something

Design for Dex uvirjtad. Eric: "Are we able to half light the buttons on the Push? It's hard to tell what they do when
full dark." Yes. This document is the state table for every Push 2 button DeluQ maps. It changes LED values only and
adds no new controls. **Nothing here has been tried on the Push.**

![Every mode, 2 by 5](push-button-leds/contact-sheet.png)

The pictures (one SVG per mode in [push-button-leds/](push-button-leds/)) are made by
[push_button_leds.py](push_button_leds.py) from the same rule as the table. `push_button_leds_test.py` checks that rule
against the values in this text. If the text and a picture disagree, the text is right. The pictures draw dim levels
brighter than their real light output so the three states can be told apart on a screen. How dim a dim LED really looks
has to be judged on the Push.

## 1. The rule

1. **Bright** means the button is on, held or active: the Deluge's LED for it is lit, Mix is shown, Repeat is on, Setup
   is held, or the rate is the chosen one. Bright uses the values lit buttons already get (`litValue()`): 127 white on
   white buttons, and stock 126 green, 127 red or 122 white on RGB buttons.
2. **Dim** means the button does something here, but is not on.
3. **Off** means the button does nothing here, for example an arrow with no grid left that way. Every Push button
   DeluQ does not map also stays off (Stop Clip, Double Loop, Fixed Length,
   User, Add Device, Add Track, Up, Down, Accent, Octave Up, Octave Down, Select). They do nothing yet.
   Mute and Solo work everywhere, so they are never off: dim (stock 123), bright while held and for the selected
   track's state ([push-everyday.md](push-everyday.md) section 3).
   Convert is FREEZE: off with nothing to freeze, dim ready, bright while a freeze is held, and blinking 127 and 16, half
   a second each, while one stays ([push-haze.md](push-haze.md) section 5). `push_button_leds.py` draws a song without HAZE, where it is off.
4. **The Deluge's LEDs keep their meaning.** When the Deluge lights PLAY, RECORD, SHIFT and so on, the Push button
   is bright exactly as today. The only change is what an unlit Deluge LED shows: dim, not off. A button with a Deluge
   LED does **not** go bright just because it is held: bright on it always means the Deluge's LED, so it never shows a
   state the Deluge doesn't have. Only host buttons and the six mapped buttons with no Deluge LED go bright while held
   (section 3.1). This narrows Eric's "bright when held" on purpose (open question 8).
5. **A Deluge blink becomes bright/dim, not bright/off.** The mirror passes blinks on as on and off
   (`indicator_leds::blinkLed()`), so the off phase is now dim. This covers LOAD in the load UI, SAVE in the save
   UI and context menus, and RECORD while resampling. The master-record design made the same choice for Setup's
   recording pulse (127/16, "never reads as off"). Whether a 127/16 blink is still easy to notice must be judged on
   the Push (open question 3).
6. **The sidebar keeps the Deluge's colors, with one exception.** Scene and upper-row buttons show the Deluge pad
   they stand for. In a clip view, a black **scene** (audition) button becomes dim **124**, because there black does
   not mean "nothing": each square still auditions its row (section 3.3). Everywhere else black stays black. The pads
   are not part of this design.

### 1.1 What the host can tell apart, and what this design uses

The host knows:

- **Note view** (`NoteRepeatPage::inNoteView()`).
- **Mix shown**, and which host buttons are held.
- **Which Deluge LEDs are lit** (the mirror).
- **That a UI is open over the view**: the engine status's `menu` flag (`engine_status.cpp`: the current UI is not
  the root UI). The load UI sets it, but so does any menu, the sound editor or another browser. It says "a menu or
  browser is open", not "LOAD is open".
- **The arrangement is playing** (`arranger`). This is the playback mode, not the view on screen.
- **A clip view's row place**: the touch strip's `RowPlace`, present in a clip's view and absent in song view, the
  Arranger and menus.

It has no single "song view or clip view or arranger view" value, and it cannot tell which Deluge buttons act in which
view without a per-view list read from the firmware's button handlers. **This design chooses to keep every
Deluge-mapped button dim in every mode.** A Deluge button always reaches the Deluge, and most act in every view, alone or
in a combo (Shift, a held pad or a held clip). Turning some off per view (for example SYNTH, KIT, MIDI and CV in song
view with nothing held) is open question 7. It is not ruled out because the host can't do it.

**The browse column.** The load UI is detectable only as "a UI is open" (`menu`) plus the Deluge's own blink of LOAD.
This design changes no LED on `menu`. The column shows what the Deluge lights, and the arrows and Page go dark there
because the firmware reports no scrolling. Nothing in it is invented.

## 2. Values per button

White buttons: 0 off, **16 dim** (`kLedDim`: the white palette's dark gray, 32 of 128), 127 full. RGB buttons: the
value is an index into the RGB palette, and **16 on an RGB button is dark red, not gray**. Entries 1 to 63 hold
DeluQ's cube (entry = 16 r + 4 g + b by level, levels 0, 40, 120, 255). Entries 122 to 127 are stock: 122 white (204),
**123 light gray (64, 64, 64)**, 124 dark gray (20, 20, 20), 125 blue, 126 green, 127 red (Push 2 doc, Default Color
Palettes).

| Button (CC) | LED | Dim | Bright | Why this dim |
|---|---|---|---|---|
| Play (85) | RGB | **4** (0, 40, 0) | 126 green | Same hue as its lit green. A cube entry, so it needs DeluQ's palette. Before the palette is set, or if reading it fails: **123** gray (section 4). |
| Record (86) | RGB | **16** (40, 0, 0) | 127 red | Same reasoning, in red. Before the palette is set: **123**. |
| Automate (89) | RGB | **123** | 122 white | Its lit color is white, so its dim is gray. 123 is stock: right from the first message, with no wrong tint and no palette dependency. 64 of 204 is about 31%, close to the white buttons' 25% (32 of 128). |
| Lower row 1-8 (20-27) | RGB | **123** | 122 white | As Automate. |
| Scene buttons (36-43) | RGB | the Deluge's color; black in a clip view: **124** | the Deluge's color | Sidebar: the audition or section column (section 3.3). 124 is stock (20, 20, 20): no palette dependency, and no Deluge color maps to it (each has a channel of 40 or more), so it never passes for a real dim Deluge color. In Note view with Repeat on: **21** (40, 40, 40) for rates not chosen and **63** white for the chosen one, as `note_repeat_page.cpp` sends today. |
| Upper row (102-109) | RGB | the Deluge's color | the Deluge's color | Sidebar: the mute or clip-status column. |
| Every other mapped button | white | **16** | 127 | `kLedDim`. Its white value is kept when DeluQ rewrites entry 16's r, g and b, so it is right from the start. |

**Judge on the Push:** 40/255 (entries 4 and 16) may be too faint on a button LED. The fallbacks are the cube's
120-level entries: **8** (0, 120, 0) for Play and **32** (120, 0, 0) for Record. They are brighter but closer to lit. If
123 is too strong for Automate and the lower row, the fallback is 124 (20, 20, 20), but that is likely too faint.

**Never use `kLedDim` on an RGB button.** Implement dim values as a table beside `kLitColors` (for example
`dimValue(cc)`), not as a constant.

## 3. The state table

Cells give the state and the palette index: **off 0**, **dim N**, **bright N**. "dim 16 / bright 127 (LED)" means dim,
and bright while the Deluge's LED for it is lit. Columns:

- **Session / Clip**: normal, Note view off. Session, Clip and the arranger are the same for the buttons (section 1.1); the scene buttons split song view from clip view (section 3.3).
- **Note**: Note view, Repeat off.
- **Note, repeat**: Note view, Repeat on.
- **Mix**: the Mix page shown, over any view. Nothing changes from the view underneath except Mix itself and, since the
  page has keys, the buttons above and below the display (CC 102 to 109 and 20 to 27): push-mix-page.md section 14 has
  theirs, not the tables below.
- **Setup held**: no WAV take running.
- **Browse**: the Deluge's load UI. Only the Deluge's LEDs tell it apart.

### 3.1 Deluge-mapped buttons (kButtons)

| Button (CC) | Deluge | Session / Clip | Note | Note, repeat | Mix | Setup held | Browse |
|---|---|---|---|---|---|---|---|
| Play (85) | PLAY | dim 4 / bright 126 (LED) | same | same | same | same | same |
| Record (86) | RECORD | dim 16 / bright 127 (LED); blinks 127/16 when resampling | same | same | same | same; a **combo target** (Setup + Record = WAV take) | same |
| Shift (49) | SHIFT | dim 16 / bright 127 (LED) | same | same | same | same | same |
| Session (51) | SONG | dim 16 / bright 127 (LED) | same | same | same | same | same |
| Clip (113) | CLIP | dim 16 / bright 127 (LED) | same | same | same | same | same |
| Note (50) | KEYBOARD | dim 16 / bright 127 (LED) | bright 127 (the Deluge lights KEYBOARD) | same | same | same | same |
| Undo (119) | BACK | dim 16 / bright 127 (LED) | same | same | same | same | same |
| Browse (111) | LOAD | dim 16 / bright 127 (LED) | same | same | same | same; a **combo target** (Setup + Browse = share sync) | **blinks 127/16** (the Deluge blinks LOAD) |
| New (87) | SAVE | dim 16 / bright 127 (LED) | same | same | same | same | whatever the Deluge sets for SAVE (`load_ui.cpp`) |
| Scale (58) | SCALE | dim 16 / bright 127 (LED) | same | same | same | same | same |
| Layout (31) | CROSS SCREEN | dim 16 / bright 127 (LED) | same | same | same | same | same |
| Tap Tempo (3) | TAP TEMPO | dim 16 / bright 127 (LED) | same | same | same | same | same |
| Automate (89) | LEARN | dim 123 / bright 122 (LED) | same | same | same | same | same |
| Delete (118), Duplicate (88) | (host: Session's clips) | dim 16 in song view, off elsewhere; bright 127 held. Delete on the Device page: its own | same | same | same | same | same |
| Quantize (116) | (host: quantize) | dim 16 in a clip's view, off elsewhere; bright 127 held | same | same | same | same | same |
| Repeat (56) | TRIPLETS | dim 16 / bright 127 (LED) | **dim 16** (note repeat off; was off 0) | **bright 127** | as the view under it | as the view | as the view |
| Device (110) | The host's Device page; AFFECT ENTIRE with Shift (push-device-page.md, section 6) | bright 127 with the Device page open, else dim 16; while Shift is held, AFFECT ENTIRE's LED | same | same | same | same | same |
| Lower 3 (22) | SYNTH | dim 123 / bright 122 (LED) | same | same | same | same | same |
| Lower 4 (23) | KIT | dim 123 / bright 122 (LED) | same | same | same | same | same |
| Lower 5 (24) | MIDI | dim 123 / bright 122 (LED) | same | same | same | same | same |
| Lower 6 (25) | CV | dim 123 / bright 122 (LED) | same | same | same | same | same |
| Lower 1 (20) | upper gold knob push | dim 123 / **bright 122 while held** | same | same | same | same | same |
| Lower 2 (21) | lower gold knob push | dim 123 / bright 122 while held | same | same | same | same | same |
| Lower 7 (26) | X encoder push | dim 123 / bright 122 while held | same | same | same | same | same |
| Lower 8 (27) | Y encoder push | dim 123 / bright 122 while held | same | same | same | same | same |
| Master (28) | select encoder push | dim 16 / bright 127 while held | same | same | same | same | same |
| Metronome (9) | tempo encoder push | dim 16 / bright 127 while held | same | same | same | same | same |

**Bright while held:** the last six have no Deluge LED. `indicator_leds.h` has none at x 0 or x 4, so today they are
always dark, which is the heart of Eric's complaint. Lighting them while held costs no Deluge meaning and shows that the
press arrived. (The manual's "the lower-row buttons 1-8 light white when the Deluge LED they stand for is lit" is true
only for 3 to 6.) Spec 9.1 puts TAP_TEMPO on Metronome too and LEARN on User. The code puts LEARN on Automate and
TAP_TEMPO on Tap Tempo only. This table follows the code.

### 3.2 Host buttons

| Button (CC) | Session / Clip | Note | Note, repeat | Mix | Setup held | Browse |
|---|---|---|---|---|---|---|
| Mix (112) | **dim 16** (was off 0) | dim 16 | dim 16 | **bright 127** | as the mode under it | dim 16 |
| Setup (30) | **dim 16** (was off 0) | dim 16 | dim 16 | dim 16 | **bright 127** | dim 16 |
| Left arrow (44) | dim 16 when there is more grid left, else off 0 (as today) | same | same | same | same | same, usually off |
| Right arrow (45) | dim 16 when there is more grid right, else off 0 (as today) | same | same | same | same | same, usually off |
| Page Left (62) | dim 16 when a bar back is possible, else off 0 (as today) | same | same | same | same | same, usually off |
| Page Right (63) | dim 16 when a bar on is possible, else off 0 (as today) | same | same | same | same | same, usually off |

- **Setup and the WAV take** (`Take::setupLed()`, master-record.md 4.2). When a take is not idle, the take's pattern
  wins over the hold. Recording is 127/16 at 1 Hz. A gap is 127/0 at 2 Hz. An error is 127/0 at 4 Hz for 5 s.
  **Starting and stopping change from steady 16 to steady 127**, because 16 is now idle. The press that starts or
  stops a take is made with Setup held, so 127 also matches the hold. Idle changes from 0 to 16, and held is 127.
  This changes master-record 4.2 (open question 2). **One writer for CC 30:** the runner's `setupLed()`, told by the
  core whether Setup is held. Today the runner calls it only `if (wavTake)`; the writer has to run whether or not a WAV
  take exists, or idle 16 and held 127 are never sent. `Core::blank()` still zeroes it at start and stop, and the runner's last-sent value
  resets to 0 with it, as today.
- **Arrows and Page are unchanged.** They never go bright and are dim only when they can move. One gap remains: Page is
  dark wherever it acts as an X knob click (something held, song view's grid, menus), although it works there. The
  firmware's `scroll_command::Possible` cannot tell "can't move" apart from "acts as a click". Fixing that needs a
  new bit from the firmware, which is outside this ticket (open question 5).
- **Setup held: no other button changes.** Record and Browse are the combo targets and keep their values. Every other
  button still reaches the Deluge with Setup held, so it stays dim. "Browse blinking while Setup is held" is already on
  the manual's Coming list. It is a separate feature and is not designed here.

### 3.3 Sidebar

**The rule for a scene button:** in Note view with Repeat on, the rates (21 / 63). Otherwise, if the clip view is up
(the strip's `RowPlace` is present: `rowPlace()` in `touch_strip_engine.cpp`, true only while the current UI is
`instrumentClipView`) and the Deluge's color is black, **dim 124**. Otherwise, the Deluge's color, with black as off 0.
The upper row always shows the Deluge's color, with black as off 0.

Why the clip view differs: the Deluge's audition column is black there although every square auditions its row.
In a synth clip every audition square but the root's is black (`instrument_clip_view.cpp` around line 6660). In a kit
clip only the selected drum is lit (around line 6634). Black there means "not the root" or "not selected", not
"nothing". In song view the section column's black means no section there, which the off rule already covers.

| Buttons (CC) | Song view | Clip view (synth, kit, MIDI, CV) | Note | Note, repeat | Mix | Setup held | Browse |
|---|---|---|---|---|---|---|---|
| Scene 1-8 (43 top to 36 bottom) | the Deluge's section color; black = off 0 | the Deluge's audition color; **black = dim 124** | the Deluge's colors; black = off 0 | **the rates:** chosen **bright 63**, others **dim 21** (as today) | as the view under it | as the view | off 0 for black (a UI is up: no `RowPlace`) |
| Upper row 1-8 (102-109) | the Deluge's clip-status color; black = off 0 | the Deluge's mute color; black = off 0 | same | same | same | same | same |

Known gaps: the host can't tell the **Arranger** from song view: neither has a `RowPlace`. The Arranger's audition
column is black unless pressed, yet it auditions (`arranger_view.cpp:695`), so it stays dark there. The **audio clip
view** and the **automation editor** have no `RowPlace` either, so their black squares stay off. Fixing that needs a
view signal from the firmware. `RowPlace` is also absent while a menu or the sound editor is open over the clip
view, so the black squares go off there until it closes. And `RowPlace` is polled about every 20 ms, so 124 can lag
the clip view's arrival by that much.

## 4. The palette and start-up

- **Before the palette read ends**, entries 1 to 63 still hold the Push's stock colors. Pads and sidebar briefly show
  a wrong tint, a known transient. White buttons (16, 127) and the stock RGB entries (122, 123, 126, 127) are right
  from the first message.
- **Play and Record wait for DeluQ's colors.** They are the only buttons whose dim is a cube entry (4, 16). Until
  `PushPalette::set()` they show **123** gray. When the palette is set, the surface resends those two CCs, and only if
  they are dim. If the read gives up (`PushPalette::gaveUp()`), entries 1 to 63 stay stock for the whole run, and Play and
  Record stay at 123 until the Push is plugged in again. They never show a random stock hue.
- `stop()` is **unchanged**: every button black (`blank()`), the palette restored, the Push given back to Live.

## 5. Transitions

Each transition sends only the CCs whose value changes. Keep one last-sent value per mapped CC, like
`scrollLedsSent_`, and send only on a difference.

| Event | Sent |
|---|---|
| `start()` | `blank()` (all 65 off, as today). Then every mapped button's value: bright where the Deluge LED is lit (as today), and **dim for the rest** (new). About 30 more CCs, sent once. Then arrows, Page, Mix and note repeat as today. **Setup:** the runner's writer sends 16 just after `blank()`, whether or not a WAV take exists (its last-sent value resets to 0 with `blank()`). |
| Clip view up / gone (`RowPlace` appears / disappears) | Each scene button whose Deluge color is black: 124 / 0. |
| A Deluge sidebar pad changes color while the clip view is up | That scene button: `sceneValue()`, so black is 124. |
| Palette set | Play and Record, if dim: 123 changes to 4 and 16. |
| A Deluge LED changes (`fromPanel`) | That button: bright, or **dim** in place of 0. A blink is the same change repeated. |
| Mix pressed (shown) / again or a view button (hidden) | Mix 127 / Mix **16** (was 0), and the 16 buttons round the display (push-mix-page.md section 14 / the tables above). |
| Setup pressed / released | Setup 127 / 16 (unless a take is not idle: the take's pattern). |
| Lower 1, 2, 7, 8, Master or Metronome pressed / released | That button bright / dim. |
| Entering Note view | Repeat: 127 if on, else **16** (was 0). The scene buttons get the rates if Repeat is on. |
| Leaving Note view (`handOver`) | Repeat: TRIPLETS' value, bright or **dim 16** (was 0). The scene buttons get the Deluge's colors back. |
| Repeat on / off in Note view | Repeat 127 / **16**. The scene buttons get the rates / the Deluge's colors back. |
| Rate chosen | Old rate 21, new rate 63 (as today). |
| Window moved, or the firmware's `Possible` changes | Arrows and Page, as today. |
| `stop()` | All black, as today. |

No flood: apart from `start()`, every event sends at most the buttons it names. A Deluge blink sends one CC per phase,
the same count as today.

## 6. Open questions for Eric

1. **Black audition squares in a clip view: dim 124 (proposed), or off?** The evidence: in the firmware, a synth clip
   shows every audition square but the root's black (`instrument_clip_view.cpp` around line 6660), and a kit only the
   selected drum's (around line 6634), yet each one auditions. So black there doesn't mean "does nothing", and the
   off rule would hide working buttons. 124 (20, 20, 20) over 123 (64, 64, 64): it is fainter than any real Deluge
   color (every one has a channel of at least 40), so it can't be mistaken for one, and it sits well below the
   lower row's 123 gray. If it is too faint on the Push, fall back to 123. Song view's black (no section) stays off,
   and so does the mute column's black. The Arranger stays dark too (a known gap, section 3.3).
2. **Setup's LED:** idle 16 (was 0), held 127, and starting/stopping changing from 16 to 127. This changes the WAV
   take's LED design (master-record.md 4.2). OK?
3. **Blinks as 127/16 instead of 127/0** (Browse in the load UI, Record when resampling, New when saving): still easy
   to notice? If not, Deluge blinks could keep 0 for their off phase while steady unlit LEDs go dim. That rule is a
   little harder to implement (the surface would need to tell a blink from a steady off).
4. **Dim levels:** Play 4 and Record 16 (40/255) or the brighter 8 and 32 (120/255)? Gray 123 for Automate and the
   lower row? Judge on the Push. Note that the rates' dim 21 (40, 40, 40) and the lower row's 123 (64, 64, 64) are
   close grays. They never share a row, but if they look the same on the Push the rates could move to 124.
5. **Page dark where it works as an X click** (section 3.2): leave it, or file a ticket for a firmware bit?
6. (Separate ticket suggested, not an LED question: the Push 2 prints 1/32t on the top scene button and 1/4 on the
   bottom, while DeluQ's `rateOf()` puts 1/4 on top.)
7. **Off per Deluge view?** Every Deluge-mapped button is dim in every mode (section 1.1). Some may do nothing in some
   views, for example SYNTH, KIT, MIDI and CV in song view with nothing held, or TRIPLETS in song view. Turning them off
   there needs a per-view list taken from the firmware's button handlers and a view signal the surface doesn't have
   yet. Worth a follow-up ticket?
8. **Held buttons with a Deluge LED:** stay dim while held (proposed), or go bright while held as your rule's wording
   says? Bright-while-held would mean a lit LED no longer always means the Deluge's state.

## 7. Not in this design

Pads, the touch strip and the display do not change. No new button gets a job, and the unmapped buttons stay off.
Per-Deluge-view dimming of the Deluge buttons is out too: it needs a per-view list from the firmware (section 1.1,
open question 7). Browse's Setup hint
blink stays on the manual's Coming list. When this is built, the pull request updates the manual: [Buttons](../manual.md#buttons),
the arrow and Page lights, and note repeat's "Lit white while on".
