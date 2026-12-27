# The song on the Device page: its compressor

Eric, 2026-12-25, asked how the glue compressor is adjusted (Dex l27t8pcy). Today: in song view press Master, open MASTER, press Shift + Scale twice, and find it behind STUTTER, in no list. This is the design of a page for it: the
[Device page](push-device-page.md), which shows a sound, can also show **the song**. It uses the page keys, the notices, Delete and undo of [the settings' pages](push-device-page-2.md).

**It is built; nothing here has been tried on a real Push 2.** What the build settled is at the end of section 9.

![All cases at 2x](push-song-compressor/contact-sheet-2x.png)

The pictures are made by [push_song_compressor.py](push_song_compressor.py) with the sister pages' drawing code; `push_song_compressor_test.py` checks the rules, and the values against the formulas in the firmware's source. If this text and a picture disagree, this text is
right. What isn't said here is as on the sister pages.

## 1. Two things are called glue

| | The song's compressor | Master glue |
|---|---|---|
| What | The Deluge's compressor on the whole mix, `Song::globalEffectable.compressor` | A second, gentle one after it, a community feature |
| Set by | Six knobs | Nothing: 2:1 over -10 dBFS, on or off |
| Belongs to | The song | The instrument: every song goes through it |

**This page is the first one's, and that is the glue on Eric's songs**: FOUR ENGINES and FIVE ENGINES use it, and Master glue is off there. When Master glue is on as well the page says `+ MST GLUE`, since the meter doesn't show what that takes off ([glue-on](push-song-compressor/glue-on.png)). Its switch would come with the page MASTER (section 8).

## 2. When Device shows the song

**The sound and the song are two states of one page, and one key goes between them: `SONG`, the seventh button above the display.** It is there whenever the page is, in any view: glue is often wanted with a clip open.

![A sound's page with the key](push-song-compressor/sound-with-song-key.png)

| Where | Selected | Device opens on | SONG |
|---|---|---|---|
| Song view, Arranger | A track with a hosted synth, or a kit's hosted drum | Its sound, as today | Goes to the song and back |
| Song view, Arranger | Any other track, or none | **The song**. It was the gold knobs' page there, which is now the song's second, KNOBS | Filled. It does nothing: there is no other page to go to |
| A clip's view, Note view | Any track | Its sound, or its gold knobs, as today | Goes to the song and back |
| No song | | `NO SONG`, as today | Dark |

**Ways back from the song to the sound**, in a clip or with a hosted synth: SONG again; or any key below the display, which selects that track and shows it, the selected one's too. Device closes the page, and opened again it is as in the table.

- **A song one has asked for stays.** Pressed for, it isn't left by opening a clip, changing the view or striking a drum: one adjusts the glue while the arrangement goes on. Where it came up by itself (second row), opening a clip shows that clip's sound, as today.
- **A drum's page in song view stays the drum's** (#281), with its drums on the lower keys. The song is one key away, and SONG again brings the same drum and page back.
- **Affect Entire has no say in this.** Eric's wish was the page when what the knobs turn is the song. But these six aren't the Deluge's knobs' params: they are turned by a command of their own, in every view and with the song's Affect Entire off. Only KNOBS depends on it, and says so as today.
- **The lower keys are the tracks** while the song is shown, in a kit too: beside the song are the tracks. None is filled. The selected one has the 2 px outline, with white text, and is filled while Mute or Solo is held, whose tap is for it ([mute-held](push-song-compressor/mute-held.png)).

**The key's place** is the BPM's (x 720-839), on all states of the page, so it never moves. The Device page then has no BPM; the Mix page and the HDMI screen do. Upper 8 stays the drums', upper 1 to 4 the pages', of which RXL has four
([drum-with-song-key](push-song-compressor/drum-with-song-key.png)).

| Button | Light |
|---|---|
| Upper 7 (108) | The song shown: 122. A sound: 123. No song: 0 |
| Upper 1, 2 (102, 103), the song shown | The page shown 122, the other 123. In a clip's view KNOBS isn't there: 0 |
| Upper 3 (104), the song shown | 123: it opens HAZE's page ([push-haze.md](push-haze.md)) |

## 3. The page

![The compressor at work](push-song-compressor/comp.png)

| Element | x, y, w, h | Rule |
|---|---|---|
| Page keys | X+2, 0, 116, 20 in columns 1 to 3 | `COMP`, `KNOBS`, and `HAZE`, which is never filled here and stays in column 3 in a clip's view. The Mix page's keys; the 6 x 6 square at X+104, 7 for something changed. The page opens on COMP, and the one chosen stays until Device closes it |
| Whose | 364, 3 | 2x, WHITE: `SONG`; 14 px on, TEXT, the song's name, to x 593. The settings' pages' rule: quiet health readouts aren't shown, one that isn't quiet is at x 512, and the name ends at x 503 for it |
| Play state, position | from x 606 | As on every page |
| SONG | 722, 0, 116, 20 | Filled: the song is shown |
| Color bar | 4, 44, 952, 4 | TEXT, as for everything of the song |
| The six controls | columns 1 to 6 | The Device page's columns, with TEXT for the track color |
| Gain reduction | columns 7 and 8 | Section 5 |

| Encoder | 1 | 2 | 3 | 4 | 5 | 6 | 7, 8 |
|---|---|---|---|---|---|---|---|
| Name | THRESH | RATIO | ATTACK | RELEASE | SC HPF | BLEND | |
| Shown | `OFF`, `1` to `50` | `2.0:1` to `256:1` | `0.5 MS` to `64.4 MS` | `50 MS` to `369 MS` | `OFF`, `1 HZ` to `104 HZ` | `0 %` to `100 %` | The meter; they turn nothing |
| A new song | `OFF` | `4.0:1` | `1.3 MS` | `54 MS` | `OFF` | `100 %` | |

- **The units are the firmware's**, from the values it shows itself. **The threshold has none there**, only 0 to 50, and the page keeps that: the firmware counts it down from the song's volume, so the same knob is another number of dB at another volume. Right is lower: more is compressed.
- `RATIO` from 9.95 on is whole, and has no space, so it is one word at 3x. **It stops one step short of its end**, as the Deluge's menu does: at the very end the firmware's formula divides by zero. The gold knob can get there.
- `SC HPF` is the highpass filter of the sidechain: it filters what the compressor listens to, not what one hears, and so keeps the bass from pumping the rest. The firmware calls it HPF, which reads as if it took the song's bass away.
- **There is no makeup knob.** The firmware makes the level up by itself, more as THRESH goes up, so turning it makes the song louder too.
- The firmware has nothing else for this compressor. A track's sidechain is another thing.
- Turning is the page's: end to end in 0.9 of a turn, no popup, a touch inverts the name.

## 4. Off is plain to see

![A new song: off](push-song-compressor/off.png)

| What | When | What shows |
|---|---|---|
| **THRESH is 0**, as in a new song | Nothing in a normal mix gets over the threshold | THRESH says `OFF`. RATIO, ATTACK, RELEASE and SC HPF are DIM with `NO THRESH` in the bar's place, and turn nothing. The meter says `OFF` at 3x and `NO THRESH` under it |
| **BLEND is 0** | None of the compressed signal is in the mix | The same with `NO BLEND`, and BLEND shows `0 %` ([blend-0](push-song-compressor/blend-0.png)). If both are 0, this one |
| On, but nothing is over the threshold | A quiet passage, or stopped | The controls are lit and the meter says `0 DB` over its empty bar ([none-now](push-song-compressor/none-now.png)): on, and waiting |

- **THRESH and BLEND are never dim.** Each can be the one that switches it on. If each waited for the other, a song with both at 0 could never be switched on from here.
- No ratio does nothing: the lowest is 2:1.
- With THRESH at 0 the compressor's soft limit still rounds off the loudest peaks, as in every Deluge song. `OFF` means no gain reduction, not no processing. The manual should say so.

## 5. Gain reduction

![A lot of it](push-song-compressor/heavy.png)

| Element | x, y, w, h | Rule |
|---|---|---|
| Title | 730, 25 | 2x: `GAIN REDUCTION`, WHITE; DIM when off |
| Number | 730, 55; the unit at y 62 | 3x WHITE and 2x: `-3 DB`, the most in the last 1.5 s, in whole dB. `0 DB` below half a dB |
| Master glue | right edge 949, y 62 | 2x, DIM: `+ MST GLUE`, only when that is on |
| Bar | 730, 86, 220, 26 | TROUGH, and AMBER from the left, in two straight parts: **0 to 8 dB at 20 px a dB** (x 730-889), **8 to 20 dB at 5 px a dB** (x 890-949). Rounded to a pixel, halves up. More than 20 is full, and the number says how much |
| Cuts and ticks | at 2, 4, 6, 8, 12 and 16 dB: x 770, 810, 850, 890, 910, 930; ticks 1 x 4 at y 112 | Cut black through the bar; DIM under it |
| Peak line | 3 px, at the held value | WHITE |
| Scale | y 119 | 2x, DIM: `0` at x 730, `4` and `8` centered on their ticks, `20` with its right edge at 949 |

- **It fills to the right as more is taken off**, as the needle of a bus compressor does. The Mix page's meters stand and are green, and this one lies and is amber, so it isn't taken for a level.
- **26 px high, two columns wide, one number at 3x**: at arm's length one reads whether it moves and about how far. 1 to 4 dB, where glue is, has the first 80 px, a third of the bar; the last 12 dB, which are too much for glue, only 60.
- **The number holds**, or it couldn't be read. The bar moves.
- **At most 10 times a second**, and only if a pixel changed, as all meters. The engine keeps the largest value between two readings, so a short dip isn't missed.
- **The firmware's own number has to be converted.** `gainReduction` is nepers times 16, 0 to 127. Its comment takes a neper for 4 dB, but the gain is `exp()` of it, so it is 8.69 dB: **dB = value x 0.543**. Read as the comment says, the page would show less than half.
- With BLEND under 100 % it is what the compressed part loses, not the whole mix.

### On the HDMI screen

![HDMI](push-song-compressor/hdmi.png)

There is room for a small cell at the bottom of the left margin, which no picture of the Mix screen uses: `COMP` at 8, 996 and under it, right-aligned to x 100, at y 1032, the same held number, `-3`. Scale 4, that screen's smallest, DIM and TEXT. **Only while the compressor is on.** It is beside the
last row of strips in every layout ([hdmi-32](push-song-compressor/hdmi-32.png)). No bar: 92 px are too few for one that says more than the number. Under the menu panel, a popup or the start screen it goes the way the strips do.

## 6. Recording, steps, Delete, undo

**None of the six can be automated**: in the firmware they are values of the song, not params. (There is a param called compressor threshold. It is a sound's, and the song's compressor doesn't read it.) So they are what the settings' pages call settings:

| | |
|---|---|
| Record on | `NO AUTO`, AMBER, before the song's name; a turn works and isn't recorded ([record-on](push-song-compressor/record-on.png)) |
| A step held | `NOT PER STEP`, the six dim, and they turn nothing. The meter goes on ([step-held](push-song-compressor/step-held.png)) |
| Changed | Solid with the mark; an outline is **the value the song was loaded with**, or a new song's own ([turned](push-song-compressor/turned.png)) |
| Delete held, and a touch | Back to that value, one undo step; `TOUCH: RESET` ([delete-held](push-song-compressor/delete-held.png)). Delete is lit for it only on COMP |
| Undo | From the first day, a step for each touch |
| After the song is loaded again | No marks: what was saved is what was loaded |
| Unsaved work | A turn is work, and the question before a load comes |

Where several notices want the place, the order is that of the settings' pages: Delete, Mute or Solo, a step, Record. There is no `THIS CLIP` or `ALL CLIPS`: it is the song.

## 7. KNOBS

![KNOBS](push-song-compressor/knobs.png)

What Device shows in song view today, unchanged but for the top strip: encoders 1 and 2 are the Deluge's gold knobs on the song, 7 and 8 its X and Y knobs. It stays because without it the song's other params and the two scroll knobs would be gone from this
page. Its params record automation in the Arranger, as today. In a clip's view the gold knobs are the clip's, so the song has no KNOBS there ([clip-view](push-song-compressor/clip-view.png)).

## 8. Further pages, later

What else the song has, as pages of the same kind on the first buttons. A sketch, to see that COMP is the right first piece; each needs its own look.

| Page | Encoders 1 to 8 | Can be automated (Arranger) |
|---|---|---|
| **COMP** | This design | No |
| **FILTER** | LPF: frequency, resonance, morph, mode; HPF: frequency, resonance, morph, mode | All but the two modes |
| **SPACE** | Delay: rate, amount, ping-pong, analog; reverb: amount, room size, damping, width | Delay rate and amount, reverb amount |
| **MASTER** | Level, pan, stereo width, bass, treble; Master glue and Master limiter as switches of two positions | Level, pan, bass, treble |

- With these KNOBS goes, since every param has a place, and the names have to move for four keys as they do for RXL.
- Master glue and the limiter belong to every song, so MASTER must say it at a turn, as `ALL CLIPS` does: `ALL SONGS`.
- Mod FX, distortion and stutter are left for the Performance view and the menus.

## 9. For the builder

**The engine publishes**, in the snapshot, beside `engine_status::Device`:

| | |
|---|---|
| The six controls | As `DeviceControl`: name, text, value, the loaded value, idle and why (`NO THRESH`, `NO BLEND`), set or unset. The page keeps no formula of its own |
| Off, and why | Empty when on. For the meter and the HDMI cell |
| Gain reduction | In tenths of a dB, converted as in section 5: the largest since the last publishing. The firmware's byte is of the last render only, so something has to read it more often than 10 times a second; the shortest release is 50 ms, so every 10 ms is enough. The 1.5 s hold is the display's |
| Master glue on | `RuntimeFeatureSettingType::MasterGlue` |
| Whose the gold knobs are | There: `Device::whose`, for KNOBS |
| Record on, a step held | There |

**The engine keeps** a copy of the six as the song was loaded or made, in memory.

**Commands**

| | |
|---|---|
| Turn a song's control: which, and steps | At the page's speed. Refused while it is idle, or a step is held, or for another song than the one it was meant for. RATIO ends at 127 of 128, the others at 128, and THRESH and BLEND reach their ends exactly |
| Put one back | The loaded value |

Both make undo steps as a hosted synth's settings do (`TurnHosted` with a page, `ResetHosted`), one for each touch (`NewEdit`), and are unsaved work.

**The surface** keeps which state is shown, and whether the song was asked for by its key.

**Tests**: a turn is heard with Affect Entire off and with a clip open; undo and Delete, playing and stopped; the six come back after a save and a load; both THRESH and BLEND at 0 can be turned up again; RATIO's end is finite; the reduction in dB against a known signal; SONG from a drum's SHAPE page and back;
a song loaded while the page is up.

**Manual**: this page, the BPM gone from the Device page, and a section on where the deeper things are, which the ticket asks for.

**What the build settled.** All cases are compared pixel for pixel with the pages' own drawing (`push_song_compressor_reference.py` writes the references).

- **RATIO at its very end**, where only a gold knob of the Deluge gets it, says `INF:1`. Turned down here it comes to 127 and below; turned up it stays.
- **SC HPF and BLEND say at least `1`** while they aren't at 0, as THRESH does, so `0 %` is only said when the compressor is off by it.
- **A song may have values between two of the 128 positions.** Such a one stays to the bit until its knob is turned, and Delete, or a turn back to its position, brings exactly that value again.
- **The reduction told is the most of the last tenth of a second and of the one before it**, not since the last publishing: a turn publishes the state at once, and whoever reads it ten times a second would miss what was told between.
- **A key below that brings back the sound** does so where the song was asked for. Where it shows by itself, the track chosen decides, as section 2's table has it.
- The Device page's own pictures of song view are gone: they are KNOBS now. All its other pictures have the key in the BPM's place.

## 10. Cases

| Case | Picture |
|---|---|
| A new song; at work; five turned, encoder 1 touched | [off](push-song-compressor/off.png), [comp](push-song-compressor/comp.png), [turned](push-song-compressor/turned.png) |
| A lot of reduction; none now; off by BLEND | [heavy](push-song-compressor/heavy.png), [none-now](push-song-compressor/none-now.png), [blend-0](push-song-compressor/blend-0.png) |
| Master glue on too | [glue-on](push-song-compressor/glue-on.png) |
| Record on; a step, Delete, Mute held | [record-on](push-song-compressor/record-on.png), [step-held](push-song-compressor/step-held.png), [delete-held](push-song-compressor/delete-held.png), [mute-held](push-song-compressor/mute-held.png) |
| A readout that isn't quiet; a popup, which hides the values | [alarm](push-song-compressor/alarm.png), [popup](push-song-compressor/popup.png) |
| From a clip's view | [clip-view](push-song-compressor/clip-view.png) |
| KNOBS | [knobs](push-song-compressor/knobs.png) |
| The key on a sound's page and on a drum's | [sound-with-song-key](push-song-compressor/sound-with-song-key.png), [drum-with-song-key](push-song-compressor/drum-with-song-key.png) |
| HDMI, 8 and 32 tracks | [hdmi](push-song-compressor/hdmi.png), [hdmi-32](push-song-compressor/hdmi-32.png) |

The OLED dock covers columns 4 and 5, as on the Device page. No question is open.
