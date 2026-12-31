# M24: where the models come from

M24's sound models are Emilie Gillet's open source for a Eurorack module, Mutable Instruments Plaits, under the MIT license.
They are **changed** for DeluQ, by a script, and the voice, the notes, the controls, the homes and the presets around them are
DeluQ's own. M24 is not made, approved or supported by Mutable Instruments or by Emilie Gillet, whose names, and the
module's, are used only to say truthfully where the code is from: here, in the notices at the top of the files, and in the
manual's line of credit. No screen, menu, preset or file has them.

| Source | Commit | License |
|---|---|---|
| github.com/pichenettes/eurorack, folder `plaits` | f4cfa7697095a28d292bff758beb51deb49b5a86 | MIT, Copyright Emilie Gillet, in each file's header |
| its submodule github.com/pichenettes/stmlib | e3bd7c9cc00e4364166f9905c0509b6ffd0535ec | MIT, `models/stmlib/LICENSE` |

Fetched and studied on 2026-12-26. Each file in `models/` keeps its header with the copyright and the license. DeluQ's own
files here are GPL-3.0-or-later; the MIT license allows both together. `m24_voice.cpp` follows the original's `voice.cc` and
`envelope.h` and says so.

## How `models/` is made

    git clone https://github.com/pichenettes/eurorack && cd eurorack && git checkout f4cfa76 && git submodule update --init stmlib
    python3 -I deluge/hosted/m24/make-models.py <that folder>            # writes models/
    python3 -I deluge/hosted/m24/make-models.py <that folder> --check    # says whether models/ is what it would write

`models/` is never edited by hand. `make-models.py` holds every change, and each must match its place exactly, so a later pin
that has changed one of them stops there and has to be looked at. What it does:

1. **The rate.** The original runs at 47872.34 Hz (it says 48000). M24 runs at 44100, without conversion: two constants and
   86 other places that count in samples or fractions of the rate, each with its reason in the script.
2. **What isn't shipped.** The speech model's word banks (its source says they were "extracted from various TI ROMs") and the
   reader for them; and the six-operator FM models with their 96 patches, of which 30 come from files named as a synthesizer
   maker's factory cartridges and the rest from collections without an author or license.
3. **One random sequence a voice.** The original has one for the whole program.
4. **A place to keep a chip's arpeggio**, so that it goes on from one voice to the next.
5. **Names.** Paths, include guards and namespaces are M24's.
6. **PLUCK's decay.** Each of the three strings checks its own energy before the limiter. If it loses less than
   0.5 % between successive five-second windows, it normalizes the DC blocker in the feedback path until the next
   strike. At full LENGTH the brightness crossfade can round above one, so the base of the dispersion filter's
   fractional power is bounded below by zero.

The blocker's response is `(1 - z^-1) / (1 - p z^-1)`, with `p = 1 - 20 / kSampleRate`. It can amplify by
`2 / (1 + p)`. On STEEL WIRE, key 66 at velocity 55, the gain around the loop at 368.5 Hz is
`1.00018908 × 0.99986474 × 0.99997039 = 1.00002418` (blocker, lowpass, linear interpolation). Dispersion is allpass.
Multiplying the feedback by `(1 + p) / 2` brings that to 0.99979803. Monitoring the loop catches growing overtones
too. The two windows preserve the first ten seconds and let a normally decaying string keep its original sound.
An exceptionally slow fall of less than about 0.0044 dB/s can also trigger the correction.

Left as they are though their origin is not spelled out: bank C and D of the WAVES model, part of which the source's script
takes from `waves.bin`, which it says are "shruthi/ambika/braids" waves (the same author's earlier instruments, open source as
well); and small tables of vowels and consonants for VOWELS.

## How near it is

Before M24 was built, the 44.1 kHz version of every model was measured against the original, at three settings each: pitch
within 0.33 cents, the time to fall 60 dB within 3.7 % (a long, stiff string 6.8 %), third octaves from 50 Hz to 10 kHz within
0.46 dB on average. The formant model's second output reaches 11 kHz where the original's reaches 12, and above 10 kHz five
models differ by 2 to 4 dB at bright settings.

M24's bare voice against that version, all 21 models at two settings, 2.4 s with a note of half a second: **the same to the
original's 16 bits**, sample by sample. The one exception is SWARM where the original clips at its 16 bits; M24 has room above.
`m24_tests.cpp` keeps the original's levels, in three stretches of each, and holds the voice to them within 0.05 dB.

## What is DeluQ's

- **The gate and envelope** go on from the original's struck note, which is what SUSTAIN at 0, ATTACK off and DARKEN at 50 %
  give, with an attack, a sustain and a release.
- **Up to eight voices**, one voice with ties and glide, stealing with a fade of 3 ms beside the new note, bend, pedal, choke.
- **The homes** (`m24_labels.h`) are from the design (Dex f2h0bqs3): the settings of the listening clips Eric liked on
  2026-12-26. He heard the 32 presets, and a piece with nine of them, the same day: "sound good".
- **Even loudness:** a factor a model (`kTrim`), so that a note of each home has the same loudest 400 ms by BS.1770's weighting:
  -19 LUFS at velocity 100 as the voice gives it, a mean of three keys; kick -14, snare -16.5, hat -24, as DRUM's are. The
  presets' LEVEL does the same for theirs. Within 1 dB, by `m24_tests.cpp`.

## Numbers that must not change

A record, a clip's param and automation hold a model by its **number**, 1 to 63 (`m24_labels.h`). The numbers are the
source's order. 3, 4 and 5 are kept for the three FM sets. A number this build can't play sounds as another model and is
saved as it was read. Where a model stands on the map is only the order of the table.

A change to the sound that moves the pinned hashes (`m24_tests.cpp` and `deluge/tests/unit/parameters/m24_hosted_tests.cpp`)
changes songs that are saved: say so in the pull request, and raise `kSoundRevision`.

## What it costs

Million instructions for a second of one voice, armhf (`-O3 -mtune=cortex-a53`), its key struck every half second, counted under
qemu-user one instruction at a time (`-one-insn-per-tb -d exec,nochain`), `m24_count <preset> 1 1` less `m24_count <preset> 1
0`, on 2026-12-26:

| Model | | Model | | Model | |
|---|---|---|---|---|---|
| CHIP | 12.1 | VOWELS | 21.6 | FORMANT | 24.1 |
| FOLD | 17.0 | FM | 22.1 | SNARE | 24.7 |
| HAT | 17.9 | WAVES | 22.4 | PARTIALS | 26.2 |
| FILTER | 19.8 | KICK | 22.8 | PLUCK | 26.6 |
| DUO | 20.0 | SWARM | 23.2 | STRINGS | 27.2 |
| TERRAIN | 20.1 | CHORDS | 23.5 | BELL | 29.2 |
| NOISE | 21.3 | PHASE | 23.9 | DUST | 33.0 |

DRUM is 3.6 to 10.4 a voice, RXL 4.6 to 8.4, MINI 11.5: **a voice of M24 costs up to nine times one of theirs.**

These are counts, not time. The bare models were timed on the board, on 2026-12-26 with the engine
stopped: 0.64 to 2.44 % of one core a voice, a mean of four settings. Their code was counted too, as these were and at the
presets' settings. Time scaled by count gives an estimate of the dearest chords, eight voices at once:

| Eight voices of | Bare, as timed on the board | Counted, bare x 8 | Counted, M24 | M24, estimated |
|---|---|---|---|---|
| DUST | 18.1 % of a core | 198 | 256 | **23 %** |
| PLUCK | 18.9 % | 175 | 206 | 22 % |
| PARTIALS | 19.5 % | 183 | 202 | 22 % |
| BELL | 17.9 % | 197 | 226 | 21 % |

**Timed on the board** on 2026-12-26, the engine stopped, core 2, blocks of 32 frames, eight keys struck every half second for
4 s, each of the 32 presets with eight voices: 6.8 to 22.0 % of a core, 14.7 % on average. The dearest are STEEL WIRE (PLUCK) 22.0,
RAIN (DUST) 21.2, PIPES 20.3 and SOFT KEYS (PARTIALS) 20.1, and SMALL BELL 18.8. The longest block, which holds the strike of all
eight, took 0.30 ms of a period's 0.73 (STEEL WIRE), and 0.28 for ARCADE, whose notes each start with a block of their own. So the
estimate was close, and a little high.

What M24 puts around a model (its envelope, the outputs' mix, the highpass, the sum) is 2.5 to 6 million a voice, 8 for DUST, whose
many random numbers each come from the thread's own store. That is 15 to 35 % on most; CHIP, the cheapest, has half its cost again.

On a PC, eight keys struck and stolen four times a second with the model changing, all 32 presets, 44032 blocks of 128 frames:
none late by processor time (the longest 0.9 of 2.9 ms). A chord of eight that steals eight voices fades the old ones in the same
moment, so the block it falls in costs the most.

**Memory:** 17 KB a voice, the most any model needs (DUST's diffuser, PLUCK's three strings), so 138 KB for a sound with its
eight. It is part of the engine, which is made when a sound becomes an M24 and freed with it, never in the audio routine. A kit
with an M24 in each of 16 rows has 2.2 MB.

## The files

- `m24_hosted.*`: the engine behind `hosted::Engine`: notes, controls, settings, the record, the presets.
- `m24_voice.*`: one voice. `m24_labels.h`: the map, its words and the homes. `models/`, `make-models.py`: above.
- `m24_tests.cpp`, `run.sh`: the tests with plain g++, about half a minute. `armhf.sh`: the same for the board's CPU, and
  `m24_count.cpp`, the cost counter.
- `scripts/m24-presets.py` writes the card's files from the preset table.
