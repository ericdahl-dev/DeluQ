# The Push's Mix page, first version: display only

The build design for the first page the host draws itself on the Push 2's display: the Mix view of
[push2-ux-spec.md](../push2-ux-spec.md) (sections 4 and 4.4), before volume and pan are on the encoders. It shows, it
takes no input. Not yet tried on a real Push 2.

![All cases at 2x](push-mix-page/contact-sheet-2x.png)

The pictures are made by [push_mix_page.py](push_mix_page.py) (standard library only) with the host's own glyphs and
RGB565 colors. If this text and a picture disagree, this text is right. `push_mix_page_test.py` checks the rules.

## 1. The screen

960 x 160, 8 columns of 120. Column i starts at X = 120i, under encoder i. One pixel is about 0.25 mm.

| Band (y) | Now | When the encoders carry volume and pan |
|---|---|---|
| 0-19 | Status line: song, health, transport, bank | The spec's upper strip. Keys [Volume] [Pan] [Reverb] [Delay] [Sidechain] take x 0-599 and [Master] x 840-959; transport stays at x 600-839. Song and bank go; a health readout that is not quiet takes the place of the BPM (x 720-839). |
| 20-43 | Track number and type | The spec's encoder header: value and bar. The type goes. |
| 44-139 | Meter, peak, MUTE, SOLO | The same |
| 140-159 | Track names | The same, as the lower row's labels |

Nothing in y 44-159 moves between the two versions.

## 2. Exact layout

Positions are x, y, width, height in pixels. Text positions are the top left of the first glyph. "2x" is a 14-pixel-high
glyph (section 3). Draw in the order listed, on black.

### Status line

| Element | x, y, w, h | Text |
|---|---|---|
| Song name | 4, 3, 334, 14 | 2x, white, left, 28 characters |
| Audio load | box 346, 0, 85, 20 | labels AUDIO / LOAD 1x at (349, 2) and (349, 11); value 2x at (382, 3): `5%` |
| Underruns | box 434, 0, 75, 20 | UNDER / RUNS at (437, 2), (437, 11); value at (470, 3): `0`; 1000 and more: `1K+` |
| Output | box 512, 0, 81, 20 | OUT / DBFS at (515, 2), (515, 11); value at (542, 3): `-12`, `-INF`, `CLIP` |
| Play state | 606, 4, 12, 12 | playing: green triangle; recording: red disc; stopped: DIM square |
| Position | 626, 3, 94, 14 | 2x, white: `12.3`; counting in: `COUNT`; stopped: `STOP`, DIM |
| BPM | right edge 814, y 3 | 2x, white: `100.0`; from 999.95, no decimal |
| Clock | 818, 10, 17, 7 | 1x, DIM: `BPM`, or `EXT` on an outside clock |
| Bank | right edge 956, y 3 | 2x, TEXT: `9-12/12`. Only with more than 8 tracks |

### Each track's column

| Element | x, y, w, h | Notes |
|---|---|---|
| Number and type | X+10, 25, 106, 14 | 2x: `2 SYNTH`. DIM; white if selected. The number is the track's place in the song, from 1 |
| Color bar | X+4, 44, 112, 4 | Track color |
| Peak, in dB | X+10, 54, 46, 14 | 2x, TEXT: `-12`, `0`, `+3`. Nothing below -48 |
| Over mark | X+6, 51, 52, 20 | RED box behind the peak, its text black |
| SOLO | box X+6, 94, 54, 20; text X+10, 97 | BLUE box, black 2x text. Only when soloed |
| MUTE | box X+6, 117, 54, 20; text X+10, 120 | AMBER box, black 2x text. Only when muted |
| `0` label | X+63, 60, 5, 7 | 1x, DIM |
| Ticks | X+70, 4 x 1, at y 63, 81, 99, 117 | 0, -12, -24, -36 dB, DIM; the same rows are cut black through the meter |
| Meter | X+76, 54, 32, 81 | TROUGH, then the level from the bottom (y 134) up |
| Peak line | X+76, 135 - height, 32, 2 | White |
| No meter | centered in X+76, w 32, y 86 and 95 | `NO` / `METER`, 1x, DIM: MIDI and CV. No trough, ticks or peak |
| Name key | X+2, 140, 116, 20; text centered, y 143 | 2x, 9 characters. Selected: filled in the track color, black text. Others: 1-pixel outline in the color, white text |

## 3. Font

One font: the host's own 5x7 capitals in a 6-pixel cell, `kFont` and `drawText()` in
`deluge/tests/unit/surface/hdmi_mirror.cpp`. **No new font is needed.**

| Size | Height on the Push | Used for |
|---|---|---|
| 3x | 21 px, about 5 mm | Popup banner, NO SONG |
| 2x | 14 px, about 3.5 mm | Everything to be read while playing |
| 1x | 7 px, about 1.75 mm | Fixed labels only: never a value, never the only sign of anything |

- The spec's mockups use 10 to 13 px Helvetica, which the host cannot draw.
- The Deluge's Metric fonts (9, 13 and 20 px, `gui/fonts/fonts.c`) are linked into the engine, but their source says
  they are "not free to use in other projects". This design doesn't use them.
- `drawText()` writes 32-bit pixels for the HDMI screen. The page needs the same glyphs written as RGB565, so `kFont`
  has to be shared, not copied.
- Text is upper-cased. `+` and some punctuation come with bypuh0jq. A character with no glyph leaves its cell empty.

Widths: n characters take (6n - 1) x scale pixels.

## 4. Colors

All are RGB565 values, so nothing shifts on the wire. Contrast is against black unless said.

| Name | RGB565 | Shown as | Contrast | Used for |
|---|---|---|---|---|
| WHITE | 0xFFFF | #FFFFFF | 21 | Names, song, position, BPM, peak line |
| TEXT | 0xCE59 | #CECBCE | 13.1 | Peak values, bank |
| DIM | 0x8C71 | #8C8E8C | 6.4 | Types, quiet readouts, labels, ticks |
| GREEN | 0x4E2D | #4AC76B | 9.7 (7.2 on TROUGH) | Level to -6 dB, play |
| AMBER | 0xFD00 | #FFA200 | 10.4 (7.8 on TROUGH) | Level -6 to 0 dB, MUTE, warnings |
| RED | 0xFACA | #FF5952 | 6.8 (5.1 on TROUGH) | Level over 0 dB, alarms, record |
| BLUE | 0x5D7F | #5AAEFF | 8.9 | SOLO |
| TROUGH | 0x2124 | #212421 | 1.3 | Empty meter: decoration, the ticks carry the scale |

**Track color.** `RGB::fromHue(output->colour)`, scaled so its largest channel is 255, then mixed toward white an eighth at
a time until it has 7:1 on black. Every one of the 192 hues then works as an outline, and as a fill under black text.

**Dimmed track color** (muted, or silenced by another track's solo): each channel times 3/5; the name is then DIM.

Color is never the only sign: MUTE, SOLO, CLIP and STOP are words, and an over has a `+`, a filled box and a position
above the 0 tick. A red track's name key can look like an alarm, but alarms are only ever in the status line or on the
peak number.

## 5. Meters

- **Scale**: even in dB, -48 to +6, 1.5 px a dB: height = floor((dB + 48) x 1.5 + 0.5), clamped to 0-81. So 0 dB is
  72 px, -6 is 63, -12 is 54, -24 is 36, -36 is 18. The HDMI dashboard has the same range.
- **0 dB** is the dashboard's `kMixFullScale` (114800000): the mix level that reaches full scale with the song's volume
  at its default. A track over 0 is a warning about that track; only the output's CLIP says the sound really clipped.
- **Level**: `output_meters` peak, the larger of the two channels, so one bar, not two. Up at once; down 20 dB a second
  (2 dB, 3 px, an update), as on the dashboard.
- **Peak line and number**: the highest level, held 1.5 s, then down 20 dB a second. The number is rounded to a whole dB
  and changes at most twice a second when falling; it rises at once. The line isn't drawn under 2 px.
- **Over**: above 0 dB, the number gets the red box, and shows the highest over until 3 s after the last one. A peak that
  rounds to 0 shows `+0`, so an over always has its sign.
- **Colors by height**: rows 0-62 green, 63-71 amber, 72-80 red, whatever the level.

## 6. Readouts: quiet until something is wrong

| Readout | Quiet (DIM) | Warning (AMBER box, black text) | Alarm (RED box, black text) |
|---|---|---|---|
| Audio load | under 70% | 70 to 89%; back to quiet under 65% | from 90%; back to warning under 85% |
| Underruns | 0 | none | For 10 s after the count last rose. Then AMBER text without a box until the engine restarts |
| Output | under full scale | none | `CLIP` for 3 s after the last sample at 0.999 of full scale |

The boxes have fixed places, so nothing moves when one lights.

## 7. Text that doesn't fit

- **Track name**: 9 characters. Longer: cut, but a number at the end stays (`FIELD REC 128` is `FIELD 128`), the dashboard's
  `shortened()`. Spaces at the cut go. Never made smaller, never scrolled. Two names cut alike still have their numbers.
- **Song name**: the first 28 characters. Never saved: `UNSAVED SONG`.
- **Popup**: the first 52 characters.

## 8. What redraws when

| Part | Looked at | Drawn when |
|---|---|---|
| Meters, peaks | 10 times a second (`MirrorPublisher::kDashboardSeconds`) | Its height or number changed |
| Position, play state, names, colors, mute, solo, selection | 10 times a second (`engine_status`) | It changed |
| Audio load, output | 4 times a second | It changed |
| Popup, dock | When the engine shows or hides one | It changed |

Keep one 960 x 160 RGB565 picture and draw only the changed elements into it. The display takes whole frames only (327,680
bytes), so send one if anything changed, at most 10 a second, and otherwise leave it to the 1-second keep-alive. That is
3.3 MB/s while playing. Draw and send on the Push screen's thread, never the firmware's. Try 20 a second only after
measuring the audio load on the board (ADR 0007: a busy picture costs the engine).

## 9. Cases

| Case | What shows | Picture |
|---|---|---|
| Normal | All of the above | [normal](push-mix-page/normal.png) |
| Fewer than 8 tracks | Columns without a track are black | [few-tracks](push-mix-page/few-tracks.png) |
| More than 8 | The 8 in the Push's window (spec 7.1), in the Session grid's order; the bank readout; numbers carry on from the bank before. The page follows the window, it has none of its own | [bank-long-names](push-mix-page/bank-long-names.png) |
| MIDI, CV | `NO METER`, so it never looks like a silent audio track. Mute and solo still show | [normal](push-mix-page/normal.png) |
| Silent audio track | Empty meter with its ticks, no number | [stopped](push-mix-page/stopped.png) |
| Muted, soloed | The word. Muted tracks and those another's solo silences are dimmed. Both can show at once. The selected key stays filled at full color | [muted-soloed](push-mix-page/muted-soloed.png) |
| Clipping | Section 5 for a track, section 6 for the output | [clipping](push-mix-page/clipping.png) |
| Underrun, high load | Section 6 | [underrun](push-mix-page/underrun.png) |
| Stopped | DIM square and `STOP`, BPM stays. Meters keep falling and showing tails | [stopped](push-mix-page/stopped.png) |
| No song | Health readouts and `NO SONG`, 3x, centered at y 81. Only after 0.5 s without one, so loading a song doesn't flash | [no-song](push-mix-page/no-song.png) |
| Nothing from the engine yet | As no song, but `STARTING`, and `--` for the values | none |
| Popup, with its text | Banner over y 44-71, full width: 2 px white frame, black inside, text 3x white at y 48. Peaks and the tops of the meters are hidden meanwhile, the rest keeps moving. Over and CLIP times wait while covered | [popup](push-mix-page/popup.png) |
| Popup, before its text is available; Deluge menu | The OLED dock, 2x: frame 351, 44, 258, 96; image 352, 44, 256, 96 (the frame's top and bottom rows are the image's own first and last). It covers tracks 4 and 5 between their types and their names, and no other track's text or meter | [oled-dock](push-mix-page/oled-dock.png) (a stand-in image) |

## 10. Data the page needs

"Snapshot" is `engine_status::Status` and `DashboardData`, on the bypuh0jq branch; not on master yet.

| Field | State |
|---|---|
| Song name, BPM, outside clock, playing, recording, bar and beat | In the snapshot. Counting in: on the branch, not committed at the time of writing |
| Audio load, underruns, output peak | There, in `SharedMirror`, for the HDMI kiosk |
| Track count, name, type | In the snapshot. Names are cut to 14 characters there, which can lose the number at the end |
| Track peak | There (`DashboardData::peaks`). `Meters::take()` allows **one reader**: the dashboard and this page must share what one of them takes |
| **Track color** | Missing: `Output::colour`, a hue |
| **Muted, soloed** | Missing. In Session: the state of the track's active clip. In Arranger: `Output::mutedInArrangementMode`, `soloingInArrangementMode` |
| **Which track is selected** | Missing as an index: the snapshot has only the current track's name and type |
| **Grid order and window** | Missing: the snapshot lists outputs in `firstOutput` order; the Session grid shows them in the reverse, without outputs that have no active clip (`SessionView::gridTrackFromIndex()`), from `songGridScrollX` and the Push's window |
| **Popup text** | Missing: the display text hook (5vwxh1vv) |
| Volume, pan, sends | Missing; for the next version only |

## 11. Where this departs from the spec, and why

1. **A status line in the upper strip** until the keys there do something; the spec's Mix has no song, tempo or health.
2. **Track type in the encoder header** until there are values for it.
3. **One 32 px meter bar, not two of 5 px**: 5 px is 1.3 mm, too thin from arm's length, and there is one level per track,
   not two.
4. **MUTE and SOLO as words, only when on**, not [M] and [S] boxes always: they aren't buttons, and at this size a word
   reads where a letter in an outline doesn't.
5. **The track name once**, not three times, which makes room for 14 px text.
6. **Type sizes**: the host's bitmap font (section 3).
7. **Track colors are lightened** to 7:1: pure blue has 2.4:1 on black.
