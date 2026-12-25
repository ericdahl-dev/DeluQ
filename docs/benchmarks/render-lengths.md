# Render lengths: whole periods

How long the engine's renders are. They end where the sound card's periods do, 64 frames each (engine patch 0025);
`DELUQ_WHOLE_PERIODS=0` puts upstream's lengths back.

## On the board

DEMO, 25 minutes each way, 2026-12-24, engine d8a486f. Both settings are now on by default.

| | Upstream's way | Whole periods | Whole periods and [notes at once](note-starts.md) |
| --- | --- | --- | --- |
| Audio load | 18.9 % | 14.5 % | 14.5 % |
| Culls, all in the first 5 minutes | 2 soft | 1 soft | 0 |
| Worst audio call, first 5 minutes | 857 us | 1999 us | 1014 us |
| Worst audio call after them | 1513 us | 1073 us | 1020 us |
| Fewest frames queued | 40 | 33 | 32 |
| Engine late, late periods, underruns | 0 | 0 | 0 |

One run each, so a cull or two either way says nothing. The load is 23 % less, steady over every 5 minutes. In it, 96 % of
the renders are of 64 to 79 frames; the rest are where a song tick cuts one short. A pad's sound came 0.6 ms sooner with both
on than with neither ([pad latency](pad-latency.md)).

## Why
The engine renders about twice the room it finds in the ring. On a Deluge that room grows a sample at a time; here the sound
card takes 32 frames at a time, and the engine ends up rendering 60 frames and 4 in turns. VoiceBench on a PC, 48 filtered
voices, 2026-12-24: 5171 renders of 60 and 5171 of 4 (measured). A render has a cost whatever its length: 42 % (the demo
song) and 38 % (a dense one) of a 32-frame render's instructions (measured, `docs/studies/multicore.md`). With whole periods
each render is of 64 frames, so there are half as many: 19 to 21 % fewer instructions for those two songs (modeled).

## When notes are heard

Milliseconds, worked out from the engine's own rules (`render-lengths/notes.py`), not measured. `DELUQ_NOTES_AT_ONCE` is engine
patch 0018. "Song": how late after its place a note in the song is heard. "Live": from the engine getting a played note to
the ring giving it out; the sound card's buffer and the Push's own time come on top. Measured on the
board, all of it: [pad latency](pad-latency.md).

| Whole periods | Notes at once | Song: mean / worst | Live: mean / 99 % / worst |
| --- | --- | --- | --- |
| no (upstream) | no (upstream) | 1.03 / 1.81 | 3.57 / 4.19 / 4.98 |
| no | yes | 0 / 0 | 2.85 / 3.46 / 3.71 |
| yes | no | 0.91 / 1.72 | 4.37 / 5.11 / 5.15 |
| yes (default) | yes (default) | 0 / 0 | 2.93 / 3.65 / 3.70 |

So by themselves whole periods make played notes 0.8 ms later on average. With notes at once as well they are 0.6 ms
earlier than upstream's way, which is why the two go together. The engine starts at most 4 voices a render, so the fifth and later notes of a big chord wait for the next
render: 64 frames, 1.5 ms, further on.

## What else changes

- **Room before the codec runs out: the same.** A render normally starts with 96 frames queued, as upstream's 60-frame ones
  do, and takes 4 frames' worth longer. The fewest on the board, 32 or 33 against 40, is no step nearer to a late period:
  - Each run's fewest was reached in its first 5 minutes and never again. In those another task of the engine's once kept
    the audio waiting for 1.9 to 2.1 ms, in all three runs; afterwards for 0.8 ms at most.
  - 2 ms is over two periods, so the next render finds three taken: 128 less 96 is 32. With upstream's lengths a song tick
    leaves the engine writing some frames past a period's edge, and those are added: 40 is 32 and 8 such frames. In the
    rule's own arithmetic (`render-lengths/stall.py`) both ways can come down to 32 after a hold-up of 2 ms.
  - By the same arithmetic a period is late after the same hold-up either way: 2.5 ms for DEMO, 2.0 ms for a song that takes
    45 % of a core upstream's way. So the start's 2 ms is what is near the limit, for a heavy song, and it isn't these settings'.
- **Sound.** Envelopes, LFOs and parameter ramps move once a render, so they move in steps of 64 frames instead of 60 and
  4. Nobody has listened to the two side by side. A song played live never renders in the same steps twice anyway.
- **A bounce changes too.** `deluq-bounce` asks for its render lengths as the live engine does, so it renders 64 frames where
  upstream's rule gives 60, and isn't sample for sample what it was. Two bounces of a full song (Four Engines, 16 bars, the ARM
  build under qemu, whole periods off and on):
  - With notes at once, the default, the difference is -49 dB and notes stay where they were: a song tick always cuts the
    render before it, so a note starts on its own frame whatever the length.
  - With `DELUQ_NOTES_AT_ONCE=0` it is -30 dB, and nearly everything is 4 frames later. Upstream leaves a voice out of the
    render its note starts in, so a note is as late as that render is long, here 60 or 64 frames
    (`Bounce.NotesAreHeardAtTheirPlaceWhateverTheRendersLength`).
  - An FM1-8P track differs by -43 dB with notes at once or without. The first note starts on the same frame; what follows is up
    to 4 frames apart.

  To compare a bounce with one made before 2026-12-25, set both to 0.
- **The firmware's own export of clips and tracks doesn't change.** It renders 32 frames at a time without asking, so the
  [hardware comparison](hardware-compare.md) is the same either way.

## Turning it off

`DELUQ_WHOLE_PERIODS=0` in the environment of the engine service, or of VoiceBench. Every status line ends with the renders by
length: nearly all of 64-79 frames with whole periods, all lengths up to 63 without.
