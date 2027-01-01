# The export page on the Push

Tickets sr4tcj1p and 6fqh5r4o, 2026-12-31. Built so far: the page's display and its keys (`push_export_page.h`) and the job behind it (`export_job.h`).
The HDMI block is drawn, but nothing sets it. Nothing opens the page yet, and nobody has tried it on a Push.

**Its job:** export the loaded song from the instrument. Say beforehand what is exported, how much room and time it takes, and that
the song stops. Show honestly how far it is. At the end, say where the folder is and what isn't right in it.

![Ready](push-export-page/2x/02-ready.png)

`push_export.py` draws every picture and holds every place, word and rounding rule as code; `push_export_test.py` checks them. All pictures:
`push-export-page/contact-sheet-2x.png`; single ones in `2x/` and `hdmi/` beside it. Font, colors, key shapes and choice of words are
those of the pages there are (`docs/ux/push-mix-page.md`, `push-device-page.md`, and the load question in `push-everyday.md`, section 5). No new color, scale or glyph.

Pictures added after the finish gate: the shared folder can't be written ([39](push-export-page/2x/39-in-the-way-shared-folder.png)), a song loads ([40](push-export-page/2x/40-in-the-way-loading.png)),
clips only in the arrangement: ready ([41](push-export-page/2x/41-only-the-arrangement.png)), no room ([42](push-export-page/2x/42-only-the-arrangement-no-room.png)), working ([43](push-export-page/2x/43-working-only-the-arrangement.png)) and done ([44](push-export-page/2x/44-done-only-the-arrangement.png)),
the tails die away ([45](push-export-page/2x/45-working-ending.png)), nothing has moved for 30 s ([46](push-export-page/2x/46-working-still-at-it.png)), and no room left with TRACKS at `NONE` ([47](push-export-page/2x/47-failed-full-loops-only.png)).

## 1. The way in

| Way | Presses until it runs |
|---|---|
| **Device, then `EXPORT`**, a new key over **upper button 8** on the song's page ([01](push-export-page/2x/01-way-in-song-page.png)), then `EXPORT` on the page | 3 from song view. One more, `SONG`, if the selected track has a hosted synth and the page shows its sound |
| **Hold New, press Record**, in any view, then `EXPORT` | 2 |

- **`EXPORT` is on the song's COMP and KNOBS.** Not on HAZE's page: upper 8 is `DRUMS` there with a kit, and a key mustn't change its meaning with the track; `SONG` there leads to COMP. Same key as `SONG` beside it: x 842, y 0, 116 x 20, DIM frame, WHITE text. Upper 8 is dark on both today, so nothing moves; its light is 123.
  It isn't on a sound's page: a kit has its next eight drums there. While Master is touched, the song's volume box covers the key for its 1.5 s, as it
  covers the BPM on the Mix page; the button works on.
- **New and Record:** the host takes the press of Record while New is held and the page opens at once. Neither the press nor the release of Record reaches the engine, so
  the firmware's own export doesn't start. **New's release needs care:** within half a second of its press the firmware takes it for a tap and opens the save
  screen (`view.cpp`, `kShortPressTime`), so hand the release to the engine no earlier than 0.6 s after the press. It holds in song view, the arranger, a clip and Note view; with a menu or a
  browser open, New and Record do what they do today. With Shift or Setup held too, as today.
- **The firmware's own export stays in its menu** (Export Audio), untouched. If that one runs, this page says that another export is running.
- The page opens over any other. Closing goes back to where one was, as HAZE's page does.

## 2. Ready

One page that asks everything at once. There is no second question.

### Places

All text is the host's 5 x 7 font. 2x is 14 px high and 12 px a character, 3x is 21 and 18.

| What | x | y | Room | Scale, color | Longest |
|---|---|---|---|---|---|
| Title | centered on 960 | 4 | 202 to 757 | 3x WHITE | `EXPORT ` and 24 characters of the name (`shortened()`: a number at its end stays). An unnamed song: `EXPORT THIS SONG` |
| Time | right edge 950 | 7 | 180 | 2x TEXT | `TAKES 600 MIN` |
| Cell 1, TRACKS, encoder 1 | 10 | see below | 220 | | |
| Cell 2, LOOPS, no encoder | 250 | | 220 | | |
| Cell 3, ROOM, no encoder | 490 | | 220 | | |
| Cell 4, SYNTHS, encoder 7 (later) | 730 | | 220 | | |
| A cell's name | cell | 34 | 220 | 2x; WHITE if an encoder turns it, else DIM. Touched: BLACK on a WHITE box from x-8, y 30, 21 high | `TRACKS` |
| Its value | cell | 56 | 220 | 3x WHITE | `ARRANGEMENT`, `9.9-19.8 GB` |
| The line under it | cell | 84 | 220 | 2x TEXT | 18 characters |
| Its choices | cell | 103 | 200 x 8 | One box for each choice, 4 px apart: the one that is on filled TEXT, the others a DIM frame | 3 boxes |
| What a key does | centered over the key | 121 | 236 | 2x | `INTO SHARED FOLDER` |
| Notice | centered in 242 to 717 | 121 | 476 | 2x | 39 characters |
| Keys | 2, 362, 722 | 140 | 236 x 20 | The one Master would press: WHITE fill, BLACK text. Others: DIM frame, WHITE text | `STOP AND EXPORT` |

### What the cells say

| Cell | Value | Line |
|---|---|---|
| **TRACKS:** the full-length files | `ARRANGEMENT` | `32 BARS, 1:04`: from the arrangement's start to the end of its last clip. Bars alone if both are over 18 characters |
| | `SONG VIEW` | `CLIPS ON, 16 BARS`: the clips that are on, until they meet, 64 bars at most |
| | `NONE` | `LOOPS ONLY`: no full-length files. `NO CLIP IS ON`, without boxes, if there is no arrangement and no clip is on ([36](push-export-page/2x/36-no-clip-is-on.png)) |
| **LOOPS** | `24 CLIPS` | `ALL OF SONG VIEW`: the clips with a sound, on or off. It is the same whatever TRACKS says. A kit's clip gives a loop for each drum, so the done page can count more |
| | `NONE` | `NOT IN SONG VIEW`: the song has clips only in the arrangement. TRACKS then has no `NONE`, there is no `LOOPS ONLY` key, and the step `LOOPS` says `LEFT OUT` |
| **ROOM** | `202-403 MB` | `OF 512 MB FREE` |
| **SYNTHS** (later) | `NOTES` | `5 OF 8 BY PLUGIN`: so many of the song's tracks go as notes with the plugin, the rest as audio |
| | `ALL AUDIO` | `NO PLUGIN NEEDED` |

- **So it is plain which is exported:** the full-length files are of what TRACKS says, the arrangement or the song view, with its bars; the loops, and the set made of them, are always all of the song view.
- **TRACKS starts at `ARRANGEMENT` if the song has one,** else `SONG VIEW`, each time the page opens: what the command does. A song without an arrangement has two choices
  ([04](push-export-page/2x/04-ready-no-arrangement.png)). With no arrangement and no clip on, there is only `NONE`, the line says `NO CLIP IS ON`, and there are no choice boxes. A bar count that isn't whole has its decimals: `63.5 BARS`.
- **ROOM** is a range, since nobody knows beforehand which files come out in mono: every file in one channel, to every file in two. Rounded up. From 1000 MB on, in GB with one decimal, for both ends.
  `FREE` is what is free **less the 200 MB that always stay free** and less the room for the exporter's copy of the card, which is on that disk while it works, rounded down and never under 0; so it is less than a computer shows for the disk.
- **Time:** `TAKES 2 MIN`, whole minutes, rounded up. Reckon with 25 s for each minute that is rendered, tails and the loops' rounds counted, and 10 s for copying the card, until the board has been measured. No time is shown while the export can't start.
- **SYNTHS isn't there until the plugin's notes are built:** no cell, no empty frame; encoder 7 does nothing. ([30](push-export-page/2x/30-later-notes.png), [31](push-export-page/2x/31-later-all-audio.png).) Its choice is kept from song to song; it starts at `NOTES`. If none of the song's tracks can go as notes, it says `ALL AUDIO`, `NO PLUGIN NEEDED`, without boxes.
  ROOM and time go by both choices.

### The keys

| Lower buttons | Key | When | Press |
|---|---|---|---|
| 1, 2 | `EXPORT`, over it `INTO SHARED FOLDER` | The song is stopped | Starts |
| 1, 2 | **`STOP AND EXPORT`, over it `STOPS THE SONG` in AMBER** ([06](push-export-page/2x/06-stops-the-song.png)) | The song plays | Stops the song as Play does, then starts |
| 4, 5 | `LOOPS ONLY`, over it `45-90 MB: FITS` | No room, but there is without the full-length files | Sets TRACKS to `NONE`. It doesn't start |
| 7, 8 | `CLOSE` | Always | Closes; nothing has changed |

**A press of Master by habit never stops the music.** It is on `EXPORT` only if the song is stopped and there is no notice, or only `IT MAY NOT FIT`; in every other case on `CLOSE`.
That is settled when the page opens, and once more when the room is first known. After that it stays where the player put it, and moves by itself only to `CLOSE`: when the song starts, a notice comes, or its key goes.
It never moves to `EXPORT` by itself then, so a song that stops doesn't put a start under the hand.

### In the way

A reason in the place between the keys, AMBER unless the table says otherwise. Where it refuses there is **no** export key: a key that is there works.
The first that is true, from the top:

| Words | |
|---|---|
| `STOP RECORDING FIRST` | refuses: Record is on, or a clip is being recorded. **Record works here for as long as this stands,** and is lit as ever ([11](push-export-page/2x/11-in-the-way-recording.png)) |
| `STOP THE WAV TAKE FIRST: SETUP + RECORD` | refuses: a WAV take runs. Setup + Record works on this page |
| `ANOTHER EXPORT IS RUNNING. WAIT FOR IT` | refuses: one from a computer, or the firmware's own ([12](push-export-page/2x/12-in-the-way-other-export.png)). Both exports stay whole |
| `THE SHARED FOLDER CAN'T BE WRITTEN` | refuses: found as the page opens, or while it is open. ROOM says `--` and `NOT KNOWN`, DIM. Looked at again each 5 s |
| `WAIT UNTIL THE SONG IS LOADED` | refuses: a song loads, or waits for the loop's end |
| `DELETE OLD EXPORTS ON A COMPUTER` | refuses: no room, not even for loops only. TEXT; over the empty key place `NO ROOM FOR IT` in RED ([10](push-export-page/2x/10-no-room-at-all.png)) |
| `IT MAY NOT FIT. IF NOT, NOTHING IS KEPT` | ready: there is room for the lower figure, not for the higher ([08](push-export-page/2x/08-may-not-fit.png)) |
| `CANCELED. NOTHING WAS KEPT` | ready: TEXT, after a cancel ([19](push-export-page/2x/19-canceled.png)) |
| `THE LAST EXPORT WAS CUT OFF AND CLEARED` | ready: TEXT, once after a power cut ([29](push-export-page/2x/29-power-cut-notice.png)) |

- The last three take the place of `INTO SHARED FOLDER` as well, so that two sentences don't run together. `STOPS THE SONG` stays.
- `CANCELED` and `CUT OFF` go when TRACKS is turned or the page closes.
- **No room** ([09](push-export-page/2x/09-no-room.png)): the lower figure is over what is free. ROOM's value is BLACK on a RED box, `NO ROOM FOR IT` in RED stands where the export key was, and `LOOPS ONLY` is offered if that fits.
- **While the room is worked out** ([07](push-export-page/2x/07-working-out-the-room.png)): `--` and `WORKING IT OUT`, DIM, and no export key. After a turn of TRACKS too, unless all three were reckoned at once, which is better.
- **Nothing to export** ([13](push-export-page/2x/13-nothing-to-export.png)): no clip and no arrangement with a sound of its own. Only `CLOSE`. With no song: `NOTHING TO EXPORT` and `NO SONG IS LOADED`.

### Its controls and lights

122 is bright and 123 dim, as in the load question.

| Control | What it does | Light |
|---|---|---|
| Encoder 1, encoder 7 (later) | Turns the choice, a step at a time as a choice on the Device page; it stops at the ends. Touched, its name is boxed | |
| Encoders 2 to 6, 8 | Nothing | |
| Lower buttons | The keys, two each | The chosen key's pair 122, the others' 123; 3, 6 and places without a key dark |
| Master, turned | Moves between the keys that are there; stops at the ends. As in the load question, not until the finger lifts or rests for 0.3 s after the page opened | |
| Master, pressed | Presses the filled key | |
| Play | As ever: the song can be stopped or started here, and the first key changes with it | As ever |
| Undo | `CLOSE`, and nothing else | Dim |
| Record, while recording is on | As ever: it ends the recording. Once that is off it does nothing | As ever, then dark |
| Setup, with Record or Browse | As ever | As ever |
| Session, Clip, Note, Mix, Device | Close the page and do what they do | Dim |
| New, Record alone, Browse, upper buttons, pads, everything else | Nothing. **The pads don't play** | Dark |

- **Keys and Master's press are ignored for 0.4 s** after the page opens and whenever what a key says changes under the hand: the song stops by itself, the room is known, an export ends.
- **A press means what the display said.** The command carries whether the key said `STOP AND`. If the song has begun meanwhile, by MIDI clock say, nothing starts and the page shows the new words.

## 3. Working

![Working](push-export-page/2x/15-working-tracks.png)

| What | Place | Rule |
|---|---|---|
| Title | centered, y 4 | 3x WHITE: `EXPORTING NIGHT BUS` |
| Percent | right edge 950, y 4 | 3x WHITE, rounded down. **99 % at most:** the folder isn't there before the done page is |
| Bar | 10, 34, 940 x 14 | TROUGH in a DIM frame; inside it, from 12, 36, up to 936 x 10 WHITE, to 99 % as well |
| Four steps | cells' x; name y 62, line y 84 | 2x. The one under way: BLACK on a WHITE box (x-8, y 58, 21 high), its line WHITE. Before: DIM, `DONE`. To come: DIM, no line. Not wanted: DIM, `LEFT OUT` |
| Time left | 10, 121 | 2x TEXT: `ABOUT 2 MIN LEFT`, `UNDER 1 MIN LEFT`. Nothing until it can be told |
| What works | 10, 143 | 2x DIM: `THE SONG IS STOPPED. ONLY CANCEL WORKS NOW` |
| Key 3 | 722, 140 | `CANCEL`, never filled: Master doesn't press it. Over it `KEEPS NOTHING`, TEXT |

| Step | Line | What is being made |
|---|---|---|
| `SONG` | `COPYING` | The song as it is now is written aside, and the card's image is copied |
| `TRACKS` | `BAR 23 OF 32`, then `ENDING` | All full-length files at once, so a bar and not a track is what can truthfully be named. `ENDING` while the tails die away. `LEFT OUT` with TRACKS at `NONE` |
| `LOOPS` | `SECTION 3 OF 4` | The loops, a section at a time |
| `SET` | `WRITING` | The set, the lists, and everything onto the disk |

- **The percentage is sound that is rendered out of all that will be,** in frames: the full-length pass with its 60 s of tail at most, and each section with all its rounds. `SONG` counts as 0. If a tail ends early the bar jumps forward. It never goes back:
  if a section turns out longer than reckoned, it stands until the count has caught up.
- **Time left** is the frames still to do, by the speed of this export so far: from 5 s into the rendering on, renewed once a second, and never a larger number of minutes than before unless it stays larger for 10 s.
- **If nothing has moved for 30 s** the line of the step says `STILL AT IT`; after 5 minutes it has failed (`THE EXPORT ENDED BY ITSELF`) and the process is ended.

| Control | While it works | Light |
|---|---|---|
| Lower 7, 8 | `CANCEL`, at once | 123 |
| Everything else: Play, Undo, Master, Session, New with Record, pads | Nothing | Dark, pads too: what is dark does nothing |

- **The Push is held on purpose.** The song has to stay stopped, and an instrument whose pads half work is worse than one that says it waits. MIDI Start is ignored; keys on a MIDI keyboard play as ever.
- **Undo doesn't cancel.** It is the most pressed button there is, and minutes of work hang on it here.
- **Canceling** ([18](push-export-page/2x/18-canceling.png)): `CANCELING NIGHT BUS`, bar DIM, no percent, no key, until the folder is gone; then the ready page with its notice. Up to a second, usually.
- A Push that is unplugged doesn't stop it. Plugged in again, it shows the page as it is by then.
- **A second export** can't be started from here while one runs, as the page is in the way. Each export has a folder of its own, by date and time; none is ever written into or replaced.

## 4. The end

Song, view, mutes, solos, position and unsaved work are as before. **The song stays stopped.** The page stays until it is closed: nobody has to be looking when it ends.

### Done

![Done](push-export-page/2x/20-done.png)

3x WHITE centered, y 4: `NIGHT BUS IS EXPORTED`. 2x TEXT, y 36: `ON YOUR COMPUTER, IN THE SHARED FOLDER UNDER EXPORTS:`. 3x WHITE, y 57: the folder's name; the song's part is cut to 36 characters, date and time stay. 2x TEXT, y 88:
`16 TRACK FILES, 30 LOOPS, 214 MB, AND THE SET NIGHT BUS.ALS`: files in the folder and in `Clips`, counted as they are, and what they take; a part with 0 is left out, and so is the set if none was made. Key 3: `CLOSE`, filled.

### Done, but something isn't right

![Check](push-export-page/2x/21-done-check.png)

3x AMBER, y 4: `EXPORTED, BUT CHECK 5 THINGS` (`1 THING`). 2x TEXT, y 33: `EXPORTS/` and the folder. Then three lines, y 56, 76 and 96, 2x: the kind at x 10 in AMBER, at x 118 what and why in WHITE,
69 characters together; the name is cut, never the reason. Names are without folder and ending.

| Kind, in this order | After the name | From |
|---|---|---|
| `MISSING` | `COULDN'T BE WRITTEN` | A track's or loop's file that failed |
| `SILENT` | `ISN'T ON THE CARD, OR CAN'T BE PLAYED` | A sample |
| `CLIPPED` | `TOO LOUD. TURN IT DOWN AND EXPORT AGAIN` | A file |
| `CUT OFF` | `STILL SOUNDS AFTER A MINUTE` | A track |

- **If the lists or the set couldn't be written,** the finished WAVs are kept, in a folder whose name ends in `INCOMPLETE`: `MISSING` says what isn't there, and the line about REPORT.TXT is left out.
- With more than three: `1-3 OF 5. TURN MASTER FOR MORE` (10, 121, TEXT). Master moves the list by a line and stops at its ends; pressed, it closes.
- 10, 143, DIM: `THE FOLDER'S REPORT.TXT HAS IT ALL`. What a loop can't hold (chance, fills, free LFOs) is only there: it is how the song is, and nothing to put right.
- **The report must begin with the same list,** under the title `CHECK THESE`, so that it is found on the computer later.

### Failed

![Failed](push-export-page/2x/23-failed-full.png)

`EXPORT FAILED` 3x BLACK on RED (y 4; box y 0, 29 high). What, 3x WHITE, y 42. What to do, 2x TEXT, y 74. `NOTHING WAS KEPT. YOUR SONG IS AS IT WAS`, 2x DIM, y 95. Keys: 1 `BACK TO EXPORT` (the ready page, reckoned anew), 3 `CLOSE`, filled.

| When | What | What to do |
|---|---|---|
| The 200 MB would be touched | `THERE IS NO ROOM LEFT` | `DELETE OLD EXPORTS ON A COMPUTER, OR TURN TRACKS TO NONE`. If TRACKS was `NONE`, or there are no loops: `DELETE OLD EXPORTS ON A COMPUTER` |
| The card's image can't be read, or the song in it | `THE CARD CAN'T BE READ` | `SAVE YOUR SONG, THEN TRY AGAIN` |
| The shared folder isn't there, or can't be written, while it exports (before that it is a refusal, section 2) | `THE SHARED FOLDER CAN'T BE WRITTEN` | `TRY AGAIN. IF IT FAILS AGAIN, SAVE YOUR SONG AND RESTART DELUQ` |
| No memory for the copy or a second engine | `THERE ISN'T ENOUGH MEMORY` | `SAVE YOUR SONG AND RESTART DELUQ, THEN TRY AGAIN` |
| Anything else: a crash, no sign of life | `THE EXPORT ENDED BY ITSELF` | `TRY AGAIN` |

A single file that fails while there is room doesn't fail the export: it is `MISSING` above. If all files failed, it is the shared folder.

### Lights and buttons at the end

Lower 7 and 8: 122. Lower 1 and 2 on the failed page: 123. Session, Clip, Note, Mix, Device and Undo: dim, and close the page as on the ready page; Play works, and closes the page too. All others dark, and the pads. The 0.4 s of section 2 count here too, so a press on `CANCEL` that comes too late doesn't close the page unread.

### After a power cut

- The half-made folder has a hidden name until it is whole. **As the engine starts, clear what is left,** from an ordinary thread, not only at the next export as the command does today; a folder that a running export has locked stays.
- If there was something to clear, the Push says so once, when the start screen is gone: the banner `THE LAST EXPORT WAS CUT OFF AND CLEARED`, the export page's own words, true after a crash as well ([28](push-export-page/2x/28-power-cut-banner.png)), for as long as `WAV SAVED`. The export page has it as a notice the first time it opens after that.
- The same after a crash, or a stop of the engine service while it worked: the export is canceled first, and the hidden folder removed if there is time.

## 5. The HDMI screen

One line and a bar, in the place of the mode and SELECTED lines, where a WAV take's lines go (x 16 to 611, y 62 to 158; `master-record.md`, section 5). A take and an export can't run together; an export goes before `HAZE FROZEN`. Nothing else on the screen changes.

![HDMI](push-export-page/hdmi/working.png)

| State | Line (x 24, y 67, 6x) | Under it |
|---|---|---|
| Ready, and canceled | The mode and SELECTED, as ever | |
| Working, and canceling until the folder is gone | `EXPORT` WHITE, and `31 %` WHITE, right edge 604; 99 % at most, the bar too | Bar: 24, 122, 580 x 28, TROUGH in a DIM frame; inside it 28, 126, up to 572 x 20, WHITE |
| Done | `EXPORT DONE` WHITE | |
| Done, something to check | `EXPORT: CHECK 5`, BLACK on AMBER (box 16, 64, 588 x 50); 99 at most | |
| Failed | `EXPORT FAILED`, BLACK on RED, same box | |

The last three stay as long as the Push's page does. The export page isn't a menu, so its picture isn't mirrored on the 1920 x 1080 screen. A monitor of another size mirrors the Push as ever.

## 6. What the page needs

| Value | There today |
|---|---|
| Song's name, playing, recording, WAV take, load under way | Yes |
| Is there an arrangement; its bars and seconds; bars of the clips that are on; clips with a sound; sections | The bounce works these out after loading. Needed before, from the live song, without rendering |
| Number of files and their minutes, for each of the three choices, so ROOM at both ends and the time | No |
| Free room on the shared folder's disk, less 200 MB | No. Read it from an ordinary thread, on opening and each 5 s |
| A choice of arrangement, song view or none | **No.** The command takes the arrangement if there is one, and always makes the full-length files |
| The song as it is now, unsaved work and unsaved recordings with it, written aside without marking it saved | No (study, section 6) |
| Progress: step, bar or section, frames done and in all | **No.** The bounce prints only at its end |
| Cancel, and a sign that the folder is gone | The hidden folder is removed when the bounce ends without publishing; being asked to end isn't there |
| Stop before the 200 MB are touched, keeping nothing | No: today a full disk makes files `MISSING` |
| Result: folder, files, size, and a list of kind and name; why it failed as one of five | In `Result` and the printed lines, as text; needed as fields |
| Another export is running | The lock on its hidden folder |
| Something was cleared at the start | No |
| Tracks that go as notes, of all | Later, by the rule in 97qr2sfg |

Commands: open, choose, start (with what the key said), cancel, close. State for the Push as a snapshot like the load question's (`load_question_state.h`); for HDMI: kind, percent, number of things, in the shared mirror (a new version of it).
Nothing of this on the audio threads.

## 7. Left out, on purpose

- **A second question before the song stops.** The key says it, and Master isn't on it.
- **Format, tail, single tracks or sections:** each has one good answer. The command has them for who needs more.
- **Deleting old exports from the Push:** a computer shows what they are.
- **Playing on while it exports:** to come once the board has shown that it can (do48d05c). Then `STOP AND` and its line go, and nothing else.
- **The name of another maker's program** on a screen. The manual says what opens the `.ALS`.
- **Opening the page from a sound's page,** or a hint while New is held: later, if the way in turns out hard to find.

## 8. Tests for the builder

Pixel tests against these pictures, as for the load question (CRC of every 8 rows). Then: every row of section 2's refusals has no export key and starts nothing; a start with the wrong words starts nothing; New's release after New and Record never opens the save screen, however short;
Undo, Master and Play do nothing while it works; a cancel leaves no folder; percent never falls and is 100 nowhere; a full disk keeps nothing and leaves 200 MB; a power cut at each write, then a start, leaves no hidden folder and earlier exports whole.
The manual changes with it: the way in, this page, the HDMI line, `EXPORTS`.

## 9. Open for Eric, with what is drawn

1. **The song view or the arrangement as the first choice?** Drawn: the arrangement if there is one, wherever the page is opened from.
2. **Is one page enough of a question while the song plays?** Drawn: yes, with Master on `CLOSE`.
3. **May the Push be held while it works?** Drawn: yes, all but `CANCEL`.
4. **Notes or all audio as the first choice,** once the plugin is there? Drawn: notes.

## 10. Changed at the finish gate, 2026-12-31

The pictures and `push_export.py` have followed since. P: pictures were changed or added.

1. P. Time: `TAKES 1 MIN`, not `ABOUT 1 MIN`, which reads as the song's length beside `1:04`. `ABOUT 2 MIN LEFT` while it works stays.
2. P. ROOM's line: `OF 512 MB FREE`, not `512 MB TO SPARE`, which reads as what is left afterwards.
3. P. The banner after a start: `THE LAST EXPORT WAS CUT OFF AND CLEARED`. `POWER CUT` was untrue after a crash.
4. P. A shared folder that can't be written as the page opens is a refusal on the ready page. It was `EXPORT FAILED` with a key back to the same page, before anything was exported.
5. P. New: LOOPS `NONE`, `NOT IN SONG VIEW`, for a song with clips only in the arrangement; the set is then left out of the done page's words.
6. Record works while `STOP RECORDING FIRST` stands. It was dead and dark on the page that asks for it.
7. Where Master stands: `IT MAY NOT FIT` leaves it on `EXPORT`, as pictured; when it moves by itself, and that it then never moves to `EXPORT`.
8. How long the notices `CANCELED` and `CUT OFF` stay.
9. P. Failed for room with TRACKS at `NONE`: no advice to turn it to `NONE`.
10. `NO CLIP IS ON` is in the table; why the done page can count more loops than clips; HDMI while canceling, and its 99 %.
