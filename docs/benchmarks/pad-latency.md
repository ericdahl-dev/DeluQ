# From a pad to its sound

How long it takes from a pad hit on the Push 2 until the note leaves the sound card's buffer, how much that varies, and
where the time goes (Dex 3a32d282). **Not measured on the board yet.** The figures below are from simulated time, in
which only the waits count and code takes no time at all: the board can only be slower.

## The way, step by step

| # | Step | Thread | What it waits for | Wait | Ours to shorten? |
| --- | --- | --- | --- | --- | --- |
| 1 | The Push 2 scans its pads and sends 3 bytes over USB | the Push 2, the kernel | unknown | not seen by the measurement | no |
| 2 | The surface runner reads its port (`push2_rawmidi.cpp`, never waiting; the kernel keeps the bytes meanwhile) | surface runner: ordinary, nice 10 | its own sleep of 5 ms between pumps, and the pump's work: LEDs, the Mix page's picture ten times a second | 0 to 5.1 ms, 2.6 on average | **yes** |
| 3a | In Note view the press goes through note repeat's ring of commands, as the PIC link can't carry its velocity (`note_repeat.h`) | firmware: SCHED_FIFO 40 | the "note repeat" task, every 1 ms (2 at most). All that waits is taken in one go. A press after a button also waits for the PIC link's bytes | 0 to 1 ms | hardly worth it |
| 3b | In any other view, and for the scene buttons (audition, mute): a byte on the PIC link, into a queue of 256 | firmware | the "buttons and pads" task, every 5 ms (10 at most), upstream's. It takes **one byte a run**, and a release is two | 0 to 5 ms, and 5 more for each byte ahead | by an engine patch |
| 4 | The note starts: its voice is made in the same call | firmware | nothing; but the fifth note and later since the last render wait for the next one | 0 | |
| 5 | Its first render. Upstream leaves the voice out of the render it starts in (engine patch 0018 can change that) | firmware | the audio routine, which renders when the card has taken 32 frames | 0.7 to 1.5 ms; at once: 0 to 0.7 | **yes**: `DELUQ_NOTES_AT_ONCE` |
| 6 | The Codec ring, 128 frames | the player: SCHED_FIFO 80 | the periods queued ahead | 2.9 ms, and up to 0.6 within the period | only with less room for a late render |
| 7 | The sound card's own buffer, 4 periods of 32 frames | the kernel, the EVO 4 | the 96 frames before it | 2.2 ms (worked out) | only with less room for a card that stalls: the EVO's periods stop for up to 2.8 ms about every 306 s |
| 8 | The EVO 4's converter | the EVO 4 | unknown | not seen by the measurement | no |

So the steady part, the two buffers, is about 5 ms, and what varies is mostly step 2. Outside Note view, step 3b varies as
much again.

A chord outside Note view is spread out: with one byte taken every 5 ms, eight pads pressed together start over 35 ms.
That is read from the code, and a Deluge has the same task. In Note view they all start in one or two renders.

## In simulated time

HeadlessTests' `PadLatencyRun`, 1000 hits a row, 2026-12-24: the real firmware, its real scheduler and the real surface
link, with the runner's pump every 5.1 ms. Milliseconds. The sound card's buffer (step 7) isn't in there: add 2.2 to each.

| Way | Settings | Mean | Least | 50 % | 95 % | 99 % | 99.9 % | Worst |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Note view | today | 7.40 | 3.96 | 7.43 | 9.84 | 10.23 | 10.49 | 10.78 |
| Note view | `DELUQ_NOTES_AT_ONCE` | 6.66 | 3.20 | 6.71 | 9.07 | 9.45 | 9.78 | 9.82 |
| Note view | `DELUQ_WHOLE_PERIODS` | 8.15 | 4.73 | 8.21 | 10.73 | 11.22 | 11.37 | 11.38 |
| Note view | both | 6.72 | 3.13 | 6.71 | 9.13 | 9.72 | 10.06 | 10.12 |
| the PIC link | today | 9.40 | 4.35 | 9.47 | 12.84 | 13.55 | 14.22 | 14.33 |
| Note view | today, the pump every 1.1 ms (`PAD_LATENCY_PUMP_MS=1.1`) | 5.32 | 3.91 | 5.30 | 6.19 | 6.53 | 6.68 | 6.71 |
| Note view | notes at once, the pump every 1.1 ms | 4.58 | 3.07 | 4.59 | 5.46 | 5.73 | 5.83 | 5.86 |

By step, Note view today: the runner 2.63, the firmware's task 0.52, the first render 1.07, the ring 2.86 and the place in
the period 0.31 on average. The last three and the card's 2.2 ms agree with what [render lengths](render-lengths.md)
worked out for the engine's share.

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

`scripts/pad-latency-board.sh` stops the engine's service, runs three arms (today, notes at once, and both settings) of
3000 hits each, and starts the service again however it ends. About 6 minutes an arm, 18 in all; `ARMS=today` runs one. It
makes sound through the EVO 4, quietly: the song peaks at about -49 dBFS. With `HEADLESS_AUDIO=null` it makes none, and the
card's part isn't measured.

Look first at "read by the surface runner": up to 5.1 ms is its sleep, and anything past that is the thread being held
off or busy. If the Push 2's display isn't there, the runner looks for it every second and a hit in that moment waits for
the search: the report's first line says whether it was found.

## What would shorten it

Not built. The gains are from the simulated figures; what they do on the board is for the measurement to say.

1. **Wake the runner when bytes arrive**, by a `poll()` on the port with the 5 ms as its longest wait, in place of the sleep.
   A pump every 1.1 ms, which is no better than this, takes 2.1 ms off the mean and 4.1 off the worst, and the spread from
   the least to the worst goes from 6.8 ms to 2.8.
   Cost: a wake-up for each message, and a held pad sends a stream of pressure; so read at once, and do the rest of the
   pump (LEDs, screens) at most every 5 ms as now.
2. **`DELUQ_NOTES_AT_ONCE=1`**, on master already. 0.7 ms less on average and 1 ms at the worst. Cost: the render a chord
   starts in takes about twice as long ([note starts](note-starts.md)). `DELUQ_WHOLE_PERIODS` with it costs no time
   (6.72 against 6.66) and saves renders; without it, it makes pads 0.75 ms later.
3. **A higher priority for reading the pads.** The runner is an ordinary thread at nice 10, so anything busy on its core
   goes first. Its thread also draws the Mix page and looks for USB devices, which no real-time thread should do. So: a
   small thread of its own for the port, between the firmware's (40) and PipeWire's (20), handing presses to note repeat's
   ring; that ring has one writer today, so the runner's own commands must go through it too. The gain is only in the
   worst cases, and unknown until the board's run shows how bad they are. If "read by the surface runner" stays under 5.2 ms at 99.9 %, skip
   this.

Not advised: a shorter card buffer or ring. Each period less saves 0.7 ms and takes away the room that covers the EVO's
stalls and the engine's late renders.
