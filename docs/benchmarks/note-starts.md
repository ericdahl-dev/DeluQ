# What a note costs when it starts

Upstream's engine leaves out the first render of every voice, so a note sounds one render after it starts: up to 128
samples, 2.9 ms. It does so on purpose ([#3229](https://github.com/SynthstromAudible/DelugeFirmware/pull/3229), January
2025), to keep a voice's start and its first render out of the same render. Firmware 1.2.1 doesn't have the delay. Engine
patch 0018 takes it out: `Voice::soundsAtOnce`. DeluQ and its bounce play so by default; `DELUQ_NOTES_AT_ONCE=0` puts
upstream's way back. This page is what it costs.

## To compare

- **In the engine:** `DELUQ_NOTES_AT_ONCE=0` in the environment of the engine service. Its log then says
  `notes sound a render after they start, as upstream (DELUQ_NOTES_AT_ONCE=0)`.
- **To measure it:** `VoiceBench --mode note-on --voices 1,4,8,16 --block 32,128 --scenario filtered,dx7-modern,dx7-mki,wavetable`

## How it is measured

Each chord starts all its notes at the start of one render, over silence, 200 times. The render's time has the voice
starts in it. The engine starts at most 4 voices a render and leaves the rest for the next ones. In a song it starts fewer
when it reckons it has no time for them; here it doesn't reckon, so this is the worst case. There is no sound card.

## On a PC, 2026-12-24

An Intel i7-10700T, an x86 build without optimization (`-Og`), on a shared machine. The two ways weren't measured at the
same moment, so small differences mean
nothing. Percent of the render's own time, medians. All rows are in [the raw table](note-starts/2026-12-24-pc.md).

| 32-sample renders | Notes | Upstream: 1st, 2nd | At once: 1st, 2nd | Held |
|---|---|---|---|---|
| Two saws, both filters | 4 | 3.4, 3.9 | 6.5, 3.5 | 3.5 |
| DX7, Modern | 4 | 4.0, 3.8 | 6.8, 3.4 | 3.4 |
| Wavetable | 4 | 3.4, 13.6 | 11.8, 9.9 | 13.4 |
| Two saws, both filters | 8 | 3.6, 5.4 | 6.5, 8.0 | 6.3 |

- The render the notes start in is where it costs: a chord of 4 takes about twice what it takes held, for a synth that is
  cheap to hold, and about the same as held for one that isn't.
- Once every note has started, renders cost the same either way. A chord of 8 or 16 starts over 2 or 4 renders in both,
  and each of those costs more at once.
- In 128-sample renders the voice starts weigh a quarter as much: 4 saws took 3.8 % at once, 2.9 % held.

**On the board**, with DEMO playing for 25 minutes and [whole periods](render-lengths.md) on both times, it cost nothing that
shows: audio load 14.5 % both ways, no late periods, 0 culls against 1. The table there has the rest. What it wins at the
pads, with whole periods: 0.6 ms ([pad latency](pad-latency.md)).
