# The HDMI screen: the dashboard and a large Mix page

The design for the UNO Q's 1920 x 1080 HDMI screen after the Push 2 Mix page (Dex h7kcfnoi). Eric saw the Push Mix
page in track colors and said: "I think there's room for the dashboard info and a larger more detailed mix page." This
is that screen. **Status: approved by Eric on 2026-12-17 (section 13) and being built (Dex h7kcfnoi).** Sections 1 to
12 are the design; section 13 is what was decided; section 14 is for whoever builds it: the seams, the data, the rules
that are easy to get wrong, and the C++ that already exists.

The pictures are made by [hdmi_mix_page.py](hdmi_mix_page.py) (standard library only). It reuses the Push page's
renderer, [push_mix_page.py](push_mix_page.py), for the host's 5x7 glyphs, the RGB565 colors and the track colors, so
both screens say the same thing in the same colors. Every picture in [hdmi-mix-page/](hdmi-mix-page/) is 1920 x 1080,
pixel for pixel. `python3 docs/ux/hdmi_mix_page.py --sheet PATH` also writes a contact sheet of every case at half
scale (every other pixel), so its thinnest lines can drop out. Judge sizes on the 1:1 pictures. `hdmi_mix_page_test.py`
checks the rules below. If this text and a picture disagree, this text is right.

The screen is read-only, as it is today: it shows, it takes no input.

## 1. What changes from today's screen

Today ([manual, The HDMI screen](../manual.md#the-hdmi-screen)) the top 320 rows are the Push's display mirrored at 2x,
and under it is a gray dashboard: the song, the track last worked on, five tiles and a gray meter for each track. The
new screen keeps every piece of the dashboard's information. It drops the permanent mirror (section 2) and uses the room
for a Mix page in track colors that shows more than the Push can:

- up to 64 tracks at once, where the Push shows 8;
- each track's peak and its live level as numbers, not only as a meter;
- SOLO, MUTE and CLIP OFF as words, the track's number, type and full name (two lines when the strip is wide);
- with 1 to 4 tracks, strips twice as wide with larger numbers, centered (section 5);
- Session or Arranger, the selected track, and how many tracks there are, beside the song.

## 2. The mirror: decided

**Decided (Eric, 2026-12-17): the permanent Push mirror is off the HDMI screen. The Push's picture shows only while the
Deluge has a menu open, as a panel over the top of the mix.** Later, when the engine gives it, only the Deluge's OLED
image shows, docked at 4x, instead of the whole Push picture.

Why:

1. **It repeats the Push.** When the Push is on its Mix page, the mirror is a 1920 x 320 copy of a smaller version of the
   page under it. When the Push is on another page, the mirror shows pads, clips or the OLED, which the player is already
   looking at on the Push at arm's length. The Push's text is 7 and 14 px, so even at 2x the mirror's text is 14 and
   28 px: the smallest on today's screen.
2. **It costs a third of the screen.** 320 rows are 30% of 1080. Without it, the meters can be 702 px tall rather than
   about 300, and there is room for 32 tracks with names, or 64 with numbers.
3. **It is still needed for menus.** While the Deluge shows a menu (the sound editor, Browse, settings), its OLED is the
   only place that menu is drawn, and the HDMI screen has no other copy of it. `engine_status::Status::menu` already says
   when one is open, and `SharedMirror::pixels` already holds the Push's picture. So the panel can be built now with data
   that is already there ([menu](hdmi-mix-page/menu.png)).
4. **Cropping only the OLED out of the Push's picture isn't reliable.** Where the OLED sits in the Push's picture depends
   on which Push page is up (docked at 2x on the Mix page, at 3x centered on the others), and the kiosk can't tell which.
   The clean version needs the OLED image itself (768 bytes) in `SharedMirror`: **needs data** (section 11).

The panel: the Push's 960 x 160 picture (`SharedMirror::pixels`) at 2x, 1920 x 320, at x 0-1919, y 184-503, with a
4 px WHITE line above it (y 180-183) and under it (y 504-507). Its whole rectangle is x 0, y 180, 1920 x 328. It covers
the tops of the first row of strips and the dB scale labels beside them; the rest keeps moving. It shows while either:

- `Status::menu` is set, or
- the popup (section 8) is showing but has no text (`kind` not `none`, `text` empty): the firmware drew it in a way the
  host can't read, so the Push docks the OLED's picture, and the Push's picture is the only copy of it.

Overs wait while it shows (every track's `Ballistics` is updated `covered`), and a string its bottom edge (y 508) would
cut in two isn't drawn, nor a SOLO or MUTE box it would cut (in Arranger, a full strip's MUTE box at y 496-545; a wide strip's SOLO box at
y 506-565), as under
the banner (section 8).

The panel is the one place on the screen with text under 28 px: it is the Push's own picture, whose 1x labels come out
14 px. It is for reading a menu from close by, not across a room. Its top line also repeats the header (song, transport),
because it is the whole Push picture; the OLED-only dock that the needs-data field allows doesn't.

## 3. Type

One font: the host's own 5x7 capitals in a 6-pixel cell (`kFont`, `font5x7.cpp`), drawn at whole scales, as today's
dashboard and the Push page draw it. No new font. A string of n characters is (6n - 1) x scale pixels wide and 7 x scale
high.

| Scale | Height | Used for |
|---|---|---|
| 12 | 84 px | ENGINE STARTING, ENGINE NOT RUNNING, NO SONG |
| 11 | 77 px | Bar.beat to bar 999: the largest thing on the screen while playing |
| 10, 8 | 70, 56 px | Popup banner (10; 8 when the text is longer than 30 characters); BPM (8); bar.beat from bar 1000 (10), from bar 10000 (8); a track's peak in wide strips (10: never larger than bar.beat to bar 9999) |
| 9 | 63 px | Level in wide strips |
| 7 | 49 px | A track's peak, in full strips |
| 6 | 42 px | Song name, health values, peak in half and quarter strips, level in full strips; SOLO and MUTE in wide strips |
| 5 | 35 px | Level in half strips; SOLO and MUTE in full strips; the heading and the name in wide strips |
| 4 | 28 px | **The smallest anywhere.** Labels, names, track numbers and types, tick labels, peak in mini strips |

Nothing is drawn below scale 4 (28 px), the size of today's dashboard labels, which Eric found fine from his seat. The
test checks every string in every picture. The one exception is the menu panel (section 2), which is the Push's picture
copied as pixels.

How far each size reads, on a 24-inch 1080p monitor (0.28 mm a pixel), by the usual rule that text reads to about 200
times its height: scale 4 to about 1.5 m, scale 6 to 2.3 m, scale 7 to 2.7 m, scale 11 to 4.3 m. So the values a player
looks for from a distance (bar.beat, BPM, health, peaks, the alarm boxes) are the large ones, and the names and labels are
for a closer look. On a 32-inch screen all of these go a third further.

## 4. Colors

The Push page's colors (its section 4), unchanged, as 24-bit values on the kiosk's XRGB picture. On black unless said.

| Name | RGB565 | Shown as | Contrast | Used for here |
|---|---|---|---|---|
| WHITE | 0xFFFF | #FFFFFF | 21 | Song, bar.beat, BPM, names, peak line, banner and panel frames |
| TEXT | 0xCE59 | #CECBCE | 13.1 | Peak and level values, health values, the selected track's name in the header |
| DIM | 0x8C71 | #8C8E8C | 6.4 | Labels, numbers and types, tick labels, quiet text, STOP, CLIP OFF, ENGINE STARTING |
| GREEN | 0x4E2D | #4AC76B | 9.7 | Level to -6 dB, play |
| AMBER | 0xFD00 | #FFA200 | 10.4 | Level -6 to 0 dB, MUTE, warnings |
| RED | 0xFACA | #FF5952 | 6.8 | Level over 0 dB, alarms, record, ENGINE NOT RUNNING |
| BLUE | 0x5D7F | #5AAEFF | 8.9 | SOLO |
| TROUGH | 0x2124 | #212421 | 1.3 | An empty meter |
| LINE | 0x4208 | #424142 | 2.0 | The rule under the header, quiet tiles' outlines: decoration only |

Track colors: `trackColor()` of the track's hue, lightened to 7:1 on black, and dimmed (3/5 of each channel) for a track
the engine wouldn't play, exactly as on the Push. Black text on any track color has at least 7:1. The test checks the
contrast of every string against what it is drawn on (at least 4.5:1).

Color is never the only sign: SOLO, MUTE, CLIP OFF, CLIP, RECORDING and STOP are words, an over has its `+` and a red box,
and the selected track also has its name in the header.

For a dark stage, large fills are kept for things that are wrong: an alarm or warning tile, an over's box, the ENGINE NOT
RUNNING band. The selected track's name key (216 x 92 at most) is the only other fill, and it is drawn so that it never
has an alarm box's shape: a 2 px WHITE frame, a 2 px black gap, then the track color. A red track's selected key then
doesn't read as an alarm (section 13). The popup banner is white on black inside a white frame, not a white bar, as on
the Push.

**MAGENTA** (0xF81F) appears only in the [needs-data](hdmi-mix-page/needs-data.png) picture, to mark what the engine
doesn't give yet. It is never on the real screen; the test checks that no other picture has it. (The popup picture had
it until popup text was chosen as the first field to build: it comes in `SharedMirror` version 4, section 11.)

On the kiosk's 32-bit picture an RGB565 color is widened by repeating its top bits, as `hdmi_mirror.cpp` already does
for the Push's frame: red `r << 3 | r >> 2`, green `g << 2 | g >> 4`, blue `b << 3 | b >> 2`. That gives the "Shown as"
column. Use the Push page's constants (`surface::mix::color`, `trackColor()`, `dimmed()`), not the old dashboard's
`kTextColor`, `kLineColor` and `kAlertColor`, which are other grays and another red. LINE (0x4208) isn't in
`mix::color` yet: add it there.

## 5. The layout

Positions are x, y, width, height in pixels on the 1920 x 1080 screen; text positions are the top left of its first glyph.

| Part | Where |
|---|---|
| Header: the dashboard's information | y 0-159, then a 2 px LINE rule at y 160 |
| dB scale labels | Right edge x 92, beside full strips only: -12, -24, -36 |
| Mix area: the strips | x 104-1895, y 176-1071 (1792 x 896) |

### The header

| Element | Where | What |
|---|---|---|
| Song | 24, 16; scale 6, WHITE | The song's name in capitals, at most 16 characters (`readout::fitName()`: cut keeping a number at the end). UNSAVED SONG if it has none. NO SONG, DIM, if none is loaded |
| Mode and count | 24, 76; scale 4, DIM | `SESSION - 8 TRACKS` or `ARRANGER - 8 TRACKS` (`1 TRACK` for one). The first number is the strips drawn (section 6), the second `Status::trackCount`; when they differ: `SESSION - 48/50 TRACKS`. Not shown with no song |
| Selected | 24, 116; scale 4 | `SELECTED` in DIM; then at x 240 the current track's name (`Status::current.name`, capitals, `fitName()` to 10) in TEXT. Neither shows when `Status::current.kind` is `none` or with no song |
| Bar.beat label | 628, 12; scale 4, DIM | `BAR.BEAT`; while recording, `RECORDING` in RED after it at x 860 |
| Play state | 628, 58; 56 x 56 | Playing: GREEN triangle. Recording: RED disc. Stopped: DIM square, 48 x 48 at 632, 62 |
| Position | 700, 50; scale 11 | `12.3`, WHITE; `COUNT`, WHITE, while counting in; `STOP`, DIM, when stopped. Its place is x 700-1055, 356 px: it ends **48 px short of the BPM** (x 1104), whatever the bar and the tempo. 5 characters fit at scale 11 (bar 999, `COUNT`, `STOP`). A longer one is drawn at the largest scale at which it fits, `(6n - 1) x scale <= 356`, never under scale 4, on the same bottom line (y 127, so y = 127 - 7 x scale): `1070.1` and `9999.4` at scale 10 (y 57), `10000.1` and `99999.4` at scale 8 (y 71), `100000.1` at 7. So bar 999 to bar 1000 is the first step down, and the most common size in a long song (Eric's HEADLESS sits at bar 1070) is scale 10, 70 px. The BPM is left-aligned at x 1104, so its value never changes the gap: `100.0`, `999.9`, `1000` and `99999` give the same scale. Why 48 px: in the first live grab, `1070.1` at scale 11 ended 19 px from `100.0`, and the ink gap between the two (38 px with the `1`'s blank columns) was smaller than the gap inside the position after its point (`.` then `1`: 4 blank font columns, 44 px), so the screen read `1070.1100.0`. 48 px is more than that widest inside gap at any scale up to 11, so the gap between the fields is always the widest on the line (one character cell of the BPM's scale 8 too). The play state and position follow the Push's `Model::update()`: not playing is stopped; playing and recording is recording (also while counting in to a recording) |
| BPM | 1104, 12 / 50 / 118 | `BPM` (scale 4, DIM), the tempo (scale 8, WHITE: `100.0`; from 999.95, no decimal; held to 0 - 99999, a NaN shown as 0.0, so at most 5 characters, 232 px; anything wider is drawn as the position is, at the largest scale that fits its 240 px, bottom line y 106), then `INT CLOCK` or `EXT CLOCK` (scale 4, DIM) |
| Health tiles | 268 x 72 each: LOAD at 1352, 6; CPU at 1628, 6; UNDERRUNS at 1352, 82; OUTPUT at 1628, 82 | Label 10 px in from the tile's left, in scale 4, at y+22 (`LOAD`, `CPU`, `OUT`: the output's peak in dBFS) or y+6 and y+38 (`UNDER`/`RUNS`); value at y+15, right-aligned 12 px from the tile's right edge, in scale 6. Quiet: 2 px LINE outline, DIM label, TEXT value. Section 7 for the others. Values as on the Push: LOAD `5%` (at most `999%`), CPU `19%`, UNDERRUNS the count (`1K+` from 1000), OUT whole dBFS, `-INF` under -60, or `CLIP` |

The tiles have fixed places, so nothing moves when one lights. `CPU` is the board's, which the kiosk reads from
`/proc/stat` itself; it has no warning of its own (decided, section 13).

### The strips: how many, and how big

A strip is one track. Strips are in the Session grid's order (`Status::grid`), left to right and then the next row, as
on the Push. A row is one Push bank of 8 up to 32 tracks, so bank 2 on the Push is row 2 here.

| Tracks | Strips | Strip size | Template |
|---|---|---|---|
| 1-4 | 4 columns, 1 row, centered | 448 x 896 | wide |
| 5-8 | 8 columns, 1 row, centered | 224 x 896 | full |
| 9-16 | 8 columns, 2 rows | 224 x 444 | half |
| 17-32 | 8 columns, 4 rows | 224 x 218 | quarter |
| 33-64 | 16 columns, 4 rows | 112 x 218 | mini |

The template is chosen by the number of places, `min(gridCount, 64)`, not by `trackCount`.

Strip i's box: x = 104 + shift + (i mod columns) x width, y = 176 + (i div columns) x (height + 8). With one row
(1 to 8 places) and fewer places than columns, the row is centered: shift = (columns - places) x width / 2, so the black
is shared on both sides; otherwise shift is 0. Its contents are drawn 4 px inside its left and right edges, so strips
have an 8 px gap. Past 8 places, rows fill left to right and the rest is black (a kNotListed place is still a place), and
the dB scale labels are drawn only beside rows that have a track.

| Places | Strip boxes (x; all at y 176, 896 high) |
|---|---|
| 1 | 776 (448 wide) |
| 2 | 552, 1000 |
| 3 | 328, 776, 1224 |
| 4 | 104, 552, 1000, 1448 |
| 5 | 440, 664, 888, 1112, 1336 (224 wide) |
| 6 | 328 and on, every 224 |
| 7 | 216 and on |
| 8 | 104 and on |

Why wide strips to 4: at 448 px, 4 strips fill the 1792 px mix area and 5 would not fit. With 1 to 4 tracks the strips are
twice as wide, the meter nearly three times as wide (200 px), the peak 70 px high and the level 63 px: by section 3's rule the peak
reads to about 3.9 m (a full strip's, 2.7 m) and the level to 3.5 m (2.3 m), and the name gets 14 characters a line. The
peak stays at scale 10 so it is never larger than bar.beat (scale 10 from bar 1000), which stays the largest thing on the
screen. The height doesn't grow: 702 px is already the most the mix area
allows. Why centered: with 2 tracks (the first live grab) the strips sat at the left and the right two-thirds was black;
centered, the meters sit under the header's bar.beat, and the black is even on both sides. The test checks that 64 strips fit on the screen without
overlapping, and the renderer refuses to draw anything outside its strip.

The dB scale is labeled only beside full and wide strips (their meters have the same rows), and without `0`: a label in the peak number's row would read as part of
it (`0 -3`). Beside wide strips `-12` is left out too: its row (y 456-483) is the wide level number's (y 412-474), and
it would read as `-12 -16`; the tick cut still carries -12. The 0 dB tick is also where the meter turns red. In half, quarter and mini strips the tick cuts carry the
scale, at the same dB everywhere.

Why rows and not narrower strips: at 16 or 32 across, a strip is 112 or 56 px wide, which fits 4 or 2 characters of
scale-4 name. Two rows of 8 keep names whole to 16 tracks, and four rows of 8 to 32.

### The strip templates

Offsets are from the strip's top left after the 4 px inset (so x 0 is the strip's x + 4, and the strip is 440, 216 or
104 px wide). Meter positions are x, y, w, h.

| Element | wide (440 x 896) | full (216 x 896) | half (216 x 444) | quarter (216 x 218) | mini (104 x 218) |
|---|---|---|---|---|---|
| Heading: number and type | 6, 4; scale 5 | 6, 4; scale 4: `3 SYNTH`, or `TRACK 3` (below), DIM; WHITE if selected | 6, 4 | number and name in the key, no type | number only, in the key |
| Color bar | 0, 40; 440 x 8 | 0, 40; 216 x 8 | 0, 40 | none: the key's outline | none |
| PEAK label | 6, 60 | 6, 60 | 6, 56 | none | none |
| Peak value | 6, 96; scale 10 | 6, 96; scale 7 | 6, 88; scale 6 | 6, 48; scale 6 | 6, 84; scale 4 |
| LEVEL label | 6, 200 | 6, 160 | 6, 140 | none | none |
| Level value | 6, 236; scale 9 | 6, 196; scale 6 | 6, 172; scale 5 | 6, 100; scale 4, DIM | none |
| SOLO box | 0, 330; 154 x 60; text scale 6 | 0, 260; 131 x 50; text scale 5 | 0, 222; 108 x 44; scale 4 | 0, 134; 108 x 36 | 0, 128; 36 x 36, `S` |
| MUTE box, or CLIP OFF | 0, 402; as SOLO; `CLIP OFF` one line | 0, 320; as SOLO | 0, 272; as SOLO | 0, 176; as SOLO; `OFF`, not `CLIP OFF` | 0, 170, `M`; no CLIP OFF |
| Meter | 208, 60, 200, 702 (13 px a dB) | 140, 60, 68, 702 (13 px a dB) | 140, 56, 68, 324 (6) | 140, 48, 68, 162 (3) | 78, 84, 22, 126 (2.3) |
| Fader mark | 410; 18 x 35 | 210; 10 x 19 | 210; 10 x 19 | 210; 8 x 15 | 102; 6 x 11 |
| Ticks | 0, -12, -24, -36 dB; 2 px cuts | 0, -12, -24, -36 dB; 2 px cuts | the same | the same, 1 px | 0, -24; 1 px |
| Name key | 0, 800; 440 x 92; two lines, scale 5, 14 characters | 0, 800; 216 x 92; two lines | 0, 392; 216 x 48 | 0, 0; 216 x 40: `2 SUB BA` | 0, 0; 104 x 40: `33` |
| Name under the key | | | | | 0, 46: 4 characters, TEXT |

The wide meter has the full meter's rows (same y, same height), so the tick rows are the same. It sits at x 208-407, so
it belongs to its own numbers: with the widest peak (3 characters) it is 32 px from its own peak and 46 px from the next
strip's (the 32 px left at its right, the 8 px gap and the next strip's 6 px). A 224 px meter would end 22 px from the
next strip's peak and read as that strip's. The widest strings beside a wide meter: a peak of 3 characters (`-47`,
`+12`) at scale 10 is 170 px, x 6-176; the level at scale 9, 153 px; `CLIP OFF` at scale 4, 188 px, x 6-194; all clear
of the meter at x 208. The over box is 200 px wide (x 0 to 8 px short of the meter), 78 high (y 92-169).

**Fader mark** (Dex 7y6ku274; Eric said yes to it on 2026-12-22): the Push page's
([push-mix-page.md](push-mix-page.md), section 13), with the same meaning and the same curve: a left-pointing triangle beside the
meter, its tip at the height of the volume knob's gain, 40 x log10(position / 102) dB, so a fader at the Deluge's 40 points
at the 0 tick. Its tip is 2 px right of the meter, and it may use the strip's 4 px edge. Position 0, and any under -48 dB, sit
at the meter's bottom row, clear of the name key. WHITE; DIM when the track is dimmed. A track without a volume (MIDI, CV, or
no active clip) has none. It is wider in wide strips and smaller in quarter and mini strips, with their meters.

Room left in a full strip's left column, y 388-608, and a wide strip's, x 0-199, y 474-788, is where volume and pan go when the
engine gives them (section 11).

The dB scale labels: scale 4, DIM, right-aligned 12 px left of the first strip's box (x 92 when the row is full; with 2
wide strips, x 540), each at y = its tick's row - 14 (y 456, 612, 768; beside wide strips only 612 and 768), beside each
full or wide strip row that has a track. A tick's row is the meter's bottom minus the tick's meter height (below), and its cut is that row and
the one under it (2 px), or that row alone (1 px).

**Name key**: a 2 px outline in the track color (dimmed when the track is), the name centered in scale 4, WHITE (DIM when
dimmed). The selected track's key, unlike the Push's, is framed: 2 px WHITE outside, 2 px black, then filled in the track
color with black text (selected but dimmed: a 3 px band of the color inside the frame, black inside it, DIM text). Names fit
8 characters a line (9 would touch the frame); in wide strips, at scale 5, 14, with lines 43 px apart (7 x scale + 8). In full strips a name longer than 8 wraps at a space onto a second line;
the second line keeps whole words when it has no number at its end (`RHODES MK2 STAGE` is `RHODES` / `MK2`), and is
otherwise cut keeping its number (`FIELD RECORDING 128` is `FIELD` / `RECOR128`). A first word longer than 8 is cut at 8,
and the rest of the name is the second line. The reference renderer's `name_lines()` is the rule, and its test's
examples are the C++ test's. Elsewhere a name is one line, cut keeping its number (`readout::fitName()`). In quarter
keys the number comes first and the name gets what is left (`2 SUB BA`): (216 - 16 - width(number and a space) + 4) / 24
characters, so 6 after a one-digit number and 5 after two. The type doesn't fit as well. In mini strips the key has the
number only, and the name, `fitName()` to 4, is under it at y 46, centered, TEXT (DIM when dimmed). Lines in a key are
36 px apart, the block centered in the key. Never scrolled.

**Heading**: the grid column's number and the track's type, `1 KIT`, except when the name's first word is the type
(`SYNTH 0`, `MIDI 3`, `CV 1`: the names the Deluge gives an unnamed output), when it is `TRACK 1`. A default name says
its type already, and a number over a number (`1 SYNTH` over `SYNTH 0`) reads as swapped (section 13). The match is the
whole first word, in capitals (`SYNTHWAVE` keeps `3 SYNTH`). `TRACK 16` is 188 px, inside a half strip's 210. The
reference's `heading()` is the rule. Quarter and mini keys keep the number first and then the name, unchanged.

**Meter**: TROUGH, then the level from the bottom: GREEN to -6 dB, AMBER -6 to 0, RED above 0, by height. The tick rows
are cut black through it. The peak line is 3 px WHITE (2 px in quarter and mini), not drawn under its own thickness. Even
in dB from -48 to +6, as on the Push and today's dashboard: height = floor((dB + 48) x pixels / 54 + 0.5).

**Peak and level numbers**: the peak is `readout::Ballistics`' held number (`Shown::number`: whole dB, rising at once,
falling at most twice a second); the level is where the meter stands now (`Shown::level`), in whole dB, changing at most
every 0.25 s, up or down, so it can be read. `Ballistics` has no level number of its own: the screen keeps one per track
(section 14). Both round as `Ballistics` does (`std::nearbyint`, halves to even), show `+` above 0, and are `--` in DIM
below -48 dB or for silence, so an empty strip never looks broken. An over (`Ballistics::Shown::over`, set for 3 s after
the last sample above 0 dB) shows `+` and the over's dB, in black on a RED box from x 0 to 8 px short of the meter (132 px
wide in full, half and quarter strips, 70 in mini ones) and 4 px above and below the number. While the banner or the panel
shows, overs wait: no box, the peak number plain, and `update(..., covered = true)` for every track.

**MIDI and CV**: no meter, no numbers. `NO` / `METER` in DIM, centered in the strip at the meter's middle (in mini
strips, the type, `MIDI` or `CV`). SOLO, MUTE and CLIP OFF still show.

**SOLO, MUTE, CLIP OFF**: SOLO is a BLUE box with black text. MUTE is an AMBER box with black text, and only in Arranger.
The boxes are `width(word) + 16` wide (131 in full strips, 108 in half and quarter ones), 36 x 36 in mini strips, the word
centered. CLIP OFF is DIM text without a box, and only in Session (the active clip is off: `Track::off`), in the same
place as MUTE, since the two never both apply. At scale 4 `CLIP OFF` is 188 px, wider than the 132 px left of a full or
half strip's meter, so beside such a meter it is two lines (a wide strip's 200 px takes it on one line, at x 6,
vertically centered in the MUTE box's place), `CLIP` at the MUTE box's top and `OFF` 36 px under it (full: y 320 and 356; half:
y 272 and 308), at x 6. In a strip with no meter it is one line, centered in the strip, vertically centered in the MUTE
box's place. Quarter strips say `OFF`, one line. The test checks that no string in a strip runs into its meter. A dimmed
track is one the engine wouldn't play (muted, clip off, or silenced by another's solo; solo wins over all of them),
exactly as on the Push (`!soloed && (muted || off || anySolo)`). Its meter still shows its tail.

## 6. Which tracks

- The strips are `Status::grid`'s first `gridCount` entries (at most 64): the Session grid's columns, which are the
  outputs with an active clip, the song's last first. In Arranger too, as on the Push.
- An output with no active clip has no grid column, so no strip. When there are such outputs (`trackCount` more than
  `gridCount`), the header's count says so: `48/50 TRACKS`. They are rare, and showing them in another order would make
  the strips disagree with the Push.
- An output past the 64 the engine lists (`kNotListed` in the grid) has no name or meter to show; it is counted in the
  same way (`64/70 TRACKS`). No strip is drawn for it: strip i is always grid column i, so its place is left black, as
  the Push leaves its column black. Grid columns past 64 aren't shown.
- The track numbers are grid columns from 1, as on the Push's headers, so `9` here is the first track of the Push's
  second bank.

## 7. Health: quiet until something is wrong

The rules are `readout.h`'s, shared with the Push page, with the holds Eric approved for this screen.

| Tile | Quiet | Warning: AMBER fill, black text | Alarm: RED fill, black text |
|---|---|---|---|
| LOAD | under 70% | 70 to 89%; quiet again under 65% | from 90%; a warning again under 85% |
| CPU | always | none | none |
| UNDERRUNS | 0, or none for 60 s | none | **30 s** after the count last rose; then AMBER label and value, no fill (`past`), until 60 s; then quiet. The count stays |
| OUTPUT | under full scale: the peak in dBFS, `-INF` under -60 | none | `CLIP` for **10 s** after the last sample at 0.999 of full scale |

Decision: the HDMI screen keeps the 30 s and 10 s holds that Eric approved for today's dashboard (the Push uses 10 s and
3 s), and gains the Push's amber "past" until 60 s in place of today's red number that stays all run: red is for alarms
only. That is `readout::UnderrunWatch(30, 60)` and `readout::ClipWatch(10)`. Eric kept the two sets of holds apart
(section 13). The "past" step is the underruns' only: CLIP has none, as `ClipWatch` gives a yes or no. Today's
`hdmi::FaultWatch` uses `UnderrunWatch(30, 30)` (no past); the new page doesn't use `FaultWatch`. The test checks these
thresholds. The load and the output's level change at most every 0.25 s, and the output's level falls as a `Ballistics`
does, as the Push's `Model::readouts()` does: reuse that rule, not a new one.

A track's over (section 5) is separate: 3 s, as on the Push, because many tracks can be over at once and a long hold would
paint the screen red.

## 8. Overlays

**Popup banner**: x 24-1895, y 176-267: a 4 px WHITE frame, black inside, the text centered in WHITE, scale 10 (scale 8
when longer than 30 characters; cut at 38). It covers the tops of the first row of strips: in a full strip, the PEAK
label. A string that the banner's bottom edge (y 268) would cut in two (a half strip's peak, a mini strip's peak) isn't
drawn while it shows, so no number is ever seen half-covered; the Push hides its peaks under its banner the same way.
While it shows, overs wait, and are seen afterward. CLIP in the header is never covered. It shows for as long as the
engine's popup does, with no timeout of its own.

The text comes from `popup_text::State` in `SharedMirror` version 4 (section 11). Which popups show, and as what text,
is the Push's rule (`mix::Model::update()`); only the cut differs, since each screen has its own width (the Push cuts at
52, `kPopupCharacters`; this one at 38). So the two screens show the same text, cut to each one's width:

| `State` | HDMI screen |
|---|---|
| `kind` is `none` | No banner |
| `kind` not `none`, `text` empty | No banner: the menu panel (section 2) |
| `kind` not `none`, text | The banner, its text made in this order: 1. capitals (`std::toupper` on each byte); 2. each `\n` a space; 3. spaces at the end dropped; 4. the scale: 10 if 30 characters or fewer, otherwise 8; 5. at scale 8, cut to 38, with nothing added; 6. spaces at the end dropped again |
| `persistent`, `truncated`, `type` | Not used |
| `changes` | Redraw the banner when it differs from the one drawn (or `kind` or the text does) |

All four kinds (`popup`, `notification`, `working`, `freeze`) are shown the same way. A character the font has no glyph
for leaves its cell blank, as `font::draw()` does; the firmware's popups are ASCII.

Which overlay wins: the engine's state first (ENGINE STARTING and ENGINE NOT RUNNING have no banner and no panel; the
popup in the shared memory is then stale), then the panel (`menu`, or a popup with no text), then the banner. Never both.
They show with no song too (a song loading can say so, and Browse is a menu with no song yet): drawn over the NO SONG
state, which they don't reach (the message is at y 582), as [no-song-menu](hdmi-mix-page/no-song-menu.png) shows. The
header is the same under all of them.

**Menu panel**: section 2. While it is open no banner is drawn: the popup is in the Push's picture.

## 9. The needs-data picture

Four fields still need data (section 11); popup text, the fifth, is built now. [needs-data](hdmi-mix-page/needs-data.png)
shows, in magenta, where the four would go: the section in the header in place of SELECTED, volume and pan in the full
strips' left column (y 388-608), the OLED image docked at 4x (520 x 200 with its frame) over the mix, and a 6 px bar over
the eight strips the Push's window shows (with 8 tracks, all of them). None of the four is built in this lane. No other
picture has magenta; the test checks it.

## 10. States

| State | What shows | Picture |
|---|---|---|
| Normal, 8 tracks | All of section 5, full strips; `TRACK 3`, `TRACK 6` and `TRACK 8` over default names | [normal](hdmi-mix-page/normal.png) |
| Few tracks | Wide strips, centered: the 3rd at x 1224; the header says 3 TRACKS; `TRACK 3` over the default-named SYNTH 12 | [few-tracks](hdmi-mix-page/few-tracks.png) |
| One track | One wide strip in the middle, x 776; the dB labels beside it (-24 and -36: no -12 beside wide strips); `1 TRACK` | [one-track](hdmi-mix-page/one-track.png) |
| Four tracks | The widest wide row: 4 strips filling x 104-1895, the dB labels at x 92 | [four-tracks](hdmi-mix-page/four-tracks.png) |
| Two tracks | The first live grab redrawn (song HEADLESS): two synths named SYNTH 1 and SYNTH 0 under `TRACK 1` and `TRACK 2`, the second selected; bar 1070.1 at scale 10, ending at x 1050, 54 px clear of 100.0 BPM (48 is the least) | [two-tracks](hdmi-mix-page/two-tracks.png) |
| 16 tracks | Half strips, 2 rows; here with the load at a warning | [tracks-16](hdmi-mix-page/tracks-16.png) |
| 32 tracks | Quarter strips, 4 rows; here with one track over | [tracks-32](hdmi-mix-page/tracks-32.png) |
| 32+ tracks | Mini strips, 16 a row; 48 of 50 outputs in the grid | [tracks-48](hdmi-mix-page/tracks-48.png) |
| Solo and mute | Arranger: SOLO and MUTE words; muted, and silenced by another's solo, dimmed; soloed and muted shows both and isn't dimmed | [solo-mute-arranger](hdmi-mix-page/solo-mute-arranger.png) |
| Clips off | Session: CLIP OFF in DIM (two lines beside a meter), dimmed, no MUTE | [clips-off-session](hdmi-mix-page/clips-off-session.png) |
| Clipping | A track's over box; OUTPUT `CLIP` in RED | [clipping](hdmi-mix-page/clipping.png) |
| Overload | LOAD and UNDERRUNS alarms | [overload](hdmi-mix-page/overload.png) |
| After an underrun | UNDERRUNS in AMBER without a fill; LOAD still a warning on its way down | [underrun-past](hdmi-mix-page/underrun-past.png) |
| Recording, long names | RED disc and RECORDING, a long song name cut keeping its number, EXT CLOCK | [recording-long-names](hdmi-mix-page/recording-long-names.png) |
| Stopped | DIM square and STOP, BPM stays; meters keep falling and show their tails with peaks held (tracks 1, 2 and 7); silence is `--` | [stopped](hdmi-mix-page/stopped.png) |
| No song | NO SONG, DIM, in the header and, scale 12, TEXT, centered at y 582 in the mix; no mode, selected or transport; health stays. Only after 0.5 s without a song, so a load doesn't flash (the Push's `kNoSongSeconds`); until then the last song stays | [no-song](hdmi-mix-page/no-song.png) |
| Popup | The banner (section 8), from `SharedMirror` version 4; overs wait (track 1's +3 is plain) | [popup](hdmi-mix-page/popup.png) |
| Menu open | The Push's picture at 2x over the top row, while `Status::menu` is set or a popup has no text (section 2) | [menu](hdmi-mix-page/menu.png) |
| Menu with no song | NO SONG with the panel over it: the browser open, loading a song (section 8) | [no-song-menu](hdmi-mix-page/no-song-menu.png) |
| The start screen, ENGINE STARTING | No engine for less than 20 s, or an engine whose state hasn't been read yet (`DashboardData::statusRead` false; an engine that publishes no dashboard, `SharedMirror::dashboards` 0, so stays here for as long as it runs): what this is, centered: `DELUQ` (scale 24, WHITE, y 260), `BUILD` and the commit (6, DIM, y 460; left out if it isn't known), `THE DELUGE FIRMWARE, MODIFIED` (10, WHITE, y 580), `RXL: MODIFIED DRUM VOICES, SEE THE MANUAL` (6, TEXT, y 710), and `ENGINE STARTING` (6, DIM, y 900); nothing in the header's left and middle; `--` for every engine value; CPU still the board's | [engine-starting](hdmi-mix-page/engine-starting.png) |
| The start screen, the song up | The same without ENGINE STARTING, under the live header: at least 3 s from the engine's start or the kiosk's own, which at power-up comes after the engine's. Not over a menu, a banner or a WAV take ([push-everyday.md](push-everyday.md), section 8) | [engine-started](hdmi-mix-page/engine-started.png) |
| ENGINE NOT RUNNING | 20 s or more: black text on a RED band, y 546-701, full width | [engine-not-running](hdmi-mix-page/engine-not-running.png) |
| Needs data | Section 9 | [needs-data](hdmi-mix-page/needs-data.png) |

The 20 s and the engine checks are today's (`kStartingSeconds`, `MirrorWatch`): no picture of a dead engine is left on
the screen.

## 11. Data

What the screen reads is the kiosk's: `SharedMirror` (version 4 with this build; 3 before it), with `DashboardData`
(`engine_status::Status`, each track's peak and, from version 4, the popup), plus the board's CPU from `/proc/stat`.

| Field | State |
|---|---|
| Song name, playing, recording, counting in, bar and beat, BPM, outside clock | There: `Status` |
| Session or Arranger | There: `Status::arranger` |
| Track names (the instrument's or preset's name, as the Deluge names the output), types, hues | There: `Status::tracks`. Names are kept to 30 characters |
| Muted, soloed, clip off, any solo | There: `Track::muted`, `soloed`, `off`; `Status::anySolo` |
| Grid order, track count | There: `Status::grid`, `gridCount`, `trackCount` |
| Selected track | There: `Status::currentTrack` and `current` |
| Track peaks | There: `DashboardData::peaks`, the louder channel; 0 dB is `readout::kMixFullScale` |
| Audio load, underruns, output peak | There: `SharedMirror` |
| Board CPU | There: the kiosk's own |
| A menu is open | There: `Status::menu` |
| The Push's picture | There: `SharedMirror::pixels` |
| Popup text | **Built now** (Eric's choice, 2026-12-17): `DashboardData::popup`, a `popup_text::State`, in `SharedMirror` version 4 (section 14) |
| **OLED image** | **Needs data**: the 768-byte `OledImage` in `SharedMirror`, for the 4x dock (section 2) |
| **Section** | **Needs data**: each track's active clip's `Clip::section`, as an `int8_t` in `Track`. The header shows `SECTION n` when every playing clip has the same one |
| Volume | There: `Track::volume` and `hasVolume`; the fader mark |
| Pan | There: `Track::pan`; not shown yet |
| **The Push's window** | **Needs data**: the grid column the Push's 8 start at, in `SharedMirror`, written by the surface runner |

Each field grows `SharedMirror`, so each raises `kVersion` (a kiosk and an engine of different versions never map each
other's memory, and the kiosk says ENGINE NOT RUNNING). Popup text takes it to 4. The ones left are built later, each
raising it again; until then the screen has no OLED dock (the Push picture for menus), and no section or window bar.

## 12. Redraws

As today's dashboard (ADR 0007: a busy picture costs the engine through the shared memory bus): every element has a
fixed rectangle, and the kiosk draws and sends only the rectangles whose contents changed.

| Part | Read | Drawn when |
|---|---|---|
| Meters, peak and level numbers | 10 times a second (`EngineFeed::kReadSeconds`) | Its height or number changed; the level number at most 4 times a second |
| Position, play state, names, colors, words, selection | 10 times a second | It changed |
| LOAD, OUTPUT, CPU | 4 times a second | It changed |
| Banner, panel | When the engine's state changes | It changed; the panel's picture when `frames` moves on |
| A change of template (places crossing 4, 8, 16 or 32), or of the places while there is one row (1 to 8: the row is centered, so every strip moves) | | The whole mix area once |

The redraw units, each cleared to black (or its fill) and drawn whole when anything in it changes:

| Unit | Rectangle |
|---|---|
| Song; mode and count; selected | x 24-603, at y 16 (42 high), y 76 and y 116 (28 high) |
| Bar.beat label and RECORDING | 628, 12, 476 x 28 (RECORDING ends at x 1072) |
| Play state | 628, 58, 56 x 56 |
| Position | 700, 50, 356 x 77: the place, x 700-1055, 48 px short of the BPM; a smaller scale's text sits on its bottom line, y 127 |
| BPM, tempo, clock | 1104, 12, 240 x 134 |
| Each health tile | Its 268 x 72 |
| Each strip's meter | The meter's rectangle (section 5); only rows between the old and new heights, and the peak line's old and new rows, need sending |
| Each strip's peak number with its over box | x 0 to 8 px short of the meter (200 px in wide strips, 132 in full), the box's height |
| Each strip's level number | x 0 to 8 px short of the meter (200 px in wide strips), the number's height |
| Each strip's fader mark | The mark where it was, and where it is: 2 x 10 x 19 px in a full strip. Only when its row changed |
| Each strip's other contents | The strip's box, less its meter: heading, color bar, labels, words, key |
| dB scale labels | x 0 to the first strip's box (x 0-103 when the row is full; 0-551 with 2 wide strips), the mix area's height |
| Banner | 24, 176, 1872 x 92 |
| Panel | 0, 180, 1920 x 328 |
| ENGINE NOT RUNNING band, messages | The whole mix area |

When the banner or panel goes, everything under it is drawn again: every strip whose box it crossed, and the scale
labels. A string or box it would cut is drawn again then too.

While playing, the meters are most of it: 8 strips' meters are 8 x 68 x 702 px, but only the rows between the old and
new heights change.

## 13. Decisions

Asked of Eric with the pictures; answered 2026-12-17. Where Eric left a question to the build lane, the lane kept the
design.

1. **Mirror**: decided by Eric. The permanent mirror is off; the Push's picture shows only while a menu is open
   (section 2).
2. **Holds**: decided by Eric. This screen keeps its longer holds, 30 s underrun alarm and 10 s CLIP, then the amber
   "past" for underruns until 60 s (section 7). The Push keeps its 10 s and 3 s.
3. **CLIP OFF**: decided by the lane: keep the quiet CLIP OFF text, which says why a track is dimmed. It is two lines
   beside a meter (section 5), since one line ran into the meter in the first pictures.
4. **Level number**: decided by the lane: keep the live level number beside the peak, at most 4 changes a second.
5. **CPU**: decided by the lane: the board's CPU stays quiet, with no warning. LOAD is the engine's own measure and the
   one that predicts underruns.
6. **Next data**: decided by Eric: popup text first, built in this lane (sections 8 and 11). OLED image, section, volume
   and pan, and the Push's window stay needs data.
7. **Selected key**: decided by the lane: keep the white-framed selected key here, so a red or pink track's key never
   looks like an alarm box. Whether the Push gets it too is not this lane's: it is a Push page change.
8. **Bar.beat and BPM** (the first live grab, 2026-12-17): `1070.1` at scale 11 ran into `100.0` and read as one
   number. Decided by the lane: the position ends at least 48 px before the BPM (section 5), so bars 1000-9999 show at
   scale 10 and 10000 on at 8.
9. **Heading and name** (the same grab): song HEADLESS has two synths whose preset names are only numbers, so the engine
   names them `SYNTH 1` and `SYNTH 0` (`engine_status.cpp` `describe()`), and the Session grid puts the song's last
   output first (`SessionView::gridTrackFromIndex`): strip 1 is SYNTH 1, strip 2 is SYNTH 0. Real names, not a bug. But
   `1 SYNTH` over `SYNTH 1` and `2 SYNTH` over `SYNTH 0` read as swapped numbers. Dropping only the type (`2` over
   `SYNTH 0`) would still read so. Decided by the lane: when the name's first word is the type, the heading is
   `TRACK n` (section 5), which says what the number is and leaves the name's number as part of a name; other tracks keep
   `1 KIT`, since there the type says something the name doesn't. Quarter and mini keys keep `2 SYNTH0`: the number
   comes first in the same string, as in a list, with no second line to pair it with. **Note for the Push page (not this
   lane's change)**: the Push's heading (`push_mix_page.py`, `f"{number} {kind}"` at scale 2) has the same pair and should
   follow, with the same `heading()` rule, so the two screens keep saying the same thing; `TRACK 1` is 7 characters, as
   `1 SYNTH` is. Until it does, the Push says `1 SYNTH` where this screen says `TRACK 1`.
10. **Few tracks** (the same grab): with 2 tracks the right two-thirds was black. Decided by the lane: 1 to 4 tracks use
    wide strips (448 px, a template of their own), and any single row is centered (section 5).

Eric also tried the Push Mix page on the board (2026-12-17): names, level numbers and dimmed tracks all read well, so the
palette stays as it is.

## 14. Building it

For the developer building it test-first (Dex h7kcfnoi). Nothing in this section changes what Eric sees; it says how.

### Seams

Proposed, as the Push page is split (`push_mix_page.h`: a pure `Model` and a pure `render()`). Confirm before the first
test.

1. **The page's model** (`hdmi_mix_page.h`, say `surface::hdmi::mix::Model`): given what the kiosk read (the
   `MirrorSnapshot`, the board's CPU, whether the engine runs) and the time, what the screen shows, with no pixels:
   template, strips with their words and numbers, header texts, tile alerts, banner text or panel, message. Catches every
   rule with time in it (holds, the level number's 0.25 s, overs waiting, NO SONG after 0.5 s, ENGINE STARTING's 20 s),
   the popup mapping, overlay precedence and the counts. Misses pixels.
2. **The page's drawing**: a page drawn into a 1920 x 1080 XRGB canvas, returning the rectangles it changed. Catches
   positions, colors, the cut rule under the banner and panel, nothing outside its strip, and that an unchanged page
   draws nothing. Misses timing.
3. **`SharedMirror` version 4**: what `MirrorPublisher` publishes, `readMirror()` reads back, with the popup
   (`hdmi_shared_tests.cpp`); and that `EngineReadings::add()` keeps the later popup.
4. **`HdmiPageShot`**: not a test, a look. It draws each state of section 10 with the kiosk's own code, to set beside
   the reference pictures.

The reference renderer's numbers are the source for expected values (its test's examples, the template table): not the
C++ code's own arithmetic.

### Popup text in `SharedMirror` version 4

- `DashboardData` gains `popup_text::State popup;` (`hdmi_shared.h` includes `popup_text.h`; it is standard C++ only).
  `SharedMirror::kVersion` becomes 4, so `kMagic` is "DQM4".
- The engine's dashboard source (`deluge/tests/unit/headless/deluq_instance.cpp`, where it fills `status` and
  `statusRead`) also sets `data.popup = popup_text::slot().read();`. It then rides through `EngineFeed`,
  `EngineReadings::add()` (the later dashboard wins, as `status` does) and `MirrorPublisher` under the sequence lock, as
  `status` does. Nothing new on the firmware's thread.
- It is read 10 times a second, so a popup shorter than 0.1 s may not reach the HDMI screen. The Push reads it at its
  own redraw. Accepted.
- Deploy the engine and the kiosk together: a version 3 engine and a version 4 kiosk never map each other's memory, and
  the screen says ENGINE NOT RUNNING.

### What already exists, and what doesn't

| Named here | In the code |
|---|---|
| `readout::UnderrunWatch(30, 60)`, `readout::ClipWatch(10)`, `LoadAlert`, `Alert::past` | As named (`readout.h`) |
| `readout::Ballistics`, `Shown::level`, `peak`, `number`, `over`; `update(db, now, covered)` | As named. 3 s over, 0.5 s number fall, 1.5 s hold |
| `readout::fitName()`, `kMixFullScale`, `decibels()` | As named. `hdmi::kMixFullScale` is the same constant |
| `surface::mix::trackColor()`, `dimmed()`, `color::*` | As named, in `push_mix_page.h`: RGB565 |
| `engine_status::Status`: `menu`, `arranger`, `anySolo`, `grid`, `gridCount`, `trackCount`, `currentTrack`, `current`; `Track::muted`, `soloed`, `off`, `hue`, `kind`, `name`; `kNotListed` | As named (`engine_status.h`) |
| `MirrorWatch`, `kStartingSeconds`, `engineRunning()`, `readMirror()`, `boardCpuTimes()` | As named (`hdmi_dashboard.h`, `hdmi_shared.h`, `hdmi_mirror.h`) |
| A level number at most every 0.25 s | **Not there**: `Ballistics` throttles only its peak number. New, in the page's model |
| Meter height in pixels from dB for any meter height | **Not there**: `mix::meterHeight(double db)` is the Push's 81 px only; `hdmi::meterHeight(int32_t peak, int pixels)` takes a magnitude. New: floor((clamp(dB, -48, 6) + 48) x pixels / 54 + 0.5) |
| RGB565 to the kiosk's XRGB | Inside `hdmi_mirror.cpp`'s frame scaling, not a function of its own. Make it one and use it in both |
| LINE, 0x4208 | Not in `mix::color`: add it |
| `hdmi::FaultWatch`, `Dashboard`, `tilesFor()`, `headingFor()`, `pageFor()` | Today's dashboard. The new page replaces `Dashboard` in the kiosk; remove what nothing uses any more, with its tests |
| The Push page's popup mapping | `mix::Model::update()`, inline, cutting at 52 without trimming. Worth pulling into one function both pages call, so they can't drift, with the cut length a parameter (52 there, 38 here). Trimming the Push's text too is a Push page change, not this lane's |
| `MappedMirror::kName` | `"/deluq-hdmi-mirror-3"`, with a `static_assert` on `kVersion == 3` (`hdmi_shm.h`): version 4 needs `"/deluq-hdmi-mirror-4"` |
| `HdmiPageShot`'s CMake target | Builds without `push_mix_page.cpp`, which the `menu` state needs for the Push picture: add it |

### The kiosk

- The new page is drawn for a 1920 x 1080 screen, the board's (ADR 0007). On any other size the kiosk keeps today's
  mirror with its status line (`layoutFor()`), as it does now on a screen too short for the dashboard.
- It reads the Push's pixels (`Pixels::copy`) only while the panel shows; otherwise `Pixels::skip`, as now when the
  frame hasn't moved on.
- The board's CPU is the kiosk's own, as now, read 4 times a second.

### `HdmiPageShot`

Its states become section 10's, by the reference picture's names: `normal`, `few-tracks`, `one-track`, `four-tracks`, `two-tracks`,
`tracks-16`, `tracks-32`,
`tracks-48`, `solo-mute-arranger`, `clips-off-session`, `clipping`, `overload`, `underrun-past`,
`recording-long-names`, `stopped`, `no-song`, `popup`, `menu`, `no-song-menu`, `engine-starting`,
`engine-not-running`, with the same
made-up tracks and readings as `cases()` in `hdmi_mix_page.py`. A state with time in it is drawn by feeding the model
over made-up time: `underrun-past` 40 s after the count rose, `clipping` 1 s after the clip, `no-song` 1 s after the song
went (`no-song-menu` the same, with `Status::menu` set), `engine-not-running` 20 s after the engine went, `stopped` 2 s after the transport stopped (tails falling, peaks
held). `menu` needs a Push picture: draw one with the Push page's `render()` with its dock. The width and height
arguments go: the page is 1920 x 1080. The output is looked at beside the reference picture.

After the first live grab (section 13, 8-10) the renderer changed: the position's place (356 px, `POSITION_GAP` 48,
floor scale 4), `plan()` (wide to 4 places), `strip_rect()` (a single row centered: it takes the places), the `wide`
row of `TEMPLATES` (with `head_scale` and `name_scale`, and key lines `7 x scale + 8` apart), `heading()`, the dB labels'
right edge (12 px left of the first strip; no -12 label beside wide strips, the template's `labels`), and CLIP OFF on one line in wide strips. Every picture with a default name in
a full or half heading changed, so `hdmi_mix_page_bands.inc` must be written again (`--bands`), and `one-track`,
`four-tracks` and `two-tracks` added to `HdmiPageShot` and `HdmiMixPagePixels`.

As built, the pictures are also compared pixel for pixel, in SurfaceTests (`HdmiMixPagePixels`): every state, drawn
both straight from the reference's numbers and through the Model over made-up time, has the same CRC-32 for every 8
rows as the reference picture (`hdmi_mix_page.py --bands` writes them to `hdmi_mix_page_bands.inc`; run it again after
changing the renderer). The triangle and the disc are the renderer's own formulas, so no tolerance is needed. One
exclusion: in the menu's panel (`menu` and `no-song-menu`) both sides draw a stand-in Push picture with SWING 50 in the OLED dock, and the
reference's SWING sits at an odd x (451) that the Push's 2x OLED pixels can't reach: rows 296-327 (912 pixels differ).

### Also in the pull request

- `docs/manual.md`, "The HDMI screen": the new screen, replacing the mirror-and-dashboard text, marked untried on the
  board until Eric has seen it there (the `manual` check enforces it).
- `README.md`'s `HdmiPageShot` lines: the new states.
