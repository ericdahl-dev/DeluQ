# Hosted engines

A hosted engine is a whole synth that is not the Deluge's own: it takes notes, bends and params, picks its own voices
and renders a block. A Sound with one plays through it, then through the Deluge's effects.

- `fm1-8p/`: Eric's fm1-8p, vendored unchanged at the commit in `fm1-8p/PIN.md` (GPL-3.0-or-later). In menus: FM1-8P.
- Live controls: each engine has up to eight things a player turns and automates (`Engine::controlInfo` and on,
  `control_curves.h` for the curves, `control_text.h` for the texts). The Deluge keeps them as eight ordinary params; the names, ranges and texts are
  the engine's. A control nobody has set plays the record's own value (`Slot::kUnset`).
- `gate/`: the no-sound gate. Each of the 32 factory tones plays one script at 4 voices; the bytes must hash to what
  fm1-8p's own tree gives, built its own way (`gate-reference.sh`). Run by ParameterTests (`Fm18pGate`), on x86 and
  as armhf.

Nothing here is upstream Deluge code, so none of it is part of the engine patch series (docs/adr/0006).

## Numbers for a host

`numbered_values.h` has a number for everything a program that hosts the synths, such as the DeluQ plugin in Ableton Live, can set on
them: the **eight knobs**, which all six synths share, and every **numbered value** of each synth's record. It is plain data with a few
small functions, and changes nothing in the engines. DeluQ itself doesn't use it yet; a song names the eight `hostedControl1` to `8`.

| Numbers | For |
|---|---|
| 10001 to 10008 | The eight knobs. The rest up to 10999 is for what else all synths come to share |
| 11000, 12000, 13000, 14000, 15000, 16000, each to 999 on | FM1-8P (59 values), 303 (12), MINI (29), DRUM (19), RXL (26), M24 (16) |
| 17000 to 39999 | Synths to come, 1000 each |
| 40000 to 49999 | What a Sound has around its synth: filters, envelopes, modulation, effects |
| 50000 to 59999 | The Deluge's own synths. The DeluQ plugin doesn't offer them |
| 60000 to 99999 | Free. Never more or fewer than five digits: `vst3Id()` relies on it |

**The rule.** A host stores automation by number, as places from 0 to 1. So, once a number is released:

- it keeps its meaning, its range and, for a knob, the curve between a place and a value. The number of choices of a knob (WAVE's 2,
  CHORUS's 4, MODEL's 64) stays too: one more would move all the others;
- it is never taken away or given to something else. A value a synth no longer has leaves a hole;
- its name, its group and its choices' names may be improved.

**To add one:** add the param at the end of the engine's `Param` and of its record, as always; add its row at the end of the synth's
table in `numbered_values.h`, numbered by the param; add its line to `kReleased` in
`deluge/tests/unit/parameters/numbered_values_tests.cpp`. Those tests fail for a number that changed, is used twice or is missing, and
for a knob's changed curve. **A value that needs a wider range or one more choice gets a new number**, and the old one goes on working.
A new synth gets the next thousand and goes at the end of `kSynths`.

A numbered value is set and read with `write()` and `read()`, which use `Engine::setParam()` or, where the engine has the value on a page,
`setSetting()`. It is the record's value, so the record stays the source of truth: `save()` has it, and `load()` brings it back. Under a
knob that is set it isn't heard until the knob is let go of. An editor should therefore offer what lies under a knob (`Value::knob`) once,
as the knob. How a host's 0 to 1 runs over the range of a value that isn't under a knob is not settled: the first editor that offers it
to a host decides, writes it into the list, and then it is fixed too.

Not in the list: M24's param 16, which notes what settings were set by hand; and the *way* of OSC MIX, which is a fade over two values of
the record (11043 and 11015) and exists only as a knob.

### What a plugin does with the eight

**The parameters.** One for each knob, continuous from 0 to 1, without steps on every synth, since a host may ask for the steps once only.
In JUCE the ID is the number in digits, `"10001"`; the VST3 number that a set then holds is `vst3Id()`. The name is always "Knob 1" to
"Knob 8" (`kKnobNames`): Live writes a parameter's name into the set beside its number, and it is reported to miss names that change
while a set loads. A lane called CUTOFF that moves PITCH would be worse than a plain name. The text of the value says what it is,
`knobText()`: "CUTOFF 442 Hz". The default is 0.5, on every synth.

They come first, and in version 1 they are the only ones: Live shows a plugin's parameters by itself only up to 64. The trial builds had
134 others, the Sound's own, known by words (`volume`, `lpf_freq`) and not by numbers of this list. No number of five digits gives the
VST3 number of any of them, so one that is offered again can keep its word, and with it what a set holds for it.

**Places.** `positionOf()` makes a host's value into the position that `setControl()` takes, and `hostValueOf()` goes back; any value of any
preset survives the way there and back. The engine makes its own steps of a position.

**Unset.** A parameter can't say that nobody has turned it, so the plugin keeps that beside the value, for each knob: *set* or not, the
value, and what it last told the host. An unset knob shows the host the place of the preset's own value, `hostValueOf(patchPosition())`,
and the engine plays the record.

| What happens | What the plugin does |
|---|---|
| The host gives a value (JUCE: `setValue()`) and the knob is set | Takes it |
| The same, unset, and within 0.000001 of what the host was last told | Nothing: it plays that already |
| The same, unset, and as near to what it was told *before* that, within half a second of the last telling | Takes it for an echo, once for each telling: stays unset and tells the host again. Live is reported to send back values already replaced |
| The same, unset, any other value | Takes it, and the knob is set |
| The player turns it in the window | Set, with that value, even if it is the preset's; told to the host inside a gesture |
| The player lets go of it (double-click) | Unset; the preset's place told to the host inside a gesture |
| Another preset or synth is loaded, or a set | All unset but those the sound brings itself (`hostedControl1` to `8` in its XML); all eight places told, without a gesture, those that changed |
| MODEL is moved on M24 in the window | The other seven unset, as `Engine::places()` asks, and told |
| MODEL is moved on M24 by the host | None unset. What unset ones stand at has changed: told once MODEL has rested for half a second |

To *tell* is to change the stored value and then `sendValueChangedMessageToListeners()`, never `setValueNotifyingHost()`, which goes through
`setValue()` and would look like the host. In `setStateInformation()` the values must be right before it returns: the wrapper reads them
right after it, and tells the host nothing meanwhile.

**The audio thread** reads each knob as one atomic word with the value, the flag and the count of sounds loaded so far, so that a value never
arrives without its flag, nor one of the next sound while the last still plays: words of another sound than the one that plays wait. Before
each render it gives the eight to `Slot::applyControls()`: `positionOf(value)`, or `Slot::kUnset`, which lets go. It never writes back.

**Questions** (names, texts, places, what is idle) go to a second engine on the message thread, of the same kind, with the same record and
the same knobs set, never rendered. The one that plays is the audio thread's alone.

**Saving:** set knobs as `hostedControl1` to `8`, unset ones not at all, which is how a preset or a song has them. No flags of its own.

## The 303

`bass303/open303_hosted.*` is Open303 as fm1-x0x ported it (`bass303/open303/`, vendored unchanged, GPL-3.0-only:
a build with it is GPL-3.0-only as a whole) behind the same seam: `Kind::BASS_303`, saved as `hostedEngine="303"`,
in menus 303. One voice; accent from velocity 100 up, slide from overlapping notes. `bass303/PIN.md` says where it
comes from. `bass303/run.sh` builds and runs the voice's own tests with plain g++, without the firmware;
`bass303_hosted.*`, DeluQ's own first voice, is only in those tests, as a second voice the same tests judge.

## RXL

`rxl/` is the second drum synth, beside DRUM, for metal, FM and click attacks: `Kind::RXL`, saved as
`hostedEngine="rxl"`, in menus RXL. Its voices come from the LXR-02 firmware published by Erica Synths, modified;
GPL-3.0-only, so a build with it is GPL-3.0-only as a whole. `rxl/PIN.md` says from what commit, what was changed and
what was left out, and `rxl/run.sh` builds and runs the voice's own tests with plain g++.

## M24

`m24/` is many sound models in one synth: `Kind::M24`, saved as `hostedEngine="m24"`, in menus M24. The models are open source
by Emilie Gillet (MIT), changed for our rate by `m24/make-models.py`; `m24/PIN.md` says from what commits, what was changed
and what was left out, and `m24/run.sh` builds and runs its tests with plain g++.

It is the first engine whose first control is a **map** (`Engine::places()` and on): a control that chooses one of many named
models in groups. A model comes with a home sound, so an unset control's position depends on the model chosen
(`releaseControl()`, `patchPosition()`, `settingHome()`), and a screen says which model it asks about (`look()`,
`Slot::Look`).

## HAZE

`haze/` is no engine but an effect: one texture effect for the song, which every track can send to (engine patches 0082 and 0083). Its
grains, delay and reverb are open source by Emilie Gillet (MIT), changed; `haze/PIN.md` says from what commits, what was changed and
what was left out, how it is wired and what it costs, and `haze/run.sh` builds and runs its tests with plain g++.
