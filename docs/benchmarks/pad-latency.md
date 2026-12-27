# From a pad to its sound

How long it takes from a pad hit on the Push 2 until the note leaves the sound card's buffer, how much that varies, and
where the time goes (Dex 3a32d282). **On the board: 9.1 ms on average, 10.3 at 99 % and 10.6 at the worst** of 3000 hits.

## Measured on the board

Note view, 3000 hits each way, 2026-12-24, build 0199634, the measurement's own song (below) through the EVO 4. Milliseconds from
the pad's bytes reaching the Push 2's port to the sound leaving the card's buffer.

| Settings | Mean | Least | 50 % | 95 % | 99 % | 99.9 % | Worst | Audio load |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| [Notes at once](note-starts.md) and [whole periods](render-lengths.md), the default | 9.13 | 7.33 | 9.12 | 10.02 | 10.26 | 10.46 | 10.55 | 8.2 % |
| both off, as it was | 9.74 | 8.17 | 9.74 | 10.44 | 10.69 | 10.91 | 13.13 | 11.0 % |

By step, with the default, on average: the surface runner 0.08, the firmware's task 0.54, into the ring 0.79, the sound card
taking it 2.67, and its buffer 5.05. With both off the first render took 0.3 longer. No hit was lost either way.

No late period was played either way. The engine's own count of late renders was 18 with the default and 12 with both off; what
those are isn't explained yet (DEMO has 0 either way).

The card's buffer holds a hit 5 ms, where 2.2 were worked out below: the USB transfers under way hold about as much as ALSA's buffer again. The rest of the figures here are from simulated time, in
which only the waits count and code takes no time at all.

## The way, step by step

| # | Step | Thread | What it waits for | Wait | Ours to shorten? |
| --- | --- | --- | --- | --- | --- |
| 1 | The Push 2 scans its pads and sends 3 bytes over USB | the Push 2, the kernel | unknown | not seen by the measurement | no |
| 2 | The surface runner reads its port (`push2_rawmidi.cpp`): the bytes wake it (`poll()`, `pump_pace.h`) | surface runner: ordinary | the wake-up; a pump under way (LEDs, the Mix page's picture ten times a second); 1 ms at most just after another message | about 0 (before: a sleep of 5 ms, so 0 to 5.1 ms, 2.6 on average) | done |
| 3a | In Note view the press goes through note repeat's ring of commands, as the PIC link can't carry its velocity (`note_repeat.h`) | firmware: SCHED_FIFO 40 | the "note repeat" task, every 1 ms (2 at most). All that waits is taken in one go. A press after a button also waits for the PIC link's bytes | 0 to 1 ms | hardly worth it |
| 3b | In any other view, and for the scene buttons (audition, mute): a byte on the PIC link, into a queue of 256 | firmware | note repeat's task too, every 1 ms: up to 4 of the pads that wait (`pic_pads.h`). Buttons are left to upstream's "buttons and pads" task, a byte every 5 ms, and a pad after a button waits 5 ms as it did | 0 to 1 ms (before: 0 to 5 ms, and 5 more for each byte ahead) | done |
| 4 | The note starts: its voice is made in the same call | firmware | nothing; but the fifth note and later since the last render wait for the next one | 0 | |
| 5 | Its first render. Upstream leaves the voice out of the render it starts in (engine patch 0018 changes that) | firmware | the audio routine, which renders when the card has taken 32 frames | 0.7 to 1.5 ms as upstream; at once, the default: 0 to 1.5 with whole periods | done |
| 6 | The Codec ring, 128 frames | the player: SCHED_FIFO 80 | the periods queued ahead | 2.9 ms, and up to 0.6 within the period | only with less room for a late render |
| 7 | The sound card's own buffer, 4 periods of 32 frames | the kernel, the EVO 4 | the 96 frames before it | 2.2 ms (worked out) | no: with less, the card doesn't keep its rate ([the card's buffer](card-buffer.md)) |
| 8 | The EVO 4's converter | the EVO 4 | unknown | not seen by the measurement | no |

So the steady part, the two buffers, is about 5 ms. What varied was mostly step 2, until the Push's bytes woke the runner,
and outside Note view step 3b, until the pads that wait were taken together.

## A chord outside Note view

Note view, where the pads play a synth or a kit, always took a chord whole: its presses don't use the PIC link. The PIC
link carries the pads of every other view and the scene buttons: rows auditioned, clips and sections launched. There eight
pressed together started over 35 ms, and now within 3 (`pic_pads_tests.cpp`, in simulated time).

A Deluge spreads them too, by reading: its task takes one byte every 5 ms, and a release is two bytes. Its firmware reads
all that waits only while mic velocity is measuring, and in the main loop it had before the task scheduler, still in the
source but not used: up to 16 in one go.

What keeps its order and its distance: every byte is read by the firmware's own reader, in the order it came. Shift and then
a pad is still a shortcut, with 5 ms at least between them, as is any button and the pad after it. A pad's release waits
until 5 ms after the last press, so a tap that arrives all at once still sounds; it was 10. A scroll still holds back what
follows it.

## In simulated time

HeadlessTests' `PadLatencyRun`, 1000 hits a row, 2026-12-24: the real firmware, its real scheduler and the real surface
link, with the runner's pump every 5.1 ms. Milliseconds. The sound card's buffer (step 7) isn't in there: add 2.2 to each.

| Way | Settings | Mean | Least | 50 % | 95 % | 99 % | 99.9 % | Worst |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Note view | both off (`=0`) | 4.75 | 3.50 | 4.73 | 5.43 | 5.64 | 5.76 | 5.80 |
| Note view | `DELUQ_NOTES_AT_ONCE` | 4.02 | 2.87 | 4.01 | 4.69 | 4.90 | 5.16 | 5.16 |
| Note view | `DELUQ_WHOLE_PERIODS` | 5.52 | 3.40 | 5.49 | 6.43 | 6.65 | 6.73 | 6.77 |
| Note view | both (the default since) | 4.12 | 2.92 | 4.08 | 4.99 | 5.22 | 5.37 | 5.38 |
| the PIC link | both off (`=0`) | 4.70 | 3.51 | 4.67 | 5.41 | 5.66 | 5.83 | 5.86 |
| the PIC link | the runner woken, but a byte every 5 ms | 6.79 | 3.74 | 6.86 | 8.99 | 9.46 | 9.69 | 9.87 |

Before both, when the runner read the Push once a pump:

| Way | Settings | Mean | Least | 50 % | 95 % | 99 % | 99.9 % | Worst |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Note view | as it was | 7.40 | 3.96 | 7.43 | 9.84 | 10.23 | 10.49 | 10.78 |
| Note view | `DELUQ_NOTES_AT_ONCE` | 6.66 | 3.20 | 6.71 | 9.07 | 9.45 | 9.78 | 9.82 |
| Note view | `DELUQ_WHOLE_PERIODS` | 8.15 | 4.73 | 8.21 | 10.73 | 11.22 | 11.37 | 11.38 |
| Note view | both | 6.72 | 3.13 | 6.71 | 9.13 | 9.72 | 10.06 | 10.12 |
| the PIC link | as it was | 9.40 | 4.35 | 9.47 | 12.84 | 13.55 | 14.22 | 14.33 |

By step, Note view with both off: the runner 0 (a wake-up takes no time here), the firmware's task 0.51, the first render 1.07,
the ring 2.86 and the place in the period 0.30 on average. The last three and the card's 2.2 ms agree with what [render lengths](render-lengths.md)
worked out for the engine's share.

## A key on a USB MIDI keyboard

Worked out from the code, not measured. The MIDI writer reads its ports every 0.5 ms, real-time at 30, whenever one is
plugged in, and the engine's task takes what came every 0.5 ms (1 at most): 0.5 ms on average and 1.5 at the worst, then
steps 4 to 8 as a pad has them. That was 2.6 ms sooner than a pad, and is now the same. Waking on the bytes would save a
quarter of a millisecond, so it stays as it is.

## How it is measured

`DELUQ_PAD_LATENCY=<hits>` makes deluq a measurement (`deluge/tests/unit/headless/pad_latency_run.h`):

- A pretend pad stands in front of the Push 2's MIDI port. At random moments, 40 to 120 ms after the last hit's release,
  a pad's bytes are there for the surface runner's next read, with the moment they "arrived". No thread has to wake for
  that, so the moment is exact. The Push 2 itself goes on as usual if it is there: the pad's LED lights.
- It plays its own song (`deluge/tests/unit/headless/pad_latency/SONGS/PADTEST.XML`): 16 filtered saws struck in turns,
  on the left alone. The pad plays a synth on the right alone, so the right channel is silent but for the hits, and the
  first sample of each is found in the ring and again in the period the sound card takes.
- When that sample leaves the card's buffer is worked out from what ALSA says is queued then (`snd_pcm_delay()`).
- It needs a card of its own and refuses any other, so no song of yours is opened. It uses no share, no settings file
  and no recordings folder.
- The report has each step's mean, least, 50, 95, 99 and 99.9 %, and worst, then a histogram; `DELUQ_PAD_LATENCY_CSV=<file>`
  keeps each hit. After the hits it stops by itself.

Off, it costs the engine one check for a null pointer at each byte from the PIC link and each pad press.

## On the board

Nobody has to be there. The card image is made once, on a PC, and copied to the board with the script:

    scripts/card-image.sh pad-latency.img deluge/tests/unit/headless/pad_latency
    sh pad-latency-board.sh ~/deluq-kiosk/deluq pad-latency.img ~/pad-latency-results    # on the board

`scripts/pad-latency-board.sh` stops the engine's service, runs three arms (`today`: both settings off; `once`: notes at once; `both`) of
3000 hits each, and starts the service again however it ends. About 6 minutes an arm, 18 in all; `ARMS=today` runs one. It
makes sound through the EVO 4, quietly: the song peaks at about -49 dBFS. With `HEADLESS_AUDIO=null` it makes none, and the
card's part isn't measured.

Look first at "read by the surface runner": the wake-up, normally well under a millisecond. More is the thread being held
off, or busy with a pump. If the Push 2's display isn't there, the runner looks for it every second and a hit in that moment waits for
the search: the report's first line says whether it was found.

## What would shorten it further

The gains are from the simulated figures, unless they say otherwise.

1. **Notes at once: done.** On by default since, together with whole periods: 0.6 ms less on average than with both off, on the
   board too. `DELUQ_NOTES_AT_ONCE=0` and `DELUQ_WHOLE_PERIODS=0` turn them off ([note starts](note-starts.md),
   [render lengths](render-lengths.md)).
2. **A real-time priority for reading the pads.** The runner is an ordinary thread, so another ordinary one can hold it off
   for a few milliseconds when all four cores are busy. Its thread also draws the Mix page and looks for USB devices, which
   no real-time thread should do. So: a small thread of its own for the port, between the firmware's (40) and PipeWire's
   (20), handing presses to note repeat's ring; that ring has one writer today, so the runner's own commands must go
   through it too. The gain is only in the worst cases. It stayed under 1 ms at 99.9 % on the board
   (0.90, and 1.00 at the worst), so there is no need for it now.

Not a way: a shorter card buffer. Tried on the board at 96 frames, it cost a tenth of the song's frames and brought 0.4 ms, not the 1.45
worked out ([the card's buffer](card-buffer.md)). All figures on this page are from 128; one taken at 96 doesn't count. Nor a shorter ring: each period
less saves 0.7 ms and takes away the room for the engine's late renders.

## What waking costs

The runner reads at most once a millisecond, whatever comes: with eight pads held and their pressure streaming, 1000
wake-ups a second at most and 200 pumps (`pump_pace_tests.cpp`). At rest it wakes 200 times, as before. How often the
Push sends pressure isn't known here; the engine's report says how often its bytes woke the runner ("woken by the Push
between them"). Lights and screens are the pump's alone, every 5 ms, as before.

The runner was at nice 10 from its first day, to stay below the audio thread. That has been real-time since ADR 0009, so
all the nice level still did was let any other ordinary thread go before the pads. It is gone from the runner, and kept
for the Push screen's thread, which only draws.
