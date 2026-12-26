#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes DeluQ's own drum kit from nothing but arithmetic: twelve drum sounds as WAV files (44.1 kHz, 24 bit, mono),
the note beside them that says they are CC0, and the kit preset that plays them.

    scripts/deluq-drums.py            write the card's SAMPLES/DELUQ DRUMS and KITS/DELUQ DRUMS.XML
    scripts/deluq-drums.py --check    fail if the card's files are not what this script makes
    scripts/deluq-drums.py --out DIR  write under DIR in place of the repo's card folder

Every sound is synthesized here: sine and square oscillators, noise from a seeded generator, filters and envelopes.
Nothing is sampled and nothing is copied from another machine's sounds. The character is that of an analog drum
machine, and the roles, lengths and loudness are those a dance kit has, so a song's drum track can change kits and
keep its mix. The sounds are in the public domain (CC0 1.0); this script is GPL-3.0-or-later.

Python's standard library only. A sample can differ by one step of its 24 bits between two machines' math libraries,
so --check allows that much. Tests: scripts/deluq-drums-test.sh.
"""
import math
import os
import random
import struct
import sys

RATE = 44100
FOLDER = "SAMPLES/DELUQ DRUMS"
KIT = "KITS/DELUQ DRUMS.XML"
TWO_PI = 2 * math.pi


# ---- the parts every sound is made of -------------------------------------------------------------------------------

def seconds(length):
    return range(int(length * RATE))


def noise(seed, count):
    """White noise, the same on every machine: Python's generator with a seed."""
    source = random.Random(seed)
    return [source.uniform(-1.0, 1.0) for _ in range(count)]


def biquad(signal, kind, frequency, q=0.7071):
    """A two-pole low-pass, high-pass or band-pass (the usual bilinear forms)."""
    w = TWO_PI * frequency / RATE
    alpha = math.sin(w) / (2 * q)
    cosine = math.cos(w)
    if kind == "low":
        b0, b1, b2 = (1 - cosine) / 2, 1 - cosine, (1 - cosine) / 2
    elif kind == "high":
        b0, b1, b2 = (1 + cosine) / 2, -(1 + cosine), (1 + cosine) / 2
    else:
        b0, b1, b2 = alpha, 0.0, -alpha
    a0, a1, a2 = 1 + alpha, -2 * cosine, 1 - alpha
    b0, b1, b2, a1, a2 = b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0
    x1 = x2 = y1 = y2 = 0.0
    out = []
    for x in signal:
        y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1, y2, y1 = x1, x, y1, y
        out.append(y)
    return out


def swept_sine(length, frequency, phase=0.0):
    """A sine whose pitch follows frequency(t), in Hz."""
    out = []
    for i in seconds(length):
        out.append(math.sin(phase))
        phase += TWO_PI * frequency(i / RATE) / RATE
    return out


def metal(length, base, ratios):
    """Square waves at ratios that share no harmonics: the ringing, pitchless sound cymbals are built from."""
    out = [0.0] * int(length * RATE)
    for index, ratio in enumerate(ratios):
        step = base * ratio / RATE
        phase = 0.137 * index
        for i in range(len(out)):
            out[i] += 1.0 if phase % 1.0 < 0.5 else -1.0
            phase += step
    return [v / len(ratios) for v in out]


def shaped(signal, envelope):
    return [v * envelope(i / RATE) for i, v in enumerate(signal)]


def mixed(*parts):
    """parts: (signal, gain) pairs, summed over the longest."""
    out = [0.0] * max(len(signal) for signal, _ in parts)
    for signal, gain in parts:
        for i, v in enumerate(signal):
            out[i] += v * gain
    return out


def finished(signal, peak_db=-0.3, fade=0.004):
    """The last few milliseconds faded to nothing, then the loudest sample put at peak_db."""
    count = int(fade * RATE)
    for i in range(count):
        signal[len(signal) - 1 - i] *= i / count
    scale = 10 ** (peak_db / 20) / max(abs(v) for v in signal)
    return [v * scale for v in signal]


def falling(tau, power=1.0):
    return lambda t: math.exp(-((t / tau) ** power))


# ---- the twelve sounds ----------------------------------------------------------------------------------------------

def kick():
    length = 0.46
    body = swept_sine(length, lambda t: 50 + 190 * math.exp(-t / 0.035))
    body = [math.tanh(1.6 * v) for v in shaped(body, falling(0.157, 1.55))]
    click = shaped(biquad(noise(11, int(0.03 * RATE)), "high", 2500), falling(0.003))
    return finished(mixed((body, 1.0), (click, 0.22)), peak_db=-6.0)


def snare_parts(length, body_tau, noise_tau, noise_low, seed):
    low = shaped(swept_sine(length, lambda t: 182 + 90 * math.exp(-t / 0.012)), falling(body_tau))
    high = shaped(swept_sine(length, lambda t: 331 + 120 * math.exp(-t / 0.010)), falling(body_tau * 0.7))
    wires = biquad(biquad(noise(seed, int(length * RATE)), "high", 1900), "low", noise_low)
    wires = shaped(wires, lambda t: 0.55 * math.exp(-t / (noise_tau * 0.35)) + 0.45 * math.exp(-t / noise_tau))
    return low, high, wires


def snare():
    low, high, wires = snare_parts(0.35, 0.055, 0.110, 12000, 23)
    return finished(mixed((low, 0.55), (high, 0.33), (wires, 1.0)))


def ghost_snare():
    """The same drum touched lightly: less body, darker and shorter wires, 6 dB down."""
    low, high, wires = snare_parts(0.20, 0.035, 0.045, 6000, 29)
    return finished(mixed((low, 0.45), (high, 0.25), (wires, 1.0)), peak_db=-6.3)


def clap():
    length = 0.40
    hands = biquad(biquad(noise(37, int(length * RATE)), "band", 1250, 1.1), "high", 600)
    air = biquad(noise(41, int(length * RATE)), "high", 3000)
    starts = (0.0, 0.011, 0.021, 0.031)          # four pairs of hands, not quite together

    def envelope(t):
        level = 0.045 * math.exp(-t / 0.11)      # the room
        for index, start in enumerate(starts):
            if t >= start:
                tau = 0.013 if index == len(starts) - 1 else 0.0028
                level += math.exp(-(t - start) / tau)
        return level
    return finished(shaped(mixed((hands, 1.0), (air, 0.06)), envelope), peak_db=-2.3)


HAT_RATIOS = (1.0, 1.342, 1.617, 1.931, 2.540, 3.127)


def hat(length, envelope, seed):
    ring = biquad(biquad(metal(length, 317.0, HAT_RATIOS), "high", 3000, 0.9), "high", 1500)
    hiss = biquad(noise(seed, int(length * RATE)), "high", 4000)
    return finished(shaped(biquad(mixed((ring, 1.0), (hiss, 0.35)), "low", 13000), envelope), peak_db=-1.3)


def closed_hat():
    return hat(0.11, falling(0.019), 43)


def open_hat():
    length = 0.46
    return hat(length, lambda t: (0.6 * math.exp(-t / 0.045) + 0.4 * math.exp(-t / 0.134))
               * (1 - (t / length) ** 6), 47)


def ride():
    length = 0.82
    ring = biquad(metal(length, 523.0, (1.0, 1.283, 1.713, 2.191, 2.873, 3.409)), "high", 5200, 0.8)
    bell = swept_sine(length, lambda t: 5310.0)
    hiss = biquad(noise(53, int(length * RATE)), "high", 9000)
    both = mixed((ring, 1.0), (bell, 0.05), (hiss, 0.25))
    return finished(shaped(both, lambda t: (0.4 * math.exp(-t / 0.06) + 0.6 * math.exp(-t / 0.30))
                           * (1 - (t / length) ** 4)))


def crash():
    length = 1.10
    wash = biquad(biquad(biquad(noise(59, int(length * RATE)), "band", 4600, 0.45), "high", 900), "low", 9000)
    ring = biquad(metal(length, 389.0, (1.0, 1.417, 1.859, 2.311, 2.953, 3.671)), "high", 2600)
    both = mixed((wash, 1.0), (ring, 0.5))
    return finished(shaped(both, lambda t: (0.55 + 0.45 * (1 - math.exp(-t / 0.03))) * math.exp(-t / 0.36)
                           * (1 - (t / length) ** 4)))


def rim():
    length = 0.07
    wood = mixed((swept_sine(length, lambda t: 287.0), 1.0), (swept_sine(length, lambda t: 463.0), 1.0),
                 (swept_sine(length, lambda t: 1130.0), 0.6))
    tick = shaped(biquad(noise(61, int(length * RATE)), "band", 2600, 1.0), falling(0.003))
    return finished(mixed((shaped(wood, falling(0.014)), 1.0), (tick, 0.4)), fade=0.002)


def tom(length, pitch, tau, seed, peak_db):
    skin = swept_sine(length, lambda t: pitch * (1 + 0.9 * math.exp(-t / 0.025)))
    over = swept_sine(length, lambda t: 2 * pitch * (1 + 0.9 * math.exp(-t / 0.025)))
    stick = shaped(biquad(noise(seed, int(0.03 * RATE)), "band", 900, 0.8), falling(0.004))
    body = shaped(mixed((skin, 1.0), (over, 0.18)), falling(tau, 1.4))
    return finished(mixed((body, 1.0), (stick, 0.6)), peak_db=peak_db)


SOUNDS = (
    # file, the name on the kit's row, the sound, and whether it cuts its own tail when played again
    ("KICK.WAV", "KICK", kick, False),
    ("SNARE.WAV", "SNAR", snare, False),
    ("CLOSED HAT.WAV", "HATC", closed_hat, True),
    ("OPEN HAT.WAV", "HATO", open_hat, True),
    ("RIDE.WAV", "RIDE", ride, False),
    ("CRASH.WAV", "CRAS", crash, False),
    ("CLAP.WAV", "CLAP", clap, False),
    ("RIM.WAV", "RIM", rim, False),
    ("LOW TOM.WAV", "TOML", lambda: tom(0.43, 86.0, 0.130, 67, -2.2), False),
    ("MID TOM.WAV", "TOMM", lambda: tom(0.40, 116.0, 0.095, 71, -2.8), False),
    ("HIGH TOM.WAV", "TOMH", lambda: tom(0.37, 152.0, 0.068, 73, -1.2), False),
    ("GHOST SNARE.WAV", "GHST", ghost_snare, False),
)

LICENSE = """DeluQ Drums

The WAV files in this folder were made by DeluQ's script scripts/deluq-drums.py: every sound is synthesized
from oscillators, noise and envelopes. Nothing in them is sampled or copied from another instrument.

To the extent possible under law, the DeluQ project has waived all copyright and related or neighboring
rights to these sound files (CC0 1.0 Universal). Use them for anything, with or without credit.
https://creativecommons.org/publicdomain/zero/1.0/

The script that makes them is free software under the GNU General Public License, version 3 or later.
"""


# ---- files ----------------------------------------------------------------------------------------------------------

def wav_bytes(signal):
    frames = bytearray()
    for v in signal:
        frames += struct.pack("<i", max(-8388608, min(8388607, int(round(v * 8388607)))))[:3]
    header = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + len(frames), b"WAVE", b"fmt ", 16, 1, 1, RATE,
                         RATE * 3, 3, 24, b"data", len(frames))
    return bytes(header) + bytes(frames)


def tags(indent, text):
    return "".join("\t" * indent + line + "\n" for line in text.strip().split("\n"))


MOD_KNOBS = ("pan", "volumePostFX", "lpfResonance", "lpfFrequency", "env1Release", "env1Attack", "delayFeedback",
             "delayRate", "reverbAmount", "volumePostReverbSend:compressor", "pitch:lfo1", "lfo1Rate", "pitch",
             "stutterRate", "bitcrushAmount", "sampleRateReduction")

# What a drum's sound is set to: the sample at full level, filters open, velocity to volume. The values a new kit
# row has in the firmware.
SOUND_PARAMS = """
<arpeggiatorGate>0x00000000</arpeggiatorGate>
<portamento>0x80000000</portamento>
<compressorShape>0xDC28F5B2</compressorShape>
<oscAVolume>0x7FFFFFFF</oscAVolume>
<oscAPulseWidth>0x00000000</oscAPulseWidth>
<oscBVolume>0x80000000</oscBVolume>
<oscBPulseWidth>0x00000000</oscBPulseWidth>
<noiseVolume>0x80000000</noiseVolume>
<volume>0x2E147AC2</volume>
<pan>0x00000000</pan>
<lpfFrequency>0x7FFFFFFF</lpfFrequency>
<lpfResonance>0x00000000</lpfResonance>
<hpfFrequency>0x80000000</hpfFrequency>
<hpfResonance>0x80000000</hpfResonance>
<envelope1>
	<attack>0x80000000</attack>
	<decay>0xE6666654</decay>
	<sustain>0x7FFFFFD2</sustain>
	<release>0x80000000</release>
</envelope1>
<envelope2>
	<attack>0xE6666654</attack>
	<decay>0xE6666654</decay>
	<sustain>0xFFFFFFE9</sustain>
	<release>0xE6666654</release>
</envelope2>
<lfo1Rate>0x1999997E</lfo1Rate>
<lfo2Rate>0x00000000</lfo2Rate>
<modulator1Amount>0x80000000</modulator1Amount>
<modulator1Feedback>0x80000000</modulator1Feedback>
<modulator2Amount>0x80000000</modulator2Amount>
<modulator2Feedback>0x80000000</modulator2Feedback>
<carrier1Feedback>0x80000000</carrier1Feedback>
<carrier2Feedback>0x80000000</carrier2Feedback>
<modFXRate>0x00000000</modFXRate>
<modFXDepth>0x00000000</modFXDepth>
<delayRate>0x00000000</delayRate>
<delayFeedback>0x80000000</delayFeedback>
<reverbAmount>0x80000000</reverbAmount>
<arpeggiatorRate>0x00000000</arpeggiatorRate>
<patchCables>
	<patchCable>
		<source>velocity</source>
		<destination>volume</destination>
		<amount>0x3FFFFFE8</amount>
	</patchCable>
</patchCables>
<stutterRate>0x00000000</stutterRate>
<sampleRateReduction>0x80000000</sampleRateReduction>
<bitCrush>0x80000000</bitCrush>
<equalizer>
	<bass>0x00000000</bass>
	<treble>0x00000000</treble>
	<bassFrequency>0x00000000</bassFrequency>
	<trebleFrequency>0x00000000</trebleFrequency>
</equalizer>
<modFXOffset>0x00000000</modFXOffset>
<modFXFeedback>0x00000000</modFXFeedback>
"""


def drum_xml(indent, file_name, name, frames, chokes, with_params):
    knobs = ""
    for knob in MOD_KNOBS:
        param, _, source = knob.partition(":")
        knobs += "<modKnob>\n\t<controlsParam>%s</controlsParam>\n" % param
        if source:
            knobs += "\t<patchAmountFromSource>%s</patchAmountFromSource>\n" % source
        knobs += "</modKnob>\n"
    knobs = "".join("\t" + line + "\n" for line in knobs.strip().split("\n"))
    params = ""
    if with_params:
        params = "<defaultParams>\n%s</defaultParams>\n" % tags(1, SOUND_PARAMS)
    return tags(indent, """
<sound>
	<name>%s</name>
	<osc1>
		<type>sample</type>
		<transpose>0</transpose>
		<cents>0</cents>
		<loopMode>1</loopMode>
		<reversed>0</reversed>
		<timeStretchEnable>0</timeStretchEnable>
		<timeStretchAmount>0</timeStretchAmount>
		<fileName>%s/%s</fileName>
		<zone>
			<startSamplePos>0</startSamplePos>
			<endSamplePos>%d</endSamplePos>
		</zone>
	</osc1>
	<osc2>
		<type>sample</type>
		<transpose>0</transpose>
		<cents>0</cents>
		<loopMode>1</loopMode>
		<reversed>0</reversed>
		<timeStretchEnable>0</timeStretchEnable>
		<timeStretchAmount>0</timeStretchAmount>
		<fileName></fileName>
		<zone>
			<startMilliseconds>0</startMilliseconds>
			<endMilliseconds>0</endMilliseconds>
		</zone>
	</osc2>
	<polyphonic>%d</polyphonic>
	<clippingAmount>0</clippingAmount>
	<voicePriority>1</voicePriority>
	<sideChainSend>%d</sideChainSend>
	<lfo1>
		<type>sine</type>
		<syncLevel>0</syncLevel>
	</lfo1>
	<lfo2>
		<type>sine</type>
	</lfo2>
	<mode>subtractive</mode>
	<unison>
		<num>1</num>
		<detune>8</detune>
	</unison>
	<compressor>
		<syncLevel>6</syncLevel>
		<attack>327244</attack>
		<release>936</release>
	</compressor>
	<delay>
		<pingPong>1</pingPong>
		<analog>0</analog>
		<syncLevel>7</syncLevel>
	</delay>
	<lpfMode>24dB</lpfMode>
	<modFXType>none</modFXType>
	%s<midiKnobs>
	</midiKnobs>
	<modKnobs>
%s	</modKnobs>
</sound>
""" % (name, FOLDER, file_name, frames, 2 if chokes else 0, 2147483647,
       params.replace("\n", "\n\t").rstrip("\t"), knobs))


def kit_xml(lengths, indent=0, with_params=True, attributes=""):
    """The kit as the firmware reads one: a preset file (with_params: each drum's settings inside it), or the kit
    inside a song, whose clip holds the settings."""
    drums = "".join(drum_xml(indent + 2, file_name, name, lengths[file_name], chokes, with_params)
                    for file_name, name, _, chokes in SOUNDS)
    head = "<kit%s>" % attributes
    return (tags(indent, head + """
	<lpfMode>24dB</lpfMode>
	<modFXType>flanger</modFXType>
	<modFXCurrentParam>feedback</modFXCurrentParam>
	<currentFilterType>lpf</currentFilterType>
	<soundSources>""") + drums + tags(indent, """
	</soundSources>
	<selectedDrumIndex>0</selectedDrumIndex>
</kit>"""))


def files():
    """Every file this script makes: path under the card folder -> bytes."""
    made, lengths = {}, {}
    for file_name, _, sound, _ in SOUNDS:
        signal = sound()
        lengths[file_name] = len(signal)
        made["%s/%s" % (FOLDER, file_name)] = wav_bytes(signal)
    made["%s/LICENSE.TXT" % FOLDER] = LICENSE.encode()
    made[KIT] = ('<?xml version="1.0" encoding="UTF-8"?>\n' + kit_xml(lengths)).encode()
    return made


def same(path, made, there):
    """A WAV may differ by one step a sample (the math library's last bit); any other file must be the same bytes."""
    if not path.endswith(".WAV") or len(made) != len(there) or made[:44] != there[:44]:
        return made == there
    for i in range(44, len(made), 3):
        a = int.from_bytes(made[i:i + 3], "little", signed=True)
        b = int.from_bytes(there[i:i + 3], "little", signed=True)
        if abs(a - b) > 1:
            return False
    return True


def main():
    args = sys.argv[1:]
    check = "--check" in args
    card = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "deluge", "tests", "unit", "headless", "card")
    if "--out" in args:
        card = args[args.index("--out") + 1]
    made = files()
    if check:
        wrong = []
        for path, content in sorted(made.items()):
            full = os.path.join(card, path)
            if not os.path.isfile(full):
                wrong.append("missing: " + path)
            elif not same(path, content, open(full, "rb").read()):
                wrong.append("differs: " + path)
        folder = os.path.join(card, FOLDER)
        if os.path.isdir(folder):
            for name in sorted(os.listdir(folder)):
                if "%s/%s" % (FOLDER, name) not in made:
                    wrong.append("stray: %s/%s" % (FOLDER, name))
        for line in wrong:
            print(line)
        if wrong:
            print("deluq-drums: the card's kit is not what scripts/deluq-drums.py makes; run it and commit")
            return 1
        print("deluq-drums: %d files as the script makes them" % len(made))
        return 0
    for path, content in sorted(made.items()):
        full = os.path.join(card, path)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "wb") as out:
            out.write(content)
        print("%8d  %s" % (len(content), path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
