# The HDMI screen: the dashboard and a large Mix page

The design for the UNO Q's 1920 x 1080 HDMI screen after the Push 2 Mix page (Dex h7kcfnoi). Eric saw the Push Mix
page in track colors and said: "I think there's room for the dashboard info and a larger more detailed mix page." This
is that screen. It is a design only: nothing here is built, and Eric sees the pictures before any C++ is written.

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
- Session or Arranger, the selected track, and how many tracks there are, beside the song.

## 2. The mirror: recommendation

**Recommendation: take the permanent Push mirror off the HDMI screen. Show the Push's picture only while the Deluge has
a menu open, as a panel over the top of the mix.** Later, when the engine gives it, show only the Deluge's OLED image,
docked at 4x, instead of the whole Push picture.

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

The panel: the Push's 960 x 160 picture at 2x, 1920 x 320, at y 184-503, with a 4 px white line above it (y 180) and
under it (y 504). It covers the tops of the first row of strips; the rest keeps moving. It shows from the first update
with `menu` set to the first without it. Overs wait while it shows, and a string its bottom edge would cut in two isn't
drawn, nor a SOLO or MUTE box it would cut (in Arranger, a full strip's MUTE box at y 496-545), as under the banner
(section 8).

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
| 11 | 77 px | Bar.beat: the largest thing on the screen while playing |
| 10, 8 | 70, 56 px | Popup banner (10; 8 when the text is longer than 30 characters); BPM (8) |
| 7 | 49 px | A track's peak, in full strips |
| 6 | 42 px | Song name, health values, peak in half and quarter strips, level in full strips |
| 5 | 35 px | Level in half strips; SOLO and MUTE in full strips |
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

**MAGENTA** (0xF81F) appears only in the [needs-data](hdmi-mix-page/needs-data.png) and [popup](hdmi-mix-page/popup.png)
pictures, to mark what the engine doesn't give yet. It is never on the real screen; the test checks that no picture other
than these two has it.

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
| Song | 24, 16; scale 6, WHITE | The song's name, at most 16 characters (cut keeping a number at the end, `readout::fitName()`). UNSAVED SONG if it has none. NO SONG, DIM, if none is loaded |
| Mode and count | 24, 76; scale 4, DIM | `SESSION - 8 TRACKS` or `ARRANGER - 8 TRACKS`. When the song has outputs that aren't in the grid: `SESSION - 48/50 TRACKS` (section 6) |
| Selected | 24, 116; scale 4 | `SELECTED` in DIM, then the current track's name in TEXT, at most 10 characters |
| Bar.beat label | 628, 12; scale 4, DIM | `BAR.BEAT`; while recording, `RECORDING` in RED after it at x 860 |
| Play state | 628, 58; 56 x 56 | Playing: GREEN triangle. Recording: RED disc. Stopped: DIM square, 48 x 48 at 632, 62 |
| Position | 700, 50; scale 11 | `12.3`, WHITE; `COUNT` while counting in; `STOP`, DIM, when stopped. 6 characters fit (bar 9999) |
| BPM | 1104, 12 / 50 / 118 | `BPM` (scale 4, DIM), the tempo (scale 8, WHITE: `100.0`; from 999.95, no decimal), then `INT CLOCK` or `EXT CLOCK` (scale 4, DIM) |
| Health tiles | 268 x 72 each: LOAD at 1352, 6; CPU at 1628, 6; UNDERRUNS at 1352, 82; OUTPUT at 1628, 82 | Label at the left in scale 4, at y+22 (`LOAD`, `CPU`, `OUT`: the output's peak in dBFS) or y+6 and y+38 (`UNDER`/`RUNS`); value at y+15, right-aligned 12 px from the tile's right edge, in scale 6. Quiet: 2 px LINE outline, DIM label, TEXT value. Section 7 for the others |

The tiles have fixed places, so nothing moves when one lights. `CPU` is the board's, which the kiosk reads from
`/proc/stat` itself; it has no warning of its own (a question for Eric, section 13).

### The strips: how many, and how big

A strip is one track. Strips are in the Session grid's order (`Status::grid`), left to right and then the next row, as
on the Push. A row is one Push bank of 8 up to 32 tracks, so bank 2 on the Push is row 2 here.

| Tracks | Strips | Strip size | Template |
|---|---|---|---|
| 1-8 | 8 columns, 1 row | 224 x 896 | full |
| 9-16 | 8 columns, 2 rows | 224 x 444 | half |
| 17-32 | 8 columns, 4 rows | 224 x 218 | quarter |
| 33-64 | 16 columns, 4 rows | 112 x 218 | mini |

Strip i's box: x = 104 + (i mod columns) x width, y = 176 + (i div columns) x (height + 8). Its contents are drawn 4 px
inside its left and right edges, so strips have an 8 px gap. With fewer tracks than places, the rest is black, and the
dB scale labels are drawn only beside rows that have a track. The test checks that 64 strips fit on the screen without
overlapping, and the renderer refuses to draw anything outside its strip.

The dB scale is labeled only beside full strips, and without `0`: a label in the peak number's row would read as part of
it (`0 -3`). The 0 dB tick is also where the meter turns red. In half, quarter and mini strips the tick cuts carry the
scale, at the same dB everywhere.

Why rows and not narrower strips: at 16 or 32 across, a strip is 112 or 56 px wide, which fits 4 or 2 characters of
scale-4 name. Two rows of 8 keep names whole to 16 tracks, and four rows of 8 to 32.

### The strip templates

Offsets are from the strip's top left after the 4 px inset (so x 0 is the strip's x + 4, and the strip is 216 or 104
px wide). Meter positions are x, y, w, h.

| Element | full (216 x 896) | half (216 x 444) | quarter (216 x 218) | mini (104 x 218) |
|---|---|---|---|---|
| Number and type | 6, 4; scale 4: `3 SYNTH`, DIM; WHITE if selected | 6, 4 | number and name in the key, no type | number only, in the key |
| Color bar | 0, 40; 216 x 8 | 0, 40 | none: the key's outline | none |
| PEAK label | 6, 60 | 6, 56 | none | none |
| Peak value | 6, 96; scale 7 | 6, 88; scale 6 | 6, 48; scale 6 | 6, 84; scale 4 |
| LEVEL label | 6, 160 | 6, 140 | none | none |
| Level value | 6, 196; scale 6 | 6, 172; scale 5 | 6, 100; scale 4, DIM | none |
| SOLO box | 0, 260; 131 x 50; text scale 5 | 0, 222; 108 x 44; scale 4 | 0, 134; 108 x 36 | 0, 128; 36 x 36, `S` |
| MUTE box, or CLIP OFF | 0, 320; as SOLO | 0, 272 | 0, 176 | 0, 170, `M`; no CLIP OFF |
| Meter | 140, 60, 68, 702 (13 px a dB) | 140, 56, 68, 324 (6) | 140, 48, 68, 162 (3) | 78, 84, 22, 126 (2.3) |
| Ticks | 0, -12, -24, -36 dB; 2 px cuts | the same | the same, 1 px | 0, -24 |
| Name key | 0, 800; 216 x 92; two lines | 0, 392; 216 x 48 | 0, 0; 216 x 40: `2 SUB BA` | 0, 0; 104 x 40: `33` |
| Name under the key | | | | 0, 46: 4 characters, TEXT |

Room left in a full strip's left column, y 388-608, is where volume and pan go when the engine gives them (section 11).

**Name key**: a 2 px outline in the track color (dimmed when the track is), the name centered in scale 4, WHITE (DIM when
dimmed). The selected track's key, unlike the Push's, is framed: 2 px WHITE outside, 2 px black, then filled in the track
color with black text (selected but dimmed: a 3 px band of the color inside the frame, black inside it, DIM text). Names fit
8 characters a line (9 would touch the frame). In full strips a name longer than 8 wraps at a space onto a second line;
the second line keeps whole words when it has no number at its end (`RHODES MK2 STAGE` is `RHODES` / `MK2`), and is
otherwise cut keeping its number (`FIELD RECORDING 128` is `FIELD` / `RECOR128`). Elsewhere a name is one line, cut keeping
its number (`readout::fitName()`). In quarter keys the number comes first and the name gets what is left (`2 SUB BA`);
the type doesn't fit as well. Never scrolled.

**Meter**: TROUGH, then the level from the bottom: GREEN to -6 dB, AMBER -6 to 0, RED above 0, by height. The tick rows
are cut black through it. The peak line is 3 px WHITE (2 px in quarter and mini), not drawn under its own thickness. Even
in dB from -48 to +6, as on the Push and today's dashboard: height = floor((dB + 48) x pixels / 54 + 0.5).

**Peak and level numbers**: the peak is `readout::Ballistics`' held number (whole dB, rising at once, falling at most
twice a second); the level is where the meter stands now, in whole dB, at most 4 changes a second so it can be read.
Silence: `--` in DIM, so an empty strip never looks broken. An over (above 0 dB, `Ballistics::Shown::over`) puts the
peak, with its `+`, in black on a RED box 4 px larger than the number all round, until 3 s after the last over.

**MIDI and CV**: no meter, no numbers. `NO` / `METER` in DIM, centered in the strip at the meter's middle (in mini
strips, the type, `MIDI` or `CV`). SOLO, MUTE and CLIP OFF still show.

**SOLO, MUTE, CLIP OFF**: SOLO is a BLUE box with black text. MUTE is an AMBER box with black text, and only in Arranger.
CLIP OFF is DIM text without a box, and only in Session (the active clip is off: `Track::off`), in the same place as MUTE,
since the two never both apply; centered in a strip with no meter, as `NO METER` is. A dimmed track is one the engine wouldn't play (muted, clip off, or silenced by another's
solo; solo wins over all of them), exactly as on the Push. Its meter still shows its tail.

## 6. Which tracks

- The strips are `Status::grid`'s first `gridCount` entries (at most 64): the Session grid's columns, which are the
  outputs with an active clip, the song's last first. In Arranger too, as on the Push.
- An output with no active clip has no grid column, so no strip. When there are such outputs (`trackCount` more than
  `gridCount`), the header's count says so: `48/50 TRACKS`. They are rare, and showing them in another order would make
  the strips disagree with the Push.
- An output past the 64 the engine lists (`kNotListed` in the grid) has no name or meter to show; it is counted in the
  same way (`64/70 TRACKS`). No strip is drawn for it.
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
only. That is `readout::UnderrunWatch(30, 60)` and `readout::ClipWatch(10)`. Whether the two screens should share one set
of holds is a question for Eric (section 13). The test checks these thresholds.

A track's over (section 5) is separate: 3 s, as on the Push, because many tracks can be over at once and a long hold would
paint the screen red.

## 8. Overlays

**Popup banner**: x 24-1895, y 176-267: a 4 px WHITE frame, black inside, the text centered in WHITE, scale 10 (scale 8
when longer than 30 characters; cut at 38). It covers the tops of the first row of strips: in a full strip, the PEAK
label. A string that the banner's bottom edge would cut in two (a half strip's peak, a mini strip's peak) isn't drawn
while it shows, so no number is ever seen half-covered; the Push hides its peaks under its banner the same way. While it
shows, overs wait, and are seen afterward. CLIP in the header is never covered. It shows for as long as the engine's popup
does, with no timeout of its own.

The banner **needs data**: the popup's text isn't in shared memory yet (section 11). Until it is, the HDMI screen shows
no popup, and the [popup](hdmi-mix-page/popup.png) picture says `NEEDS DATA` in magenta at the banner's right.

**Menu panel**: section 2. While it is open no banner is drawn: the popup is in the picture.

## 9. The needs-data picture

Five fields need data (section 11). [needs-data](hdmi-mix-page/needs-data.png) shows, in magenta, where four of them
would go: the section in the header in place of SELECTED, volume and pan in the full strips' left column (y 388-608), the
OLED image docked at 4x (520 x 200 with its frame) over the mix, and a 6 px bar over the eight strips the Push's window
shows (with 8 tracks, all of them). The fifth, the popup's text, is in the [popup](hdmi-mix-page/popup.png) picture, also
marked. No picture other than these two has magenta; the test checks it.

## 10. States

| State | What shows | Picture |
|---|---|---|
| Normal, 8 tracks | All of section 5, full strips | [normal](hdmi-mix-page/normal.png) |
| Few tracks | Strips at the left, black after them; the header says 3 TRACKS | [few-tracks](hdmi-mix-page/few-tracks.png) |
| 16 tracks | Half strips, 2 rows; here with the load at a warning | [tracks-16](hdmi-mix-page/tracks-16.png) |
| 32 tracks | Quarter strips, 4 rows; here with one track over | [tracks-32](hdmi-mix-page/tracks-32.png) |
| 32+ tracks | Mini strips, 16 a row; 48 of 50 outputs in the grid | [tracks-48](hdmi-mix-page/tracks-48.png) |
| Solo and mute | Arranger: SOLO and MUTE words; muted, and silenced by another's solo, dimmed; soloed and muted shows both and isn't dimmed | [solo-mute-arranger](hdmi-mix-page/solo-mute-arranger.png) |
| Clips off | Session: CLIP OFF in DIM, dimmed, no MUTE | [clips-off-session](hdmi-mix-page/clips-off-session.png) |
| Clipping | A track's over box; OUTPUT `CLIP` in RED | [clipping](hdmi-mix-page/clipping.png) |
| Overload | LOAD and UNDERRUNS alarms | [overload](hdmi-mix-page/overload.png) |
| After an underrun | UNDERRUNS in AMBER without a fill; LOAD still a warning on its way down | [underrun-past](hdmi-mix-page/underrun-past.png) |
| Recording, long names | RED disc and RECORDING, a long song name cut keeping its number, EXT CLOCK | [recording-long-names](hdmi-mix-page/recording-long-names.png) |
| Stopped | DIM square and STOP, BPM stays; meters keep falling and show their tails with peaks held (tracks 1, 2 and 7); silence is `--` | [stopped](hdmi-mix-page/stopped.png) |
| No song | NO SONG in the header and, scale 12, in the middle of the mix; health stays. Only after 0.5 s without a song, so a load doesn't flash | [no-song](hdmi-mix-page/no-song.png) |
| Popup | **Needs data** (section 11): not shown until the popup's text is in `SharedMirror`. Then the banner (section 8) | [popup](hdmi-mix-page/popup.png) |
| Menu open | The Push's picture at 2x over the top row | [menu](hdmi-mix-page/menu.png) |
| ENGINE STARTING | No engine for less than 20 s: scale 12 DIM in the middle; `--` for every engine value; CPU still the board's | [engine-starting](hdmi-mix-page/engine-starting.png) |
| ENGINE NOT RUNNING | 20 s or more: black text on a RED band, y 546-701, full width | [engine-not-running](hdmi-mix-page/engine-not-running.png) |
| Needs data | Section 9 | [needs-data](hdmi-mix-page/needs-data.png) |

The 20 s and the engine checks are today's (`kStartingSeconds`, `MirrorWatch`): no picture of a dead engine is left on
the screen.

## 11. Data

What the screen reads is the kiosk's: `SharedMirror` (version 3), with `DashboardData` (`engine_status::Status` and each
track's peak), plus the board's CPU from `/proc/stat`.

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
| **Popup text** | **Needs data**: `popup_text::State` in `SharedMirror`. It is in the engine (the Push page has it) but not in shared memory |
| **OLED image** | **Needs data**: the 768-byte `OledImage` in `SharedMirror`, for the 4x dock (section 2) |
| **Section** | **Needs data**: each track's active clip's `Clip::section`, as an `int8_t` in `Track`. The header shows `SECTION n` when every playing clip has the same one |
| **Volume, pan** | **Needs data**: each output's volume and pan, in `Track` |
| **The Push's window** | **Needs data**: the grid column the Push's 8 start at, in `SharedMirror`, written by the surface runner |

Each needs-data field above grows `SharedMirror`, so it needs `kVersion` raised to 4 (a kiosk and an engine of different
versions never map each other's memory). Until they come, the screen is built without them: no banner, the Push picture
for menus, no section, volume, pan or window bar.

## 12. Redraws

As today's dashboard (ADR 0007: a busy picture costs the engine through the shared memory bus): every element has a
fixed rectangle, and the kiosk draws and sends only the rectangles whose contents changed.

| Part | Read | Drawn when |
|---|---|---|
| Meters, peak and level numbers | 10 times a second (`EngineFeed::kReadSeconds`) | Its height or number changed; the level number at most 4 times a second |
| Position, play state, names, colors, words, selection | 10 times a second | It changed |
| LOAD, OUTPUT, CPU | 4 times a second | It changed |
| Banner, panel | When the engine's state changes | It changed; the panel's picture when `frames` moves on |
| A change of template (tracks crossing 8, 16 or 32) | | The whole mix area once |

While playing, the meters are most of it: 8 strips' meters are 8 x 68 x 702 px, but only the rows between the old and
new heights change.

## 13. Questions for Eric

1. **Mirror**: take the permanent mirror off, and show the Push's picture only while a menu is open (section 2)? Or keep
   a small one somewhere?
2. **Holds**: keep this screen's 30 s underrun and 10 s CLIP (approved for today's dashboard), or use the Push's 10 s and
   3 s on both screens?
3. **CLIP OFF**: on the Push a clip that's off only dims its track. Here there is room to say CLIP OFF in quiet text as
   well. Keep it?
4. **Level number**: is the live level worth its place beside the peak, or would the peak alone be calmer?
5. **CPU**: should the board's CPU warn too, like LOAD, or stay quiet?
6. **Next data**: which needs-data field first: popup text, OLED image, section, volume and pan, or the Push's window?
7. **Selected key**: here it is framed in white so a red or pink track's key never looks like an alarm box. The Push
   fills it plainly. Keep the frame here, and should the Push have it too?

### Eric's answers (2026-12-17)

- Mirror: drop the permanent mirror; show the Push picture only while a menu is open (as designed).
- Holds: HDMI keeps the longer holds, 30 s underrun red and 10 s CLIP, then amber "past" until 60 s (as designed).
- First needs-data field: popup text.
- Build after Eric has tried the Push Mix page on the board, so what he learns there feeds in.
- Questions 3 to 5 and 7 (CLIP OFF text, live level number, CPU warning, white-framed key) are left to the build lane's judgment, unless the Push check says otherwise.
