# FM-1 firmware engines as soft synths in DeluQ

Date: 2026-12-13. Research only: no code changed in DeluQ.

The question (Eric, 2026-12-12): can the synth engines from select M-VAVE FM-1 firmwares run inside DeluQ as soft
synths (instruments), alongside the Deluge's own engines? This note answers the ticket's questions and ends with a
go/no-go for each engine and a proposed first slice.

## Summary

Yes for **fm1-8p**, and later probably for **Scintilla**. Not yet for FM-106, PROPHET or CS-1.

- fm1-8p is Eric's own code under GPL-3.0-or-later. It is the cleanest engine of the five, and it is cheap:
  - It has no SDK or hardware headers, no heap and no globals, and it uses integer math only.
  - Its sample rate is set at init, and it takes any block size.
  - On the devvm's x86 CPU, eight voices on the full patch cost under 1% of a core. An estimate for the UNO Q's A53
    is 3-10% of a core; it still has to be measured on the board.
- The best route for a first slice is a new oscillator type added by an engine patch, modeled on the Deluge's own DX7
  oscillator:
  - each Deluge voice runs a one-voice fm1-8p engine;
  - the Deluge keeps voice allocation, the mixer, effects, song files and the audio thread;
  - no new thread is needed.
- The open decision for Eric is the patch data. fm1-8p ships Roland's 32 JX-8P factory tones (fm1-8p #75).
  - DeluQ is public. Whether those tones ship in DeluQ too is his call.
  - The first slice doesn't need them: it can play fm1-8p's own INIT sound.

## Sources

- fm1-8p: `~/Projects/fm1-8p` at 5c76a7b (github.com/ericdahl-dev/fm1-8p, public).
- fm1-dock: `~/Projects/fm1-8p-ref/fm1-dock` at 53e16c3 (github.com/joakimeriksson/fm1-dock). Its `LICENSING.md`
  gives the authorship and license of every module.
- The modules' upstream repositories: their license fields and READMEs, read through the GitHub API on 2026-12-13.
- DeluQ itself at master 880094a: `deluge/src`, the host layer, ADRs 0002, 0003, 0006 and 0007, and the Push 2 UX
  spec `docs/push2-ux-spec.md` (Dex 871cta94).
- One measurement: fm1-8p's own benchmark (`make bench`, `host/bench.c`), built and run in deluge-host on the devvm
  (Intel i7-10700T). Nothing was built or run on the board.

## 1. Candidates, source and licenses

DeluQ is GPL-3.0 (its `LICENSE`). The Deluge firmware's files are GPL-3.0-or-later (for example
`deluge/src/deluge/processing/sound/sound.cpp:8`). GPL-3.0-only code combines with GPL-3.0-or-later code, and a DeluQ
build containing it is then distributed under GPL-3.0-only. That suits DeluQ, which already ships under GPL-3.0. All
five candidates have public source.

| Engine | Upstream | License | Compatible with DeluQ | Third-party code inside |
|---|---|---|---|---|
| fm1-8p (JX-8P style) | ericdahl-dev/fm1-8p (Eric) | GPL-3.0-or-later (README, `LICENSE`) | Yes | None in the engine |
| FM-106 (Juno-106 style) | PatttF/fm-106, in fm1-dock at db59d58 | GPL-3.0-only | Yes | DSP "after" ultramaster_kr106, GPL-3.0 (its GitHub license) |
| PROPHET (Prophet-5 style) | keremimo/melodee at e9b07b4 | GPL-3.0-only | Yes | Melodee's own engine and tables |
| Scintilla (Elka Synthex) | joakimeriksson/scintilla-fm1 | GPL-3.0-only | Yes | Ports synthex-web, in joakimeriksson/ai-smarthome, BSD-2-Clause |
| CS-1 (CS-80 style) | twochannels/CS-1 0.3.2 at 4e0ebe3 | GPL-3.0-only | Yes | Oscillators, clip and filter after Felucca's dsp.c, GPL-3.0-only |

The code licenses are not the obstacle. The factory sounds and the names are.

### Factory sounds and trademarks

| Engine | Factory sounds | Rights stated |
|---|---|---|
| fm1-8p | Roland's 32 JX-8P factory tones and their names, from a SysEx dump (`data/jx8p-factory-1-32.syx`, `docs/patches.md:1-34`) | None. `docs/patches.md` says "License: none is stated". Eric decided in fm1-8p #75 (2026-11-10) to ship the patch data and names only, with no logos or panel art, and to keep the README disclaimer ("not affiliated with or endorsed by Roland or M-VAVE", README.md:4-5). |
| FM-106 | 128 presets "decoded from Juno-106 SysEx library" (`fm106_presets.h:2`): Roland's factory sounds | None found |
| PROPHET | INIT and eight of the module's own patches. Sequential's factory programs are deliberately left out; a player sends their own bank (`LICENSING.md`, PROPHET row). | Clean |
| Scintilla | 80 patches with values "decoded from the Synthex's own EPROMs" by synthex-web (scintilla-fm1 README), corrected by ear | None for Elka's data |
| CS-1 | 58 tones read from the CS-80 owner's manual's charts (Yamaha), plus sounds converted from Arturia CS-80 V presets (`tools/arturia_convert.py`) | None; two sources of provenance risk |

The engines themselves are clean-room style emulations with their own code. The factory sounds are the original
makers' data. A decision for fm1-8p's own firmware does not automatically carry over to DeluQ, a separate public
project. **Decision for Eric:** whether DeluQ ships fm1-8p's JX-8P tones, as fm1-8p does, or only fm1-8p's own sounds
plus a way for a player to load their own SysEx.

The model names (Juno-106, Prophet-5, CS-80, JX-8P, Synthex) are other companies' trademarks. If DeluQ uses them, it
should do so only to describe a sound ("JX-8P style"), never as product names, and carry the same disclaimer fm1-8p
does.

## 2. Engine interfaces

| | fm1-8p | Scintilla | CS-1 | FM-106 | PROPHET |
|---|---|---|---|---|---|
| Arithmetic | Fixed point (Q8.24 mix, Q1.30 gain); `make check-float-free` proves it has no float | Fixed point (Q20 audio, Q30 envelopes) | Fixed point Q15 | Q15; float in the insert effects | fp32 throughout |
| Output | int16, interleaved stereo, written | Q15 stereo, added into `out` | Q15 stereo | Q15 stereo | Mono, copied to both channels |
| Sample rate | Set at init, 8-192 kHz (`fm1_8p.h:115-123`) | Fixed 44,100 (`sc_fixed.h:15`), tables generated for it | Fixed 44,100 | Fixed 44,100 | Fixed 44,100, baked into generated tables |
| Block size | Any; output identical whatever the block (`docs/fixed-point.md:598-602`) | Up to 256 frames | Hard-wired to 256, `n` ignored | 256 only | 256, in 32-frame control blocks |
| Voices | Up to 8, its own allocator | 2 layers x 8 | 8 x 2 channels | 6 | 8 (5 on one core) |
| Platform calls in the DSP | None | None; reentrant, events queued | `fm1_ticks`, the second core's worker | IRQ off/on, `fm1_ticks`, the second core's worker; arpeggiator and sequencer mixed in | Needs the module's track, voice and allocator types; ELF-only `section` attributes |
| Memory | Caller-owned `fm_engine`, about 6.1 KiB; about 10 KB of const tables | About 21 KB per render lane, 64 KB reverb (optional) | 49,152-sample delay plus reverb tanks | 4096-entry tables, 4096-sample effects buffer | Float tables |
| Parameters | 57 integer params, stable IDs, units in names (ms, permille, cents); `fm_param_info_get()` gives name, range, default | `sc_patch_t`, 620 bytes of Q16 fields | `patch_t`; 128-byte user slots | `p[66]` per preset | Native Prophet-5 Rev 4 patch, 133 bytes |
| Off-device build | Yes: `make` renders MIDI to WAV, `make bench` times it | Upstream has `host/sc_render.c` | Upstream has `tests/host.c` | Upstream README describes a host mode | None found |

All five render at 44.1 kHz or can be set to it, which is the Deluge's own rate (`kSampleRate = 44100`,
`definitions_cxx.hpp:1061`). None needs resampling.

fm1-8p's API is the smallest: `fm_engine_init`, `fm_engine_note_on`/`note_off`, `fm_engine_controller`,
`fm_engine_pitch_bend`, `fm_engine_set_param` and `fm_engine_render` (`engine/fm1_8p.h`). It isn't thread-safe: every
call must come from one context, with MIDI events applied between blocks (`fm1_8p.h:21-24`). The Deluge's audio
routine is that context.

## 3. Integrating into DeluQ

How the Deluge renders today:
- `AudioEngine::routine()` (`audio_engine.cpp:1613`) sizes each render: up to 128 frames, usually a multiple of 4.
- It calls `Song::renderAudio`, which asks every `Output` to add its sound into a shared q31 stereo buffer.
- A `SoundInstrument` renders its voices through `Sound::render` and `Voice::render`.
- Each `Sound` has two `Source`s with an `OscType`.

There are three routes.

### Route A1: a new oscillator type (an engine patch, modeled on DX7)

The Deluge already hosts one foreign engine this way:
- `OscType::DX7` keeps a `DxPatch` per source (`source.cpp:344`, `ensureDxPatch()`);
- each Deluge voice computes its own DX7 voice into the oscillator buffer (`voice.cpp:2673-2683`, `dxVoice->compute`);
- the patch is saved in the song (`sound.cpp`, the `dx7patch` element).

An fm1-8p oscillator would work the same way:
- each Deluge voice owns a one-voice `fm_engine` (about 6 KiB, mostly the chorus line);
- `fm_engine_render` fills the oscillator buffer, scaled from int16 to q31.

What it gets for free:
- voice allocation, culling and the CPU limits;
- the Deluge's mixer, effects and sends;
- every view's notes and clips;
- song files, through the Sound's reader and writer;
- the audio thread's rules, because it runs inside the routine like any oscillator.

What it costs:
- Two envelopes: fm1-8p's amp envelope sits inside the Deluge's. Set the Deluge's to an instant attack and full
  sustain for this oscillator type, and leave the shaping to fm1-8p.
- fm1-8p's chorus is stereo and per instrument; in each one-voice engine it should be off.
- fm1-8p's 57 parameters are not Deluge params, so there is no automation and no step locks until a later slice
  maps them.

The patch touches:
- the `OscType` enum (`definitions_cxx.hpp:359`) and its string conversions (`util/functions.cpp:689`, `:735`);
- `Source`;
- a branch in `Voice::renderBasicSource` (around `voice.cpp:2663`) and in voice start (around `:756`);
- the Sound's read and write;
- the osc-type menu.

This is the same size as engine patch 0003. It follows ADR 0006's "patch a seam, not a feature".

### Route A2: a new instrument type (an engine patch, large)

This would be a new `OutputType` and a `MelodicInstrument` subclass whose `renderOutput` calls the engine's own
polyphonic render. It fits a whole-instrument engine best and keeps the engine's own voice allocation and chorus. It
is far too big for a first slice:
- the code has 77 `case OutputType::` sites, and 39 files mention `MIDI_OUT`;
- the instrument read chain in `Song::readFromFile` (`song.cpp:2032-2121`) and the clip's output reference
  (`instrument_clip.cpp`) both change;
- every view that creates or switches instruments changes too.

It also degrades worst on a real Deluge. An unknown element among the instruments is skipped (`song.cpp:2117`), so
the instrument vanishes, and its clips are left pointing at nothing. I didn't check what a Deluge does then.

### Route B: host-side, fed by the Deluge's MIDI-out track

A MIDI track would send notes out of the firmware. The host layer would play them on fm1-8p and mix its audio into
the output. This needs no engine patch, but it is not ready and loses the most:
- **MIDI out doesn't drain in the running product yet.** It is queued for the MIDI and gate timer's interrupt, which
  only the stepped test clock dispatches today. The real-clock timer thread is Dex pv7czb8k, open. Only tests hold
  the serial ports module's MIDI plug.
- **Mixing needs a new real-time renderer.**
  - On the ALSA thread (SCHED_FIFO 80, 32-frame periods, `host_audio_alsa.cpp:53-90`), it would put a second engine
    where a missed period is an underrun.
  - On the firmware thread, it would need a seam after `renderAudio`.
  - ADR 0002 keeps interrupt work off the ALSA thread. ADR 0007 keeps both audio threads untouched apart from relaxed
    atomics.
- **Nothing of the synth is in the song.** Its sound would live outside the song file, and its parameters outside
  the Deluge's param model.

### How its parameters show on the Push and HDMI

The UX spec (`docs/push2-ux-spec.md` 6.1-6.3) builds the eight-encoder banks from the engine-state snapshot (Dex
j0qwaow4), keyed by target type and named by `params::getParamDisplayName()`. Edits go through the parameter-edit seam
(engine patch 0002), which needs the parameter in the Deluge's `ParamManager` and AutoParam model. The HDMI output
follows the Push from the same snapshot (spec section 10).

Two paths follow from that:
- **Slice 1:** no new bank. The oscillator type is picked in the sound editor, like DX7. fm1-8p plays one built-in
  patch, or a patch chosen by number.
- **Later:** a "fm1-8p" device bank table of the 57 parameters by their stable IDs, in pages of eight. It needs a
  command path to `fm_engine_set_param` on the audio thread, queued and applied between blocks as fm1-8p requires.
  Mapping them onto Deluge params, which would give automation and step locks, is a larger engine patch. It is worth
  doing only if the engine proves itself.

### How its patches save

ADR 0006's file policy (`docs/adr/0006-engine-patch-layer.md`, "Song files"):
- DeluQ fields are `deluq`-prefixed;
- no existing field changes meaning;
- `earliestCompatibleFirmware` never rises;
- a DeluQ song must still load on a real Deluge.

For route A1:
- The standard oscillator type stays a value a Deluge knows, for example `triangle`. An unknown type string already
  falls back to triangle (`functions.cpp:774`).
- A `deluqOscType="fm1-8p"` field says what it really is.
- The fm1-8p patch goes in a `deluqFm8p` element: its 57 values by stable ID, or one patch number in slice 1.

Engine patch 0003 (PR #27) found that an unknown *attribute* can be fatal. On `<macro>` it reaches
`FREEZE_WITH_ERROR("E365")` (`Deserializer.cpp:242`) in alpha and beta builds. So slice 1 must first find a place in
the oscillator's XML where the upstream reader skips unknown names. It must then test that a real Deluge's reader
loads the file, as 0003's `asADelugeReadsIt` test does.

## 4. Cost on the UNO Q

The board has a Qualcomm QRB2210 SoC: four Cortex-A53 cores at up to 2.0 GHz, running armhf here. The Deluge engine
uses about 5% of real time in the audio routine, with a worst call of 196-326 µs and 0 underruns (ADR 0007, ADR
0008).

fm1-8p's own benchmark, built in deluge-host and run on the devvm (Intel i7-10700T, `-O2`, 44.1 kHz, 256-frame
blocks), gives:

| Voices | Default patch, µs per block | Full patch (every modulation on), µs per block | Full patch, % of one core |
|---:|---:|---:|---:|
| 1 | 2.0 | 9.2 | 0.16 |
| 4 | 5.5 | 28.5 | 0.49 |
| 8 | 10.2 | 53.5 | 0.92 |

A 256-frame block is 5.8 ms. The cost is about 26-36 ns per voice and frame on the full patch.

Scaling to the A53 is an estimate only: an in-order core at a similar clock, running 32-bit code with `int64_t`
multiplies. With a 3-10x slowdown, eight voices on the full patch would take about 3-10% of one core. On top of the
Deluge's 5%, that fits comfortably. The device numbers in fm1-8p (`docs/device-test.md`: 24.8-31.7% of a block for
eight voices on the FM-1's 240 MHz core with no FPU) point the same way. The figure must still be measured on the
board before any song depends on it.

For route A1, the cost also counts toward the Deluge's own voice culling (`renderCost` and `numSamplesLimit`,
`audio_engine.cpp:132-135`). An fm1-8p voice must report a cost the culling understands, or a dense song could
overload the routine before culling notices.

### Audio-thread rules (ADR 0002, 0003, 0007)

Route A1 runs inside the audio routine on the firmware thread, like every oscillator, so it adds no thread. It must
still meet the rules every engine meets:
- no allocation and no locks while rendering;
- bounded work per call.

fm1-8p meets these by design: it has no heap, static tables and bounded loops. The only allocation is each voice's
`fm_engine`, which should come from the Deluge's own allocator when the voice starts, as `DxPatch` does.

### Builds

fm1-8p is C99 with no dependencies and no intrinsics, apart from `__attribute__((noinline))` behind `__GNUC__`.
- **armhf:** it builds with DeluQ's armhf toolchain (`cross/armhf.cmake`) as plain C.
- **Mac:** it should build with clang. The Mac build itself is still parked (Dex hwmrvprl: the firmware doesn't build
  64-bit yet).

Of the others, Scintilla would build as easily. PROPHET's `section(".ram_text...")` attributes need a change for
Mach-O.

## 5. Go/no-go per engine

| Engine | Verdict | Why |
|---|---|---|
| **fm1-8p** | **Go, first** | Eric owns it. Cleanest separation; rate- and block-agnostic; integer; cheap. Patch data is the one decision. |
| **Scintilla** | **Go, later** | Clean, reentrant, platform-free C at 44.1 kHz. GPL-3.0-only, and its source synthex-web is BSD-2-Clause. First get the author's view on shipping the EPROM-decoded Synthex patches, or ship without them. |
| CS-1 | No-go for now | Platform calls in the voice code and a fixed 256-frame block; its sounds come from Yamaha's charts and Arturia's presets. Possible later without them. |
| FM-106 | No-go for now | The engine calls IRQ and timer functions and has the arpeggiator and sequencer mixed in. Its 128 presets are Roland's Juno-106 factory sounds. Possible later without them. |
| PROPHET | No-go for now | The engine doesn't stand alone (it needs the module's track and voice types). It is float and mono. Its patch data is clean, so it is a fair candidate once Melodee offers a standalone engine. |

## 6. Proposed first slice

**Slice 0, measure (board, about 30 minutes).**
- Cross-build `fm1-8p-bench` for armhf in deluge-cross. It needs only a C compiler.
- Run it on the board under the board lock, with and without the headless engine running.
- Record the default and full-patch tables for 1-8 voices.
- This settles section 4's estimate before any engine work.

**Slice 1, fm1-8p as an oscillator type (engine patch 0005, one PR).**
- Vendor fm1-8p's `engine/` (about 6.1k lines, GPL-3.0-or-later) at a pinned commit, outside `deluge/src`, for
  example `deluge/vendor/fm1-8p/`, with a note of where it came from.
- Engine patch `0005-fm1-8p-oscillator`:
  - `OscType` gains the type;
  - each voice owns a one-voice `fm_engine` from the Deluge's allocator, with chorus off;
  - `Voice::renderBasicSource` fills the oscillator buffer from `fm_engine_render`;
  - note-on and note-off reach it from the voice;
  - one built-in patch: fm1-8p's INIT, or one of its own non-factory sounds.
- Song file: a `deluqOscType` field placed where a Deluge's reader skips unknown names, with the standard type left
  as triangle.
- Tests, written first:
  - a headless render of one note through the new type matches fm1-8p's own render of the same note, sample for
    sample after the q31 scaling;
  - a song round trip keeps the type;
  - a Deluge reading the file (0003's `asADelugeReadsIt`) loads it as triangle;
  - the patch layer's `check` passes.
- Measure the routine's load on the board with eight fm1-8p voices next to a Deluge song.

**Later slices, each its own ticket:**
- patch choice and an "fm1-8p" Push device bank of the 57 parameters (a queued command path to
  `fm_engine_set_param`);
- the factory patches, if Eric decides DeluQ ships them, or a SysEx loader if not;
- a cost the voice culling understands;
- Scintilla the same way.

Open questions for Eric:
1. Does DeluQ ship fm1-8p's 32 JX-8P factory tones, as fm1-8p does, or only fm1-8p's own sounds?
2. Should slice 0 (a board measurement) go in the board queue now, or wait for the current board lane to finish?
