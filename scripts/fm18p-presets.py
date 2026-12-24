#!/usr/bin/env python3
"""The 32 FM1-8P factory tones as Deluge synth presets on the card, made from the vendored engine's own records.

  fm18p-presets.py          writes deluge/tests/unit/headless/card/SYNTHS/FM1-8P/Tnn NAME.XML, one a tone, and removes
                            Tnn *.XML files there that are no longer made (a tone renamed at a new pin)
  fm18p-presets.py --check  writes nothing; exit 1, naming each file, if the folder isn't what it would write

The source is deluge/hosted/fm1-8p/tests/vectors/records.txt (factory-01 to factory-32: the JX-8P's factory tones as
fm1-8p converted them), so moving the pin (deluge/hosted/fm1-8p/PIN.md) and running this remakes them. Each preset is
a synth played by the hosted engine (hostedEngine="fm1-8p", engine patch 0019) with the tone's record as hex, the
engine's sound revision and the voice count. Its mode is the Deluge's FM mode, as for every hosted sound; the FM part
is one sine carrier with both modulators and the feedback at nothing, which is what a real Deluge plays for the file.
The volume and effects are a new synth's.
Checked by scripts/fm18p-presets-test.sh and by HeadlessTests (Fm18pPresets), which loads and plays every one.
fm1-8p is not affiliated with or endorsed by Roland or M-VAVE.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RECORDS = os.path.join(ROOT, "deluge/hosted/fm1-8p/tests/vectors/records.txt")
HEADER = os.path.join(ROOT, "deluge/hosted/fm1-8p/engine/fm1_8p.h")
FOLDER = os.path.join(ROOT, "deluge/tests/unit/headless/card/SYNTHS/FM1-8P")
VOICES = 6  # hosted::Fm18p::kVoices

PRESET = """<?xml version="1.0" encoding="UTF-8"?>
<sound
	firmwareVersion="c1.4.0"
	earliestCompatibleFirmware="4.1.0-alpha"
	polyphonic="poly"
	voicePriority="1"
	mode="fm"
	hostedEngine="fm1-8p"
	hostedRecord="{record}"
	hostedSoundRevision="{revision}"
	hostedVoices="{voices}"
	lpfMode="24dB"
	modFXType="none">
	<osc1 type="sine" transpose="0" cents="0" retrigPhase="-1" />
	<osc2 type="sine" transpose="0" cents="0" retrigPhase="-1" />
	<unison num="1" detune="8" />
	<defaultParams
		portamento="0x80000000"
		oscAVolume="0x7FFFFFFF"
		oscBVolume="0x80000000"
		noiseVolume="0x80000000"
		modulator1Amount="0x80000000"
		modulator2Amount="0x80000000"
		carrier1Feedback="0x80000000"
		carrier2Feedback="0x80000000"
		volume="0x4CCCCCA8"
		pan="0x00000000"
		lpfFrequency="0x7FFFFFFF"
		lpfResonance="0x80000000"
		hpfFrequency="0x80000000"
		hpfResonance="0x80000000"
		modFXDepth="0x80000000"
		delayFeedback="0x80000000"
		reverbAmount="0x80000000"
		sampleRateReduction="0x80000000"
		bitCrush="0x80000000"
		waveFold="0x80000000">
		<envelope1 attack="0x80000000" decay="0xE6666654" sustain="0x7FFFFFFF" release="0x80000000" />
	</defaultParams>
</sound>
"""


def safe_name(name):
    """As hosted::sanitizeName: A-Z, a-z, 0-9, space, '-' and '_' stay, anything else is '_'."""
    name = re.sub(r"[^A-Za-z0-9 _-]", "_", name.strip())[:12].strip()
    return name or "FM1-8P"


def sound_revision():
    with open(HEADER) as f:
        return int(re.search(r"^#define FM_SOUND_REVISION (\d+)", f.read(), re.M).group(1))


def presets():
    """{file name: text} for factory-01 to factory-32."""
    out = {}
    record = None
    revision = sound_revision()
    with open(RECORDS) as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("record "):
                record = {"id": line[7:]}
            elif record is not None and line.startswith("hex "):
                record["hex"] = line[4:]
            elif record is not None and line.startswith("name"):
                record["name"] = line[5:]
            elif record is not None and line == "end":
                m = re.fullmatch(r"factory-(\d\d)", record["id"])
                if m:
                    if not re.fullmatch(r"([0-9a-f]{2})+", record["hex"]):
                        sys.exit("fm18p-presets: %s: its record isn't hex" % record["id"])
                    name = "T%s %s.XML" % (m.group(1), safe_name(record["name"]))
                    out[name] = PRESET.format(record=record["hex"], revision=revision, voices=VOICES)
                record = None
    if len(out) != 32:
        sys.exit("fm18p-presets: %d factory tones in %s, not 32" % (len(out), RECORDS))
    return out


def main():
    check = sys.argv[1:] == ["--check"]
    if sys.argv[1:] and not check:
        sys.exit(__doc__)
    want = presets()
    have = sorted(f for f in os.listdir(FOLDER) if re.fullmatch(r"T\d\d .*\.XML", f)) if os.path.isdir(FOLDER) else []
    wrong = []
    for name, text in sorted(want.items()):
        path = os.path.join(FOLDER, name)
        try:
            with open(path) as f:
                same = f.read() == text
        except FileNotFoundError:
            same = False
        if not same:
            wrong.append(name)
            if not check:
                os.makedirs(FOLDER, exist_ok=True)
                with open(path, "w") as f:
                    f.write(text)
    for name in have:
        if name not in want:
            wrong.append(name + " (no longer made)")
            if not check:
                os.remove(os.path.join(FOLDER, name))
    if check and wrong:
        print("fm18p-presets: not what the script makes (run scripts/fm18p-presets.py):")
        for name in wrong:
            print("  SYNTHS/FM1-8P/" + name)
        sys.exit(1)
    print("fm18p-presets: %d presets %s" % (len(want), "as made" if check else "written, %d changed" % len(wrong)))


if __name__ == "__main__":
    main()
