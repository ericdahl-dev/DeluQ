# The Push's Mix page: levels, and volume on the encoders

The build design for the first page the host draws itself on the Push 2's display: the Mix view of
[push2-ux-spec.md](../push2-ux-spec.md) (sections 4 and 4.4). The first version only showed; now the 8 encoders above
the display set the 8 tracks' volumes, and each strip shows its volume under its encoder (section 12, Dex 8sy351of) and as a mark beside its meter (section 13,
Dex q8h87qqc). The keys above the display choose volumes or pans, and those below select the tracks (section 14, Dex
ue7ubxax). Sends are still to come. Not yet tried on a real Push 2.

![All cases at 2x](push-mix-page/contact-sheet-2x.png)

The pictures are made by [push_mix_page.py](push_mix_page.py) (standard library only) with the host's own glyphs and
RGB565 colors. If this text and a picture disagree, this text is right. `push_mix_page_test.py` checks the rules.

## 1. The screen

960 x 160, 8 columns of 120. Column i starts at X = 120i, under encoder i. One pixel is about 0.25 mm.

| Band (y) | Before the keys (sections 2 to 13) | As the spec has it. What is there of it now: section 14 |
|---|---|---|
| 0-19 | Status line: song, health, transport, bank | The spec's upper strip. Keys [Volume] [Pan] [Reverb] [Delay] [Sidechain] take x 0-599 and [Master] x 840-959; transport stays at x 600-839. Song and bank go; a health readout that is not quiet takes the place of the BPM (x 720-839). |
| 20-43 | Encoder header: track number and volume (section 12); MIDI and CV: number and type | The same, for whichever property the upper strip picks |
| 44-139 | Meter, peak, fader mark, MUTE, SOLO | The same |
| 140-159 | Track names | The same, as the lower row's labels |

Nothing in y 44-159 moves between the two versions.

## 2. Exact layout

Positions are x, y, width, height in pixels. Text positions are the top left of the first glyph. "2x" is a 14-pixel-high
glyph (section 3). Draw in the order listed, on black: status line, columns, then the popup or the dock.

### Status line

| Element | x, y, w, h | Text |
|---|---|---|
| HAZE key | 242, 0, 100, 20 | Section 14. It took the song's name's place, which the HDMI screen has whole |
| Audio load | box 346, 0, 85, 20 | labels AUDIO / LOAD 1x at (349, 2) and (349, 11); value 2x at (382, 3): `5%`, a whole number, at most `999%` |
| Underruns | box 434, 0, 75, 20 | UNDER / RUNS at (437, 2), (437, 11); value at (470, 3): `0`; 1000 and more: `1K+` |
| Output | box 512, 0, 81, 20 | OUT / DBFS at (515, 2), (515, 11); value at (542, 3): `-12`, `-INF`, `CLIP` |
| Play state | 606, 4, 12, 12 | playing: green triangle; recording: red disc; stopped: DIM square |
| Position | 626, 3, 94, 14 | 2x, white: `12.3`; counting in: `COUNT`; stopped: `STOP`, DIM |
| BPM | right edge 814, y 3 | 2x, white: `100.0`; from 999.95, no decimal |
| Clock | 818, 10, 17, 7 | 1x, DIM: `BPM`, or `EXT` on an outside clock |
| Bank | right edge 956, y 3 | 2x, TEXT: `9-16/24`. Only when the window doesn't show every track. From track 100 on, the first number alone: `100/108` |

### Each track's column

| Element | x, y, w, h | Notes |
|---|---|---|
| Number | X+10, 25, 34, 14 | 2x, DIM: `2`. The track's place in the Session grid, from 1. A track without a volume (MIDI, CV) has its type after it, as before: `6 MIDI`. Always DIM: the name key shows the selection |
| Volume | right edge X+74, y 25 | 2x, WHITE: `40`, 0 to 50 (section 12). DIM when the track is dimmed. Nothing for MIDI and CV |
| Color bar | X+4, 44, 112, 4 | Track color |
| Over mark | X+6, 51, 52, 20 | RED box, only after an over (section 5); the peak on it is then black |
| Peak, in dB | X+10, 54, 46, 14 | 2x, TEXT: `-12`, `0`, `+3`. Nothing below -48 |
| `0` label | X+63, 60, 5, 7 | 1x, DIM |
| Meter | X+76, 54, 32, 81 | TROUGH, then the level from the bottom (y 134) up |
| Ticks | X+70, 4 x 1, at y 63, 81, 99, 117 | 0, -12, -24, -36 dB, DIM; the same rows are cut black through the meter, on top of the level |
| Peak line | X+76, 135 - height, 32, 2 | White |
| Fader mark | tip X+109, y 135 - mark height (134 at height 0); 5 x 9 | A left-pointing triangle at the volume's place on the meter's scale (section 13). WHITE, or DIM when the track is dimmed. Nothing for MIDI and CV |
| SOLO | box X+6, 94, 54, 20; text X+10, 97 | BLUE box, black 2x text. Only when soloed |
| MUTE | box X+6, 117, 54, 20; text X+10, 120 | AMBER box, black 2x text. Only when muted |
| No meter | centered in X+76, w 32, y 86 and 95 | `NO` / `METER`, 1x, DIM: MIDI and CV. No trough, ticks or peak |
| Name key | X+2, 140, 116, 20; text centered, y 143 | 2x, 9 characters. Selected: filled in the track color, black text. Selected but dimmed (section 4): a 2-pixel outline in the full color, DIM text. Others: 1-pixel outline in the color, white text (dimmed: dimmed color, DIM text) |

## 3. Font

One font: the host's own 5x7 capitals in a 6-pixel cell, `kFont` and `drawText()` in
`deluge/tests/unit/surface/font5x7.cpp` (it was in `hdmi_mirror.cpp`). **No new font is needed.**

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
| WHITE | 0xFFFF | #FFFFFF | 21 | Names, song, position, BPM, peak line, volume, fader mark |
| TEXT | 0xCE59 | #CECBCE | 13.1 | Peak values, bank |
| DIM | 0x8C71 | #8C8E8C | 6.4 | Numbers, types, quiet readouts, labels, ticks, a dimmed track's volume and fader mark |
| GREEN | 0x4E2D | #4AC76B | 9.7 (7.2 on TROUGH) | Level to -6 dB, play |
| AMBER | 0xFD00 | #FFA200 | 10.4 (7.8 on TROUGH) | Level -6 to 0 dB, MUTE, warnings |
| RED | 0xFACA | #FF5952 | 6.8 (5.1 on TROUGH) | Level over 0 dB, alarms, record |
| BLUE | 0x5D7F | #5AAEFF | 8.9 | SOLO |
| TROUGH | 0x2124 | #212421 | 1.3 | Empty meter: decoration, the ticks and the number carry the value |

**Track color.** `RGB::fromHue()` of the output's hue (section 10) (a raised cosine for each channel), scaled so its largest channel is 255, then mixed toward white an eighth at
a time until it has 7:1 on black. Every one of the 192 hues then works as an outline, and as a fill under black text.
Examples for the test: hue 0 is 0xFB0C, 32 is 0xFFE0, 45 is 0x47E0, 64 is 0x07E0, 150 is 0xAC1F.

**Dimmed track color**: each channel times 3/5, for the color bar and the name key's outline; the name is then DIM. A track
is dimmed when the engine wouldn't play it: in Session, not `Song::isClipActive()` for its active clip; in Arranger, not
`Song::isOutputActiveInArrangement()`. Solo wins over both: a soloed track is never dimmed, even muted or with its clip
off.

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
| Underruns | 0, or none for 60 s | none | For 10 s after the count last rose, then AMBER text without a box to 60 s. Then DIM again; the count stays |
| Output | under full scale | none | `CLIP` for 3 s after the last sample at 0.999 of full scale |

The output value is `SharedMirror::outputPeak`, the louder channel, in whole dB, held 1.5 s and then down 20 dB a second,
as the meters; under -60 it is `-INF`. The boxes have fixed places, so nothing moves when one lights.

## 7. Text that doesn't fit

- **Track name**: 9 characters. Longer: cut, but a number at the end stays (`FIELD REC 128` is `FIELD 128`), the dashboard's
  `readout::fitName()`. Spaces at the cut go. Never made smaller, never scrolled. Two names cut alike still have their numbers.
- **Popup**: the first 52 characters.

## 8. What redraws when

| Part | Looked at | Drawn when |
|---|---|---|
| Meters, peaks | 10 times a second (`MirrorPublisher::kDashboardSeconds`) | Its height or number changed |
| Position, play state, names, colors, mute, solo, selection | 10 times a second (`engine_status`) | It changed |
| Volume and fader mark | 10 times a second (`engine_status`), and at once after the Push's own encoder sets it | The number changed (volume), or the mark's height changed (mark: erase the old 5 x 9 box at X+109, draw the new) |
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
| More than 8 | The 8 in the Push's window (spec 7.1), in the Session grid's order, in Arranger too; the bank readout; numbers carry on from the bank before. The total is `SessionView::gridTrackCount()`. The page follows the window, it has none of its own | [bank-long-names](push-mix-page/bank-long-names.png) |
| MIDI, CV | `NO METER`, so it never looks like a silent audio track. Mute and solo still show | [normal](push-mix-page/normal.png) |
| Silent audio track | Empty meter with its ticks, no number | [stopped](push-mix-page/stopped.png) |
| Muted, soloed | The word. Muted tracks that aren't soloed, and those another's solo silences, are dimmed. Both words can show at once | [muted-soloed](push-mix-page/muted-soloed.png) |
| Clip off (Session) | Dimmed, without MUTE. A song often has many clips off, and a wall of MUTE boxes would hide the rest | [clips-off](push-mix-page/clips-off.png) |
| Clipping | Section 5 for a track, section 6 for the output | [clipping](push-mix-page/clipping.png) |
| Underrun, high load | Section 6 | [underrun](push-mix-page/underrun.png) |
| Stopped | DIM square and `STOP`, BPM stays. Meters keep falling and showing tails | [stopped](push-mix-page/stopped.png) |
| No song | Health readouts and `NO SONG`, 3x, centered at y 81. Only after 0.5 s without one, so loading a song doesn't flash | [no-song](push-mix-page/no-song.png) |
| Nothing from the engine yet | As no song, same size and place, but `STARTING`, and `--` for the values | none |
| Popup, with its text | Banner over y 44-71, full width: 2 px white frame, black inside, text 3x white at y 48. Peaks, the tops of the meters and of the fader marks (a mark wholly from position 86 up, its middle at y 67 or above) are hidden meanwhile, the rest keeps moving. An over's 3 s wait while it is covered, so it is seen afterward; CLIP is never covered and never waits | [popup](push-mix-page/popup.png) |
| Volumes | 0 to 50 over each audio strip's encoder, and the fader mark beside its meter: 0 and 1 are `0` with the mark at the meter's bottom, 50 has it at +4 dB. MIDI shows its type and no mark. From track 100 on, the number still keeps 9 px clear of the volume | [volumes](push-mix-page/volumes.png) |
| A dimmed track's volume | Number and fader mark in DIM, as its name. The selected track dimmed too | [volumes-dimmed](push-mix-page/volumes-dimmed.png) |
| The selected track at 0 | The mark at the meter's bottom, rows 130 to 138: a black row (139) above the filled name key | [volume-zero-selected](push-mix-page/volume-zero-selected.png) |
| Popup, before its text is available; Deluge menu | The OLED dock, 2x: image at 352, 44, 256, 96, then a white 1 px frame at 351, 44, 258, 96 over it, which replaces the image's first and last rows. It covers tracks 4 and 5 between their types and their names (their overs wait), 5 px of track 3's color bar, the right 3 px of track 3's fader mark (its tip shows) and 3 px of track 6's boxes, but no other text or meter. It also covers NO SONG. While it is open no banner is drawn: the popup is already in the image | [oled-dock](push-mix-page/oled-dock.png) (a stand-in image) |

## 10. Data the page needs

"Snapshot" is `engine_status::Status` and `DashboardData`, on the bypuh0jq branch; not on master yet.

| Field | State |
|---|---|
| Song name, BPM, outside clock, playing, recording, bar and beat | In the snapshot. Counting in: on the branch, not committed at the time of writing |
| Audio load, underruns, output peak | There, in `SharedMirror`, for the HDMI kiosk |
| Track count, name, type | In the snapshot. Names are cut to 14 characters there, which can lose the number at the end |
| Track peak | There (`DashboardData::peaks`). `Meters::take()` allows **one reader**: the dashboard and this page must share what one of them takes |
| **Track color** | Missing: the output's hue, the `int16_t` after `soloingInArrangementMode` in `model/output.h` (0: not chosen yet, the Session grid then gives it one) |
| **Muted, soloed** | Missing. Arranger: `Output::mutedInArrangementMode`, `soloingInArrangementMode`. Session has no mute of its own, only a clip that is on or off: off is the active clip's `activeIfNoSolo` false, soloed is its `soloingInSessionMode`. So MUTE shows only in Arranger |
| **Session or Arranger** | Missing: whether `currentPlaybackMode` is `&arrangement`, playing or stopped. That, not the view on the screen, decides what mute, solo and dimming mean here |
| **Which track is selected** | Missing as an index: the snapshot has only the current track's name and type |
| **Grid order and window** | Missing: the snapshot lists outputs in `firstOutput` order; the Session grid shows them in the reverse, without outputs that have no active clip (`SessionView::gridTrackFromIndex()`), from `songGridScrollX` and the Push's window |
| **Popup text** | Missing: the display text hook (5vwxh1vv) |
| **Volume** | Missing: each track's volume knob position, 0 to 128 (the firmware's -64 to +64 plus 64), of the same parameter the Deluge's volume gold knob sets, read from the track's **active clip** (spec D7: volume lives in each clip). Synth: the patched `params::GLOBAL_VOLUME_POST_FX` (`Sound`, `modKnobs[0][1]`); kit (its whole-kit volume) and audio: the unpatched `params::UNPATCHED_VOLUME` (`GlobalEffectable`). None for MIDI and CV. In the snapshot as a per-track `std::optional<int>` or a value with a "none" mark |
| **Pan** | As the volume, of the parameter the pan gold knob sets: a synth's patched `params::LOCAL_PAN` (`modKnobs[0][0]`), a kit's and an audio track's unpatched `params::UNPATCHED_PAN` |
| Sends | Missing; for the upper strip's keys, later |

## 11. Where this departs from the spec, and why

1. **A status line in the upper strip** until the keys there do something; the spec's Mix has no song, tempo or health.
2. **The track number stays in the encoder header**, DIM, before the volume, and the value has no name above it: the
   name is the lower key, one row down from where the spec has it. The type shows only where there is no volume.
3. **One 32 px meter bar, not two of 5 px**: 5 px is 1.3 mm, too thin from arm's length, and there is one level per track,
   not two.
4. **MUTE and SOLO as words, only when on**, not [M] and [S] boxes always: they aren't buttons, and at this size a word
   reads where a letter in an outline doesn't.
   In Session a track turned off with the Mute button (spec 5.2) is dimmed, without the word (section 9).
5. **The track name once**, not three times, which makes room for 14 px text.
6. **Type sizes**: the host's bitmap font (section 3).
7. **A popup is white on black in a frame**, not a white bar: 28 x 960 white pixels are a flash on a dark stage.
8. **Track colors are lightened** to 7:1: pure blue has 2.4:1 on black.
9. **Volume as the Deluge's 0 to 50, not dB** (section 12), and its place as a mark on the meter's dB scale (section 13).
10. **No touch highlight** yet (spec 4.1's encoder touch): section 12.

## 12. Volume on the encoders

Pressing Mix puts the 8 encoders above the display on the 8 tracks under them: turning encoder i sets the volume of the
track in column i, through the firmware's own volume parameter, the one the Deluge's volume gold knob sets. The strip
shows the volume in the encoder header, under the encoder, as Ableton's Push does, and its place on the meter's scale as
a mark beside the meter (section 13).

![Volumes](push-mix-page/volumes.png)

**The number is the Deluge's 0 to 50**, not dB (a new synth starts at 40, `kDefaultSoundVolumeUserValue`). It is what the Deluge's own popup shows for volume
(`View::calculateKnobPosForDisplay()`), what its manual and menus use, and what the OLED dock shows if a Deluge popup
opens. dB would need each track type's volume curve (synths' patched volume and kits' and audio's unpatched one differ),
and would put a second dB scale beside the meter's, which measures what the track really adds to the mix.

| Element | x, y, w, h | Rule |
|---|---|---|
| Number | right edge X+74, y 25 | 2x. `round(position / 128 x 50)`, halves away from zero (C++ `std::round`; in Python `floor(x + 0.5)`, not `round()`). Position 0: `0`; 1: `0`; 32: `13`; 64: `25`; 96: `38`; 102: `40`; 128: `50` |
| Track number | X+10, 25 | 2x, DIM, as section 2. The widest, `128`, ends at X+43: 9 px clear of `50`, which starts at X+53 |

**No bar.** The first version had a 36 px bar after the number (X+80, 28, 36, 8), lit in proportion to the position. The
fader mark (section 13) replaced it: the bar was linear in the knob's position and the mark is in dB, so the two would
have shown one value on two scales (the default, 40, filled 80% of the bar but sits at 89% of the meter's height). The
mark is on the scale the meter is read on; the number is the exact value. X+80 to X+119, y 20 to 43, is now empty.

- **Colors**: number WHITE; for a dimmed track (section 4: muted, clip off, or silenced by another's solo), DIM, as the
  fader mark.
- **0 is not none**: a track at 0 shows `0`, and its fader mark sits at the meter's bottom (section 13). MIDI and CV have
  no volume: no number, no mark, and the header keeps `6 MIDI` as before, so neither can look like the other.
- **What moves it**: anything that changes the parameter, the Push's encoder, the Deluge's gold knob, automation, undo, a
  clip launch that brings another clip's volume. The page shows the parameter, never a value of its own, so it can't
  drift. When the Push's encoder turns it, draw the new value at the next frame (section 8), not the next snapshot.
- **No firmware popup over the meters**: a volume set from the Mix page must not raise the Deluge's value popup, whose
  banner (section 9) would cover every peak and meter top on each turn; the header already shows the value. Other
  popups are drawn as before.
- **No touch highlight in this version.** The spec's encoder touch (4.1) inverts the header cell and opens an overlay over
  x 0-479, which would hide four strips' meters. The value moving under the finger is the feedback. The touch notes 0-7
  are left to the encoder-touch work.
- **Automated or per-clip** marks (spec 4.1's dot, D7's "this clip") are not drawn yet.


## 13. Fader mark

Each audio strip (synth, kit, audio) has a small left-pointing triangle just right of its meter, at the height on the
meter's dB scale that its volume knob's gain reaches, so it reads against the same ticks as the level (Dex q8h87qqc,
"a mark where the fader is set"): a small triangle beside the meter, as on mixer faders.

![Volumes](push-mix-page/volumes.png)

### The volume curve: the same for every track type

The page knows each track's knob position, 0 to 128 (section 10). The knob's gain against that position is the same
curve for all three types, though they reach it by different code:

- **Synth**: the patched `params::GLOBAL_VOLUME_POST_FX`. With no cables, `Patcher::combineCablesLinear()` gives
  `linearBase(preset x paramRanges[p] >> 32) - 2^29`. The volume's range is the default 2^30 (`getParamRange()`), so that
  is `preset >> 2` (the `& ~7` is under 0.0001 dB). `getFinalParameterValueVolume(134217728, preset >> 2)`
  (`util/functions.cpp`) is the final value.
- **Kit (the whole kit) and audio**: the unpatched `params::UNPATCHED_VOLUME`.
  `GlobalEffectableForClip::RenderAdjustments::volume()` is `getFinalParameterValueVolume(134217728,
  cableToLinearParamShortcut(preset)) >> 1`, and `cableToLinearParamShortcut()` is `preset >> 2`. The `>> 1`, the kit's
  `+ 1/4` and filter-set gain, and audio's `+ 0.22` (`renderOutput()`) are fixed: they move every position by the same
  dB and don't change the curve.

Both then compute `positive = preset / 4 + 2^29` and a gain of `(positive >> 16) x (positive >> 15)`, a parabola. The
knob's preset at position n (0 to 128) is `(n - 64) << 25` (`ParamCollection::knobPosToParamValue()`, 2^31 - 1 at 128),
so `positive = n x 2^23` exactly and **the gain goes as n squared: 40 x log10(n / 102) dB against position 102**, exact
in integers up to 127, and 0.001 dB under at 128. One host-side mapping from the position serves every type; **no new
data is needed**.

| Position | 0-50 | Synth | Kit | Audio |
|---|---|---|---|---|
| 0 | 0 | silence | silence | silence |
| 1 | 0 | -80.3 dB | -80.3 dB | -80.3 dB |
| 32 | 13 | -20.1 dB | -20.1 dB | -20.1 dB |
| 64 | 25 | -8.1 dB | -8.1 dB | -8.1 dB |
| 96 | 38 | -1.1 dB | -1.1 dB | -1.1 dB |
| 102 | 40 | 0 | 0 | 0 |
| 115 | 45 | +2.1 dB | +2.1 dB | +2.1 dB |
| 128 | 50 | +3.9 dB | +3.9 dB | +3.9 dB |

dB against position 102, the Deluge's 40.

### What the mark's 0 dB means

**The mark shows the knob's gain against position 102 (the Deluge's 40), on the meter's scale.** A fader at 40 points
at the 0 tick; at 50 it is 4 dB above it; at 25, 8 dB below. It is not the meter's 0 dB (`kMixFullScale`, section 5),
and not unity gain: position 102 is where a new synth starts (`kDefaultSoundVolumeUserValue`), and the anchor gives the
whole knob a place on the scale (-48 dB is position 6.4, +6 dB is never reached), where unity, position 64, would put
everything over 90 off the top. What it is good for: turning a fader down 6 dB moves its mark down to the -6 dB row
(9 px), the same 9 px the track's level falls by.

Honest limits:

- **The default differs by type.** A new synth starts at 102 (40), a kit made without a preset file at 64 (25,
  `GlobalEffectable::initParams()`: UNPATCHED_VOLUME 0; a kit preset's own `volume` wins), a new audio track at 48 (19,
  `initParamsForAudioClip()`: -2^29). So such a kit's mark is at -8 dB and a fresh audio track's at -13 dB. That is the knob's real place: they are turned lower.
- **The same position doesn't mean the same mix level across types.** Kit and audio output stages add fixed gains a
  synth doesn't (above). The meter shows what each track really adds; the mark shows only where the knob is.
- **Patch cables to a synth's volume, and the sidechain, are not in the mark.** It shows the knob, as the number does.
- **Between positions**: the page has the position, rounded (`paramValueToKnobPos()`); the param can sit between two. A
  new synth's 40 is 0.4 of a position above 102, +0.14 dB: the same row.

### Spec

| Element | Rule |
|---|---|
| Mark height | `0` for position 0; else the meter's own height for `40 x log10(position / 102)` dB: `floor((dB + 48) x 1.5 + 0.5)`, clamped 0 to 81 (section 5). In Python `math.floor(x + 0.5)`, not `round()`. The nearest to a half are positions 104 and 126, about 0.006 from it, so float and double agree; the table below is the check |
| Middle row | `y = 135 - mark height`. That is the row the meter's tick for the same dB is on (0 dB: y 63). Height 0 (positions 0 to 6, under -48 dB) is the one exception: y 134, beside the meter's bottom row, not y 135, so the mark's last row is y 138 and y 139 stays black above the name key (at y 135 the mark touched the key, and read as a notch in a selected track's filled key). Height 1 never occurs (position 7 is height 2, y 133). No other clamp: the highest, position 128, is height 78, y 57 |
| Shape | A left-pointing triangle, 9 rows by 5 px, tip at X+109 (a 1 px black gap after the meter's last column, X+107). Row middle + d, d from -4 to 4: x from X+109+abs(d) to X+113, so 5, 4, 3, 2, 1 px wide, flat right edge at X+113 |
| Rows, listed | middle-4: X+113. middle-3: X+112-113. middle-2: X+111-113. middle-1: X+110-113. middle: X+109-113. middle+1 to +4: as -1 to -4 |
| Clearances | Rows run from middle-4 to middle+4: y 53 to 61 at the top (color bar ends y 47), y 130 to 138 at the bottom, then y 139 black (name key starts y 140). X+114 to X+119 stays black: 6 px to the next column, 8 to its first pixel |
| Color | WHITE; DIM when the track is dimmed (section 4: muted, clip off, silenced by another's solo), as the number. Nothing for MIDI and CV |
| Order | After the meter, its ticks and its `0`, before SOLO and MUTE, the popup and the dock. It shares no pixel with the meter or the peak line (X+76 to X+107), so their order doesn't matter |

### Worked examples

| Position | 0-50 | dB | Mark height | Middle row y | Rows |
|---|---|---|---|---|---|
| 0 | 0 | silence | 0 | 134 | 130-138 |
| 1 | 0 | -80.3 | 0 | 134 | 130-138 |
| 6 | 2 | -49.2 | 0 | 134 | 130-138 |
| 7 | 3 | -46.5 | 2 | 133 | 129-137 |
| 16 | 6 | -32.2 | 24 | 111 | 107-115 |
| 32 | 13 | -20.1 | 42 | 93 | 89-97 |
| 48 | 19 | -13.1 | 52 | 83 | 79-87 |
| 64 | 25 | -8.1 | 60 | 75 | 71-79 |
| 96 | 38 | -1.1 | 70 | 65 | 61-69 |
| 100 | 39 | -0.3 | 71 | 64 | 60-68 |
| 101 | 39 | -0.2 | 72 | 63 | 59-67 |
| 102 | 40 | 0 | 72 | 63 | 59-67 |
| 104 | 41 | +0.3 | 73 | 62 | 58-66 |
| 115 | 45 | +2.1 | 75 | 60 | 56-64 |
| 126 | 49 | +3.7 | 78 | 57 | 53-61 |
| 127 | 50 | +3.8 | 78 | 57 | 53-61 |
| 128 | 50 | +3.9 | 78 | 57 | 53-61 |

The whole map, as "from this position on, this height" (a 129-entry table in C++ is fine too):

| From position | 0 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 | 17 | 18 | 19 | 20 | 21 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Height | 0 | 2 | 6 | 9 | 11 | 14 | 16 | 18 | 20 | 22 | 24 | 25 | 27 | 28 | 30 | 31 |

| From position | 22 | 23 | 24 | 25 | 26 | 27 | 28 | 29 | 30 | 31 | 32 | 33 | 35 | 36 | 37 | 39 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Height | 32 | 33 | 34 | 35 | 36 | 37 | 38 | 39 | 40 | 41 | 42 | 43 | 44 | 45 | 46 | 47 |

| From position | 40 | 42 | 44 | 45 | 47 | 49 | 51 | 53 | 55 | 57 | 59 | 61 | 64 | 66 | 69 | 71 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Height | 48 | 49 | 50 | 51 | 52 | 53 | 54 | 55 | 56 | 57 | 58 | 59 | 60 | 61 | 62 | 63 |

| From position | 74 | 77 | 80 | 83 | 86 | 90 | 93 | 97 | 101 | 104 | 109 | 113 | 117 | 122 | 126 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Height | 64 | 65 | 66 | 67 | 68 | 69 | 70 | 71 | 72 | 73 | 74 | 75 | 76 | 77 | 78 |

- **What moves it**: whatever moves the number (section 12); it is redrawn with it (section 8).
- **Hidden by**: the popup banner, from its middle at y 67 up (position 86 and up, section 9); the OLED dock covers track
  3's mark but its tip (section 9).

## 14. Pans and track select

![Pans](push-mix-page/pans.png)

![Pans of tracks 101 to 108](push-mix-page/pans-from-101.png)

![Sends](push-mix-page/sends.png)

**The keys above the display** (CC 102 to 104) choose what the 8 encoders turn: VOLUME, on each time Mix is opened, PAN, or
HAZE, the tracks' sends to the song's texture effect ([push-haze.md](push-haze.md) section 4). The spec's other keys (Reverb, Delay, Sidechain, Master) have nothing to turn yet, so their buttons are dark and do
nothing. **The keys below the display** (CC 20 to 27) select the track over them (spec 5.2). Off the page all 16 are the
Deluge's, as before.

| Element | x, y, w, h | Rule |
|---|---|---|
| VOLUME key | 2, 0, 116, 20; text centered, y 3 | 2x. Chosen: filled WHITE, black text. Not: a 1 px DIM frame, white text |
| PAN key | 122, 0, 116, 20 | The same |
| HAZE key | 242, 0, 100, 20 | As the others, 16 px narrower: AUDIO LOAD's box begins at x 346. It took the place of the song's name, which the HDMI screen has whole |
| Send, as a number | right edge X+74, y 25 | In the volume's place while HAZE is chosen: `OFF`, then `1` to `50`, numbered as volumes; one that isn't 0 never says `OFF` or `0`. WHITE, `OFF` DIM, both DIM when the track is dimmed. None for MIDI and CV |
| `NO AUTO`, `NOT PER STEP` | bank's place; 722, 0, 236, 20 | With HAZE chosen alone, while Record is on and while a step is held: [push-haze.md](push-haze.md) section 4 |
| Pan, as a number | right edge X+74, y 25 | In the volume's place while PAN is chosen. The Deluge's own -25 to 25 (`View::calculateKnobPosForDisplay()`), with the side as a letter, as `L13`, `R25`, and `C` for the center. WHITE, DIM when the track is dimmed |
| Pan, as a bar | line X+80 to X+112, y 31, DIM; bar from X+96, y 29-33; center X+96, y 26-36 | 16 px to either side of the center: `round((position - 64) / 4)`, and at least 2 px for any pan off the center. In the number's color |
| Track number from 100 on | X+10, y 32 | 1x while PAN or HAZE is chosen: `L25` starts at X+40, and three digits at 2x end at X+43. Under VOLUME it stays 2x |

- **The fader mark stays the volume's** while PAN is chosen: it is on the meter's scale, where a pan has no place.
- **A short stop at the center** (Eric, 2026-12-24): a pan turned onto the center rests there for 12 of the encoder's
  steps, about 20 degrees, before it goes on. Turned back it leaves at once, and one that starts at the center moves at
  once. However fast it is turned it stops the same.
- **What can't be done is dark beforehand** (Eric, 2026-12-24): a column without a track, and all 8 lower keys while a
  menu or browser is open or a pad has been held for a quarter of a second: a track can't be selected then. A shorter tap
  doesn't put them out, or they would blink at every pad.

**The buttons' lights** (values as push-button-leds.md section 2):

| Button | Light |
|---|---|
| 102 to 104 | The one chosen 122 (white), the others 123 (light gray) |
| 105 to 109 | 0; 108 is 122 while HAZE is frozen: `FROZEN`, to its page |
| 20 to 27 | The track's color (section 4) as a cube entry; a third of it for a track not selected |
| 20 to 27 with Mute held | A third of the color for a track that is muted, or in Session has its clip off |
| 20 to 27 with Solo held | A third of the color for a track that isn't soloed |
| 60 Mute, 61 Solo | 123 (light gray); held: Mute amber (cube entry 56, or 122 white until the palette is DeluQ's), Solo blue (125). As the words MUTE and SOLO on the page. Off the page 0: they do nothing there yet |

**Mute and Solo** (spec 5.2): while one is held the lower keys mute or solo their tracks, and all that have a track are
lit, whatever is open or held: neither needs the view. Shift + Mute latches Mute until it is pressed again or the page is
left. What they do is the Deluge's own:

- **In Session** a track has no mute of its own. Its clip is switched off or on, at once: what Shift and its status pad do
  (`Session::toggleClipStatus()`, `soloClipAction()`, both with `doInstant`). Without Shift the Deluge waits for the end
  of the loop; that is Stop Clip's (decision D6), not built yet.
- **In the Arranger** the track itself is muted or soloed, by the code its status pad runs there.
- **Mute on a soloed track ends the solo** and leaves the track on, in both, as on the Deluge.
