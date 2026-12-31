# Disk low: the room left for WAV takes

Ticket xxn435sc, for its builder. 2026-12-31. Built, but for the export page's part (the word waits for that page, and an export's end asks for a new reading: both once the page is there). Nobody has seen it on a Push. It adds to `master-record.md` ("the take": one recording of the master as WAV).

**Its job:** a player knows before and during a take that the disk will run out, and when, without anything being hidden and without being told twice.

![During a take](disk-low/2x/08-low-during.png)

`disk_low.py` draws every picture and holds the numbers and words as code; `disk_low_test.py` checks them. All Push pictures: `disk-low/contact-sheet-2x.png`, single ones in `disk-low/1x/` (real size) and `disk-low/2x/`.
HDMI: `disk-low/hdmi/` (1920 x 1080) and `disk-low/hdmi-headers.png` (the part that changes, in every state). No new color, scale or glyph. If a picture and this text disagree, the text is right.

## 1. The idea

- **It lives where the take lives:** the tag at the Push's top left, x 0 to 151, y 0 to 19, and the HDMI header's left block. Nothing else on either screen changes.
- **A word once, four seconds:** `DISK LOW`. Then a quiet mark.
- **The quiet mark during a take is the time itself:** the tag counts down, `LEFT 9:41`, instead of up. That is the number the player needs from then on. The HDMI screen has both.
- **No banner comes by itself.** The banner (y 44 to 71) covers the peaks, so it shows only right after the player pressed Setup and Record.

## 2. Numbers

| What | Value | Why |
|---|---|---|
| A second of WAV | 264,600 bytes | 44.1 kHz, 24 bits, stereo |
| **Kept free always** | 32,000,000 bytes | A take stops before it, so that the file can be finished and the songs, settings and logs on the same disk can still be written |
| `left` | (free - 32,000,000) / 264,600, whole seconds, never under 0 | What every number on the screens comes from |
| **low** | `left` is 600 s or less (190.8 MB free) | The ticket's ten minutes |
| **full** | `left` is under 10 s | |
| **room again** | `left` is 720 s or more | Two minutes of slack, so that it doesn't come and go |
| last minute | `left` is under 60 s, in a take | |

- **Free** is `f_bavail * f_frsize` from `statvfs()` on the folder the takes go to (`Recorder::folder()`), or its nearest parent that exists. **Never assume a partition:** the ticket says once 757 MB and once 16 GB, for two different ones.
- **An export never makes the disk low:** it always leaves 200 MB, and low begins at 190.8. It can bring the disk near it.
- If the free room can't be read, there is no warning, and takes start as today. One line in the log.

**Reading it.** An ordinary thread of the host, never an audio thread and never the Push's: every 5 s; at once after a take ends and after an export ends. At a press of Setup and Record the last reading is used: nothing waits.
**In a take**, between readings, `left` goes down with the frames written (`status().frames`). A new reading may lower it at once; it raises it only if it is 60 s or more higher (somebody deleted files). So the time never jitters upward.

## 3. The states

| State | Push | HDMI | How long |
|---|---|---|---|
| **1. Gets low, no take** | Word: `DISK LOW`, BLACK on AMBER ([Mix](disk-low/2x/02-idle-word-mix.png), [OLED view](disk-low/2x/01-idle-word-oled.png)) | `DISK LOW: 9 MIN OF WAV`, BLACK on AMBER ([picture](disk-low/hdmi/01-idle-word.png)) | 4 s |
| after it | Nothing at all ([picture](disk-low/2x/03-idle-after-mix.png)) | The same words, AMBER on black ([picture](disk-low/hdmi/02-idle-after.png)) | While low |
| **2. Setup held, no take** | `LEFT 9:12` in a DIM outline ([picture](disk-low/2x/04-setup-held-low.png)) | As before | While Setup is held; also with the word still showing |
| **3. A take starts while low** | Banner `WAV STARTED. DISK LOW: 8 MIN LEFT` in place of the file's name, and the countdown at once; no word ([picture](disk-low/2x/06-start-when-low.png)) | The countdown at once | Banner 3 s |
| **4. Gets low in a take** | Word: `DISK LOW`, BLACK on AMBER ([picture](disk-low/2x/07-low-during-word.png)) | `DISK LOW`, BLACK on AMBER ([picture](disk-low/hdmi/04-low-during-word.png)) | 4 s |
| after it | `LEFT 9:41` in a RED outline ([picture](disk-low/2x/08-low-during.png)) | `LEFT 9:41`, and `WAV 12:53` under it ([picture](disk-low/hdmi/05-low-during.png)) | To the end of the take |
| **5. Last minute** | `LEFT 0:42`, BLACK on AMBER ([picture](disk-low/2x/11-last-minute.png)) | The same ([picture](disk-low/hdmi/06-last-minute.png)) | From 0:59 on |
| **6. Full in a take** | `DISK FULL`, then `SAVED 22:34`, BLACK on RED. **No banner** ([one](disk-low/2x/13-full-during.png), [two](disk-low/2x/14-full-during-saved.png)) | `WAV DISK FULL`, BLACK on RED, and `WAV SAVED 22:34` ([picture](disk-low/hdmi/09-full-during.png)) | 5 s each; HDMI 10 s |
| **7. Setup held, full** | `DISK FULL`, BLACK on AMBER ([picture](disk-low/2x/05-setup-held-full.png)) | `DISK FULL: NO WAV`, AMBER on black, for as long as it is full ([picture](disk-low/hdmi/03-idle-full.png)) | While Setup is held |
| **8. Setup and Record when full** | `DISK FULL`, BLACK on RED, and the banner `DISK FULL: DELETE OLD WAV TAKES ON A COMPUTER` ([picture](disk-low/2x/16-full-before.png)) | `WAV DISK FULL`, BLACK on RED, and `NO WAV STARTED` ([picture](disk-low/hdmi/10-full-before.png)) | Tag and HDMI 5 s, banner 4 s |
| **9. Room again** | In a take the tag goes back to `WAV 22:34` ([picture](disk-low/2x/17-room-again.png)); else nothing | As without this ([picture](disk-low/hdmi/11-room-again.png)) | |

- **What is kept when it fills up:** the whole take up to that moment, finished and under its own name in `RECORDINGS`. The song plays on; the sound isn't touched.
- **Room again says nothing.** A word that goes away is enough.
- **`WAV SAVING`** and `WAV SAVED: <NAME>.WAV <time>` stay as they are, low or not.

### With a gap in the take

- **Push:** the tag stays filled AMBER, as `GAP` is today, but says `LEFT 4:12` ([picture](disk-low/2x/12-low-with-gap.png)): the player can still act on the time, not on the gap. The gap keeps its banner, the Setup button's faster blink and its line in the log. So low with a gap looks like the last minute; both mean that this take is in trouble.
- **HDMI:** both words fit, `LEFT 4:12` and `GAP` ([picture](disk-low/hdmi/07-low-with-gap.png)).
- The word `DISK LOW` comes before either for its four seconds.

## 4. When the word comes, and why it never comes twice

One flag, `said`, false as the engine starts.

1. **Low or full, `said` false, no take:** the word waits until none of these is true, then shows for 4 s and `said` is true: the start screen, a load or its question, the export page, a banner, a Deluge popup, a menu in the way, Setup held, an encoder touched, less than 2 s since the last press of a button over or under the display.
   With `left` under 10 s the word is `DISK FULL` instead of `DISK LOW`.
2. **Low, `said` false, in a take:** the word shows at once, for the tag is there already. It waits only for a gap's banner to go. `said` is true.
3. **A take starts while low:** the banner says it. `said` is true, and a word still showing goes.
4. **Room again:** `said` is false, so that the next time counts as new.
5. **From low to full** there is no second word. In a take state 6 tells it; without one, Setup does.
6. **The last minute** isn't a word: only the tag's fill changes, once. No blink, nothing moves.
7. An engine that starts with a low disk says it once, after the start screen.
8. The HDMI box follows the same flag and moment, so the two screens never speak apart. With no Push connected the word shows on the HDMI screen by the same rules.

The Setup light doesn't change with a low disk: it goes on telling only of the take. State 6 has the error's fast blink for its first 5 s and state 8 for its 5 s, as errors do today.

## 5. Places

The font is the host's 5 x 7: 2x is 14 high and 12 a character, 3x 21 and 18, 4x 28 and 24, 6x 42 and 36.

### Push: the tag, x 0, y 0, 152 x 20

Drawn last but for a banner, over every page, as the tag is today. Everything in it 2x, y 3.

| What | x | Color | Longest, and its end |
|---|---|---|---|
| Words: `DISK LOW`, `DISK FULL`, `SAVED ...` | 8 | BLACK on AMBER; `SAVED`, and `DISK FULL` in states 6 and 8, BLACK on RED | `SAVED 59:59`, 138 |
| `LEFT` | 8 | AMBER; BLACK in a filled tag | 54 |
| The time | 62 | WHITE; BLACK in a filled tag | `10:00`, 120 |
| Outline, 2 px | 0 | RED in a take, DIM with Setup held. A filled tag has none | |

- The time is `M:SS`, rounded down, as `elapsed()` writes it. It can stand between `10:00` and `11:59` for a moment, if files are deleted.
- `SAVED` from an hour on: `SAVED 1H22`, for `SAVED 1:22:34` doesn't fit.
- On the Mix page the tag covers the VOLUME key and 32 px of PAN's, never its word, as a take does today. **That is why the word goes after 4 s when no take runs.**

### Push: banners, y 44 to 71, 3x WHITE, as today

| Words | Longest | Ends within |
|---|---|---|
| `WAV STARTED. DISK LOW: 8 MIN LEFT` | 34 characters (`11 MIN`); under a minute `42 S LEFT` | 960 |
| `DISK FULL: DELETE OLD WAV TAKES ON A COMPUTER` | 45 | 960 |

### HDMI: the header's left block, x 16 to 611, y 62 to 158

| What | x, y, scale | Color | Longest, and its end |
|---|---|---|---|
| No take: the line in place of `SESSION - 8 TRACKS` | 24, 76, 4x | Word: BLACK on an AMBER box 16, 70, 588 x 40. After it AMBER on black | `DISK LOW: 11 MIN OF WAV`, 572 |
| In a take: `LEFT` | 24, 67, 6x | AMBER, or BLACK in the box | 162 |
| The time | 198, 67, 6x | WHITE, or BLACK in the box | `10:00`, 372 |
| `GAP` | 468, 67, 6x | BLACK | 570 |
| `DISK LOW`, `WAV DISK FULL` | 24, 67, 6x | BLACK on AMBER, on RED | 486 |
| Its box | 16, 64, 588 x 50; 46 high while HAZE is frozen | AMBER or RED | |
| Under it, in the file name's place | 24, 122, 4x | TEXT | `WAV SAVED 4:30:00`, 428 |
| The rule, y 160, 2 px | | RED in a take, AMBER with a gap, else LINE | |

- `SELECTED ...` stays while no take runs. The mode line gives way because MUTE and CLIP OFF on the strips still tell the session from the arranger.
- Under a minute the idle line says `DISK LOW: 42 S OF WAV`.
- `HAZE FROZEN` takes the second line, as today; the countdown stays above it ([picture](disk-low/hdmi/08-low-haze-frozen.png)). It doesn't touch the idle line.
- An export's line, once it is built, goes before the idle line. A take and an export can't run together.
- A monitor that mirrors the Push shows the Push's tag.

Contrast, least: RED on black 6.8, black on RED 6.8, DIM on black 6.4, AMBER 10.4. Every state has its own word, so color is never alone.

## 6. What it needs

| Value | There today |
|---|---|
| Frames written, take's state, gap, name | Yes, `Recorder::status()` and `take::View` |
| Free room on the takes' disk | **No.** A small reader with a stand-in for tests, on an ordinary thread (section 2) |
| The take stops at 32 MB free | **No:** it runs until a write fails. The writer's own thread stops the file when `left` is 0, by the same count, as it stops at 4 GB |
| A reason of its own for that stop, and for the refused start | **No.** Add `noRoom` at the end of `Stop` and of `take::Error`. `diskFull` stays for a write that failed, with today's words `DISK FULL OR WRITE ERROR: WAV SAVED <time>`: another program can still fill the disk |
| `left`, and whether the word shows, for the HDMI screen | **No.** Two fields in `WavTake` (`hdmi_shared.h`): seconds left, or "not low"; and the word's flag. So `SharedMirror::kVersion` goes up, and engine and kiosk are installed together |
| Setup held | Yes, in the surface's core |

- `noRoom` in a take: the error state lasts 10 s, not 5; the tag changes its words after 5. Pressing Setup and Record in it is state 8.
- Log, one line each: `disk low: 9:59 of WAV left`, `disk low: room again`, `master record: stopped, 32 MB kept free`, `master record: refused (disk full)`.
- The engine's own sources aren't touched, and no saved song changes.

## 7. Tests for the builder

1. `left` and the levels against the table of `Rules` in `disk_low_test.py`: 190,760,000 bytes free is 600 s and low; 200,000,000 isn't; low holds at 719 and ends at 720.
2. The word shows once however often `left` crosses 600 without reaching 720; once more after 720. A take that starts while low has no word after its banner.
3. The idle word waits for each thing of section 4.1, and shows 4 s in full afterwards.
4. In a take of simulated time: tag `LEFT` falls by one a second, no jump up for a reading less than 60 s higher; filled from 0:59 on.
5. A stand-in disk that runs to the 32 MB: the file is whole, renamed, its header right, its length the frames written, no banner; 32 MB still free, less at most the 4 s of the ring.
6. Setup and Record when full: no file is made, no `.part`.
7. A write that fails with room left: today's words, unchanged.
8. Pixels: the tag against `disk-low/1x/`, the header's block against `disk-low/hdmi/`, nothing changed outside them.

**In the manual:** "Limits" under the WAV file (Disk full) and the free room it names, the HDMI header, and the Setup button's row; each marked as not yet tried on the Push.

## 8. Left out, on purpose

- **A lasting mark on the Push while no take runs.** The one free place differs from page to page, and it would cover a key for hours for something that matters only at Setup and Record. Holding Setup shows it at that very moment.
- **The countdown before it is low.** `LEFT 47:10` instead of the take's length would take away what everyone reads now.
- **A second word at one minute, a blink, a sound.** The fill is enough.
- **Deleting takes from the Push.** A computer shows what they are.
- **The hint after a tap on Setup** stays as it is: it is full.
- **The 4 GB limit.** It has its own words.

## 9. Open, with what is drawn

1. **32 MB kept free:** enough? Drawn: yes. If the card's image has holes (a sparse file), saving a song needs room of the disk, and the figure should be looked at again; up to 41 MB, an export still never makes the disk low.
2. **Countdown instead of the take's length on the Push once low?** Drawn: yes; the HDMI screen has both.
