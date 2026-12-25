# MINI against the Deluge's own subtractive synth, at the same settings

Dex ukhr4z1i asked whether a three-oscillator monosynth of DeluQ's own is worth having beside the Deluge's
subtractive synth and its 24 dB ladder. On 2026-12-25 four sounds were set the same on both, by measurement and not
by the dials, bounced through the engine (`deluq-bounce`, pull request 222's branch) and put in one clip, each sound
the Deluge first and MINI second, at the same loudness. Eric listened: "They sound close. The mini sounds better."

No recording or emulation of any instrument was used: the two engines are compared with each other only.

## The four sounds

Three saws on both, the second 7 cents up and the third 6 cents down, no drive, no effects, the same notes at
100 BPM, velocity 100. On the Deluge the third saw is a second track with the same filter and envelope settings,
since a Deluge sound has two oscillators; its filter is the 24 dB transistor ladder (`lpfMode="24dB"`).

"Travel" is a Deluge parameter's place between its lowest and highest value, 0 to 1.

| | a: bass | b: bass, high emphasis | c: pluck | d: lead with glide |
| --- | --- | --- | --- | --- |
| MINI cutoff / emphasis (dials) | 46 / 60 | 46 / 105 | 41 / 60 | 83 / 40 |
| Deluge LPF frequency / resonance (travel) | 0.362 / 0.28 | 0.36 / 0.57 | 0.332 / 0.26 | 0.642 / 0.14 |
| Resonance peak, MINI | 165 Hz, +7.6 dB | 193 Hz, +20.8 dB | 128 Hz, +7.1 dB | 1086 Hz, +3.4 dB |
| Resonance peak, Deluge | 168 Hz, +7.1 dB | 193 Hz, +21.3 dB | 129 Hz, +7.4 dB | 1101 Hz, +3.6 dB |
| Contour depth (both) | 3.0 octaves | 3.0 octaves | 4.0 octaves | 1.0 octave |
| MINI contour dial / Deluge envelope 2 to LPF frequency | 64 / 0.191 | 64 / 0.191 | 85 / 0.254 | 21 / 0.063 |
| Filter contour: attack, decay to half, sustain | least, 45 ms, 0 | least, 45 ms, 0 | least, 18 ms, 0 | least, 82 ms, half |
| MINI filter decay dial / Deluge envelope 2 decay (travel) | 57 / 0.053 | 57 / 0.053 | 41 / 0.02 | 68 / 0.107 |
| Loudness | held, release about 10 ms | the same | decay to half 55 ms, no sustain, release the same | held, release about 10 ms |
| MINI loudness decay dial / Deluge envelope 1 decay (travel) | sustain full / sustain full | the same | 61 / 0.067 | sustain full / sustain full |
| Glide | off | off | off | 95 % of an octave in 100 ms: MINI dial 65, Deluge portamento 0.27 |
| Notes | legato where they overlap | the same | none overlap | legato |

How each was matched:

- **Cutoff and resonance:** one saw at 27.5 Hz through each filter, held; the response is read off its harmonics.
  The peak's frequency and its height above the lowest harmonics were set equal. The Deluge's frequency parameter
  moves the peak 1.1 octaves for a tenth of its travel.
- **Contour depth:** the Deluge's peak with envelope 2 held at its top, against the peak without it: 15.8 octaves
  for the cable's whole amount.
- **Envelope times:** the time a note's level takes to fall to half, measured on the Deluge's envelope 1 over its
  travel (36 ms at 0.04, 64 ms at 0.08, 91 ms at 0.12) and on MINI's loudness contour. Both fall exponentially.
- **Glide:** the pitch 0 to 300 ms after an overlapping note an octave up.

## What could not be matched

- **The filter contour's decay.** Envelope 2 was set from envelope 1's measured times, and the Deluge's sweep still
  came out slower: the pluck's brightness (spectral centroid) is 201, 176 and 131 Hz at 20, 40 and 60 ms on the
  Deluge and 165, 126 and 110 Hz on MINI. So in sound c MINI's contour closes about one and a half times as fast,
  which is a difference of setting, not of the engines.
- **The mixer.** MINI's three saws meet in its soft limit before the filter (at these levels their sum reaches 0.71
  of its limit, so it bends a little); the Deluge has no such stage. The Deluge's third saw goes through a filter of
  its own.
- **The level.** MINI gives back half of what the emphasis takes from the passband; the Deluge has its own rule.
  At the same sound volume MINI comes out 2.6 to 4.2 dB louder; the clip is leveled.
- **Drive** was left out on both: the Deluge's is another filter mode, MINI's is in the mixer.
- Velocity changes the Deluge's level and not MINI's; every note has the same velocity.

## Where they differ, by figures

Each segment leveled to the same loudness, 4 bars:

| | a Deluge | a MINI | b Deluge | b MINI | c Deluge | c MINI | d Deluge | d MINI |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 20 to 100 Hz, dB of the whole | -3.6 | -2.5 | -8.4 | -5.6 | -12.1 | -9.0 | -55.2 | -53.8 |
| 100 to 300 Hz | -3.5 | -4.7 | -2.4 | -3.3 | -2.3 | -1.9 | -50.4 | -56.1 |
| 300 Hz to 1 kHz | -9.6 | -10.4 | -5.9 | -6.0 | -4.9 | -7.0 | -2.2 | -2.5 |
| 1 to 3 kHz | -22.7 | -23.6 | -16.7 | -18.5 | -15.5 | -15.7 | -4.0 | -3.6 |
| 3 to 8 kHz | -56.9 | -60.2 | -57.5 | -59.4 | -39.3 | -42.5 | -24.0 | -26.6 |
| Spectral centroid | 167 Hz | 144 Hz | 285 Hz | 250 Hz | 300 Hz | 258 Hz | 1020 Hz | 1017 Hz |

- **The low end under emphasis.** From sound a to sound b, the same bass with the emphasis up, the level between 30
  and 120 Hz falls 2.8 dB on the Deluge and 0.8 dB on MINI. At equal loudness MINI has 1.1 dB more below 100 Hz in
  a, 2.8 dB more in b and 3.1 dB more in c. This is the clearest difference, and it is MINI's make-up after the
  filter as much as its ladder.
- **The top.** The Deluge is 2 to 3 dB stronger between 3 and 8 kHz in every sound, and its centroid is higher in
  the three low sounds. MINI is the rounder of the two.
- **Glide.** The same curve: within 0.3 of a semitone of each other from 20 ms on, both there by 150 ms. At 10 ms
  MINI is 1.3 semitones further along; the pitch is read over 20 ms, so the first points are smeared.
- **Aliasing up high.** MINI is the worse. One saw at C7 through the open filter left a stray partial at 10.6 kHz
  53 dB under the fundamental, and 46 dB under at C8; the Deluge's saw shows none above the measurement's floor (63
  to 67 dB under). MINI's oscillators were then corrected at each edge over two samples only. Since then an
  oscillator from 919 Hz up is corrected over four (blending in from 459 Hz; lower ones are the samples they were),
  which takes 11 to 14 dB off what folds back. The same two songs bounced again: 67.1 dB under at C7 and 60.6 dB at
  C8, against the Deluge's 67.9 and 62.2. By the engine's own test (`mini_tests.cpp`, the engine alone, nothing after
  the open filter) 60.5 dB under at C7 and 54.0 dB at C8, from 49.3 and 42.7. Within 1 to 2 dB of the Deluge now, and
  still the one behind.
- **The envelope's snap** was not settled: see the contour's decay above.

So by figures MINI wins on the low end under resonance and lost on aliasing until its edges were redone; the rest is
close, as it sounded.

## What a voice costs

Instructions, not time: the armhf build (`-O3 -mtune=cortex-a53`) run under qemu-user with a plugin that counts every
instruction executed. Each figure is a four-bar bounce with one note held throughout, less the same song with no
note, over its 9.6 s. Two runs of the same pair differ by under 1 %. Not measured on the board, and an instruction
count is not the A53's time: a divide costs more than an add.

| One voice, sound a, held | Instructions a voice-second | A frame |
| --- | --- | --- |
| MINI (three saws) | 13.5 million | 306 |
| The Deluge's subtractive synth, two saws through its 24 dB ladder | 6.6 million | 149 |
| The same, one saw | 6.1 million | 139 |
| The Deluge's three-saw sound as compared here (both tracks) | 12.7 million | 288 |
| The 303 (Open303), its first preset | 13.5 million | 306 |

So MINI costs about twice one Deluge voice with a ladder, and about what the Deluge needs for the same three saws
or the 303 needs for its one. Outside a song, the voices alone (`mini_render --bench`, and the same loop for Open303):
13.3 million for MINI and 12.3 million for Open303.

## Where the sounds are

`~/deluq-archive/demos/mini-vs-deluge/` (not in the repository): the clip, the eight songs, and both sets as presets
(`SYNTHS/MINI VS DELUGE`; the Deluge's are two presets a sound, for its two tracks). The Deluge presets were written
from the songs and have not been loaded by anything yet; the songs are what was bounced.
