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
  2026-12-26. SUSTAIN, ATTACK and all of VOWELS are proposals nobody has listened to.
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

COSTS

**Memory:** 17 KB a voice, the most any model needs (DUST's diffuser, PLUCK's three strings), so 138 KB for a sound with its
eight. It is part of the engine, which is made when a sound becomes an M24 and freed with it, never in the audio routine. A kit
with an M24 in each of 16 rows has 2.2 MB.

## The files

- `m24_hosted.*`: the engine behind `hosted::Engine`: notes, controls, settings, the record, the presets.
- `m24_voice.*`: one voice. `m24_labels.h`: the map, its words and the homes. `models/`, `make-models.py`: above.
- `m24_tests.cpp`, `run.sh`: the tests with plain g++, about half a minute. `armhf.sh`: the same for the board's CPU, and
  `m24_count.cpp`, the cost counter.
- `scripts/m24-presets.py` writes the card's files from the preset table.
