# DeluQ against a real Deluge

How close DeluQ comes to the hardware: 42 clips that a real Deluge exported, exported again by DeluQ's build of the
engine and compared sample by sample.

## What is compared

- **The recordings:** 42 clip exports from a real Deluge on firmware 1.2.1, in
  [webluge](https://github.com/tamlyn/webluge) by tamlyn (GPL-3.0), folder `reference/1.2.1`, with the eight songs they
  were made from. They aren't in this repository, and neither are the songs.
- **DeluQ's side:** the same firmware command, the export of a song's clips, run in our build of the engine with the
  board's compiler options. It ran on a PC under an ARM emulator (qemu), offline.
- **What this doesn't say:** anything about sound cards, timing in real time, or the board itself. Firmware 1.2.1 is also
  older than the one DeluQ follows, so some clips differ because the firmware does. Nobody has listened to the pairs.

The figure is the difference: what is left when one is taken from the other, against the recording's level. -100 dB is a
hundred-thousandth of the recording's size.

## What came out, 2026-12-24

Upstream d064a9f, engine patches 0001 to 0018, notes sounding from their own render (below).

- **With 1.2.1's behavior put back in a throwaway build, 13 of the 18 clips that can be compared sample by sample are the
  recording exactly, every sample.** The other 5 differ by -87 dB or less, which we haven't traced. We have found nothing
  that is DeluQ's own doing.
- **As DeluQ is,** following newer firmware, those 18 differ by what the firmware changed since.
- **The other 24 are random by design** and never come out the same twice, on a Deluge either. Their levels are right: 22
  within 0.12 dB; the chorus's and the phaser's depend on where they start.

| Clip | Difference now, dB | Level, dB | With 1.2.1's behavior back, dB | Why it differs |
|---|---|---|---|---|
| Synth Engines: Engine DX7 Modern_000 | -108.3 | 0.00 | a last bit here and there | Newer firmware works out envelopes in floating point |
| Synth Engines: Engine DX7 MkI_001 | -108.3 | 0.00 | -112.5 | Newer firmware works out envelopes in floating point |
| Synth Engines: Engine FM_002 | -70.6 | 0.00 | every sample the same | Newer firmware works out envelopes in floating point, and one sweeps a modulator here |
| Synth Engines: Engine Wavetable_003 | -21.9 | +0.26 | -109.2 | The song's cable is stronger than a Deluge's menu goes; newer firmware holds it to the highest |
| Synth Engines: Engine Ringmod_004 | -108.7 | 0.00 | every sample the same | Newer firmware works out envelopes in floating point |
| FX: FX Delay Digital_000 | -104.1 | 0.00 | every sample the same | Newer firmware works out envelopes in floating point |
| FX: FX Delay Analog_001 | -105.3 | 0.00 | every sample the same | Newer firmware works out envelopes in floating point |
| FX: FX Chorus_002 | random | -1.66 | - | Random by design: its LFO runs on from whenever the song was loaded |
| FX: FX Stereo Chorus_003 | random | -0.05 | - | Random by design: its LFO runs on from whenever the song was loaded |
| FX: FX Phaser_004 | random | -0.90 | - | Random by design: its LFO runs on from whenever the song was loaded |
| FX: FX Compressor_005 | -23.7 | -0.07 | every sample the same | Newer firmware stops working on a silent synth sooner, so the compressor starts each later note from another state |
| FX: FX Bitcrush_006 | none | 0.00 | every sample the same | Newer firmware works out envelopes in floating point |
| FX: FX Decimation_007 | -108.4 | 0.00 | every sample the same | Newer firmware works out envelopes in floating point |
| FX: FX Wavefold_008 | -108.6 | 0.00 | every sample the same | Newer firmware works out envelopes in floating point |
| FX: FX Ladder 24dB_009 | -21.7 | -0.05 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff, swept here with resonance |
| FX: FX SVF Band_010 | -50.8 | 0.00 | every sample the same | The first note's first 16 ms, as the high-pass clip's; after that, envelopes in floating point |
| FX: FX HPF_011 | -29.0 | +0.01 | every sample the same | The first note's first 20 ms: newer firmware starts a voice's filters from a set state |
| FX: FX Dry_012 | -108.6 | 0.00 | every sample the same | Newer firmware works out envelopes in floating point |
| Synth Sub: SYNT1_000 | -49.3 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Sub: SYNT1_001 | -47.7 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Sub: SYNT1_002 | -53.8 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Sub: SYNT1_003 | -38.3 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Sub: SYNT1_004 | -49.3 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Sub: SYNT1_005 | random | -0.03 | - | Random by design: noise |
| Synth Sub: SYNT1_006 | -32.3 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Sub: SYNT1_007 | -48.5 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Rsb: Rich Saw Bass_000 | -44.1 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Rsb: Rich Saw Bass_001 | -47.4 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Synth Rsb: Rich Saw Bass_002 | random | -0.02 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff, automated here with resonance |
| Synth Rsb: Rich Saw Bass_003 | -57.2 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Kit 808: 000 TR-808_000 | -43.3 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Kit 808: 000 TR-808_001 | -38.6 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Kit 808: 000 TR-808_002 | -38.0 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Kit 808: 000 TR-808_003 | -48.2 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Kit 808: 000 TR-808_004 | -75.6 | 0.00 | - | Random by design: the 24 dB low-pass ladder puts noise on its cutoff |
| Samples: Reference Kit_000 | -138.6 | 0.00 | every sample the same | Nothing but the last bit of a few samples |
| Samples: Reference Kit_001 | random | +0.12 | - | Random by design: where time-stretch cuts |
| Samples: Reference Kit_002 | random | +0.04 | - | Random by design: where time-stretch cuts |
| Samples: Reference Kit_003 | -16.3 | +0.38 | every sample the same | 1.2.1's export never let the sidechain hit end, so the pad stays ducked on the recording |
| Samples: LOOP_004 | random | +0.06 | - | Random by design: where time-stretch cuts |
| Reverb Mutable: Reverb Mutable_000 | -11.0 | +0.79 | -87.0 | Newer firmware's Mutable reverb has its wobble at the right speed, another damping curve and a low-pass filter |
| Reverb Freeverb: Reverb Freeverb_000 | -86.6 | 0.00 | -86.9 | Newer firmware works out envelopes in floating point; the reverb is in floating point too |

## Why clips differ, and how we know

Each reason was tested: 1.2.1's behavior was put back, and the clip compared again (the fourth column).

- **Notes sound one render after they start,** on purpose, and still end on time ([note starts](note-starts.md)). It is in
  every synth, so the comparison leaves it out (`Voice::soundsAtOnce`, engine patch 0018); with upstream's way it
  alone makes a difference of about -41 dB, in the notes' ends. DeluQ plays as 1.2.1 does here, by default.
- **Envelopes** are worked out in floating point.
- **A patch cable's strength** is held to the menu's highest. The generated wavetable song asks for one and a half times
  that, which no Deluge can set.
- **A new voice's filters** start from a set state. 1.2.1's remembered the mode the voice last had, and faded from it.
- **A silent synth with a compressor** stops working sooner after its last note.
- **The clip export lets a sidechain hit end.** 1.2.1's didn't, so the pad stays ducked on the recording. Playing, it
  never did.
- **The Mutable reverb's** slow wobble runs at the speed it was meant to (it was 32 times slower), its damping knob has
  another curve, and it has a low-pass filter.
- **Random by design:** the 24 dB low-pass ladder puts noise on its own cutoff, and it is in the subtractive synths and the
  808 kit. That it is why those differ is from webluge's notes and the code, not tested here.

webluge runs 1.2.1 itself on a computer, and its author compared that with the same recordings. His notes say it matches
them exactly for DX7, FM, ring mod and most effects, -112 dB for the wavetable and -87 dB for both reverbs. Those are his
figures; we haven't run webluge.

The clips have no DX7 vibrato, so they say nothing about engine patch 0015.

## Very small numbers (flush-to-zero)

A processor can be told to round the very smallest floating-point numbers (denormals) to zero. DeluQ doesn't tell it to,
and neither does the Deluge's firmware: it is built with `-ffast-math`, but linked with `-nostartfiles`, which leaves out
the start-up file through which GCC would switch it on. In a firmware built from the same sources, the only instruction
that writes the setting is the interrupt handler's, putting back what it found. We can't see what the Deluge's boot
loader leaves there. (NEON instructions always flush, on both.)

Checked on 2026-12-24 with the board's build under qemu, with the setting forced on and off: the demo song's 40 s render
is the same to the bit, and all 42 clips here are as expected either way, with the same figures except for the three
that are random by design (chorus, stereo chorus and phaser), which moved by 0.4 dB or less.

## To run it again

After an upstream sync, with webluge's `reference/1.2.1` folder somewhere outside the repository:

    docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -v <recordings>:/recordings:ro -e RECORDINGS=/recordings \
      -v $PWD:/src -w /src deluge-cross sh scripts/hardware-compare.sh
    python3 -I scripts/hardware-compare.py docs/benchmarks/hardware-compare.tsv <recordings> deluge/build-compare/exports

- `hardware-compare.tsv` says, for each clip, the most it may differ and why. A clip that differs more, or is off in level,
  is named, and the command fails: something has changed since. One that comes much closer is named too, since its reason
  may be gone.
- A clip's first render, 32 samples, is judged apart: "first 32 samples differ" stands beside the verdict and doesn't change
  it. How much of a sound already playing gets into a file depends on when the recorder started. The Deluge's Freeverb clip
  has one sample and then skips 31, and that one sample made the whole clip read -58.5 dB on 2026-12-24, when our exports of the
  two reverb clips began to start a render earlier. The sound was the same in every sample.
- The export plays notes as 1.2.1 does, from the render they start in (`Voice::soundsAtOnce`, engine patch 0018).
  Otherwise the later start would hide everything smaller. DeluQ plays so too, by default. `NOTES_AT_ONCE=0` exports upstream's way:
  20 of the 42 clips then differ more than expected (2026-12-25), so the comparison needs it on.
- [Whole periods](render-lengths.md) don't reach the export, which always renders 32 samples at a time. Exported with them on
  and off, 39 of the 42 clips had every sample the same; the other three have an LFO that runs on from when the song was
  loaded. The script turns them off all the same (`WHOLE_PERIODS=1` for on). It sets both, so the engine's defaults don't
  change the comparison.
- A clip that is random by design is held only to its level.
