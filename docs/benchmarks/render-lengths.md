# Render lengths: whole periods

How long the engine's renders are, and what `DELUQ_WHOLE_PERIODS=1` changes (engine patch 0025; off by default).

The engine renders about twice the room it finds in the ring. On a Deluge that room grows a sample at a time; here the sound
card takes 32 frames at a time, and the engine ends up rendering 60 frames and 4 in turns. VoiceBench on a PC, 48 filtered
voices, 2026-12-24: 5171 renders of 60 and 5171 of 4 (measured). A render has a cost whatever its length: 42 % (the demo
song) and 38 % (a dense one) of a 32-frame render's instructions (measured, `docs/studies/multicore.md`). With whole periods
each render is of 64 frames, so there are half as many. Offline, 20 s of each song in windows of 64 instead of 32 take 20.8 %
(demo) and 19.0 % (dense) fewer ARM instructions (measured under qemu). Renders of 60 and 4 are as many as of 32 for the same
sound, so that is what to expect. The board hasn't measured it yet.

## When notes are heard

Milliseconds, worked out from the engine's own rules (`render-lengths/notes.py`), not measured. `DELUQ_NOTES_AT_ONCE` is engine
patch 0018. "Song": how late after its place a note in the song is heard. "Live": from the engine getting a played note to
the ring giving it out; the sound card's buffer and the Push's own time come on top.

| Whole periods | Notes at once | Song: mean / worst | Live: mean / 99 % / worst |
| --- | --- | --- | --- |
| no (today) | no (today) | 1.03 / 1.81 | 3.57 / 4.19 / 4.98 |
| no | yes | 0 / 0 | 2.85 / 3.46 / 3.71 |
| yes | no | 0.91 / 1.72 | 4.37 / 5.11 / 5.15 |
| yes | yes | 0 / 0 | 2.93 / 3.65 / 3.70 |

So by themselves whole periods make played notes 0.8 ms later on average. With notes at once as well they are 0.6 ms
earlier than today. The engine starts at most 4 voices a render, so the fifth and later notes of a big chord wait for the next
render: 64 frames, 1.5 ms, further on.

## What else changes

- **Room before the codec runs out.** A render starts with 96 frames queued, as the 60-frame ones do today, and takes 4
  frames' worth longer. So direness and culling should start at about the same load; the board run is to show it.
- **Sound.** Envelopes, LFOs and parameter ramps move once a render, so they move in steps of 64 frames instead of 60 and
  4. A song played live never renders in the same steps twice anyway, and the offline golden renders don't use the ring.

## Trying it

`DELUQ_WHOLE_PERIODS=1` in the environment of the engine service, or of VoiceBench. Every status line ends with the renders by
length: about as many of 0-15 frames as of 48-63 without it, nearly all of 64-79 with it. Compare the audio load, the worst
audio call, late periods, direness and culls.
