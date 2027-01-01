#!/usr/bin/env python3
"""DRUM's card files, written from the engine's own preset table (deluge/hosted/drum/drum_hosted.cpp).

  drum-presets.py          writes, in deluge/tests/unit/headless/card:
                             SYNTHS/DRUM/Dnn NAME.XML   one synth preset a drum sound
                             KITS/DRUM KIT.XML          a kit of the first sixteen, a row each, the two hats choking each other
                             SONGS/DRUMBEAT.XML         the listening clip's beat (drum_beat.cpp) on that kit: one
                                                        16-bar clip in Session, two knob moves as automation
  drum-presets.py --check  writes nothing: fails if any of those files is not what it would write

A file holds its sound as the engine's record in hex ("DRUM", a version, a byte a param), of the oldest version that holds
the sound, as the engine saves it: version 1 ends before CLICK, version 2 after it, version 3 has every param.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CARD = os.path.join(ROOT, "deluge/tests/unit/headless/card")
ENGINE = os.path.join(ROOT, "deluge/hosted/drum/drum_hosted.cpp")
SYNTH_TEMPLATE = os.path.join(CARD, "SYNTHS/MINI/A01 FAT BASS.XML")
SONG_TEMPLATE = os.path.join(ROOT, "deluge/tests/unit/bounce/BOUNCE303.XML")

CLOSED_HAT, OPEN_HAT = "CLOSED HAT", "OPEN HAT"
HAT_CHOKE_GROUP = 2

# The beat: sixteen steps a bar, X a loud hit (velocity 127), x a medium one (99), o a soft one (64).
VELOCITY = {"X": 127, "x": 99, "o": 64}
PATTERN = {  # the sound, the bar it comes in at, its bar
    "KICK": (0, "X.....x...X..x.."),
    "SNARE": (1, "....X.......X..o"),
    "CLOSED HAT": (3, "x.x.x.x.x.x.x.x."),
    "OPEN HAT": (4, "..............X."),
    "CLAP": (5, "....X.......X..."),
    "TOM": (6, "..........x..x.X"),
    "ZAP": (7, "...x......x....."),
    "METAL": (9, ".x....x..x....x."),
}
# Where a sound comes in it gets two bars of its own pattern, while one of its knobs moves from one end to the other:
# the sound, its first bar, the pattern, the live control (1 to 8), the pots it moves between.
MOVES = {
    "SNARE": (1, "X..x..x.X..x..x.", 6, 40, 85),  # N DECAY: 20 ms to 260 ms
    "ZAP": (7, "x..x..x..x..x.x.", 2, 24, 127),  # DROP: 12 semitones to 63.5
}
BARS = 16
TICKS_A_STEP = 24  # 96 ticks a quarter note in the template song
TICKS_A_BAR = 16 * TICKS_A_STEP
BPM = 124
VERSION_PARAMS = (18, 19, 23)  # how many params each version of the record has (kVersionParams)
PLAIN = (0, 0, 64, 64, 0)  # what the params after the first version's are when unused (Drum::plainValue)
KIT = 16  # the kit's and the song's sounds: the first ones (Drum::kKitPresets)


def presets():
    """[(name, [pots])] from the engine's table."""
    text = open(ENGINE).read()
    table = text[text.index("const Drum::Preset Drum::kPreset") :]
    table = table[: table.index("};")]
    found = re.findall(r'\{"([^"]+)",\s*\{([^}]*)\}\}', table)
    return [(name, [int(v) for v in pots.split(",")]) for name, pots in found]


def record(pots):
    used = len(pots)
    while used > VERSION_PARAMS[0] and pots[used - 1] == PLAIN[used - 1 - VERSION_PARAMS[0]]:
        used -= 1
    version = next(i for i, params in enumerate(VERSION_PARAMS) if params >= used)
    return (b"DRUM" + bytes([version + 1]) + bytes(pots[: VERSION_PARAMS[version]])).hex()


def position(pot):
    """A live control's param value that plays this pot."""
    return (round(pot * 4294967295 / 127) - 2147483648) & 0xFFFFFFFF


def synth_preset(pots):
    text = open(SYNTH_TEMPLATE).read()
    text = text.replace('hostedEngine="mini"', 'hostedEngine="drum"')
    return re.sub(r'hostedRecord="[^"]*"', 'hostedRecord="%s"' % record(pots), text)


def drum_attributes(name, pots, indent):
    lines = [
        'name="%s"' % name,
        'path="SYNTHS/DRUM"',  # where the Deluge's own save of this drum goes
        'polyphonic="%s"' % ("choke" if name in (CLOSED_HAT, OPEN_HAT) else "poly"),
        'voicePriority="1"',
        'mode="fm"',
        'hostedEngine="drum"',
        'hostedRecord="%s"' % record(pots),
        'hostedSoundRevision="1"',
        'hostedVoices="1"',
    ]
    if name in (CLOSED_HAT, OPEN_HAT):
        lines.append('chokeGroup="%d"' % HAT_CHOKE_GROUP)
    return ("\n" + indent).join(lines)


def kit_file(sounds):
    body = open(SYNTH_TEMPLATE).read()
    inner = body[body.index("\t<osc1") : body.index("</sound>")]  # the oscillators (unused) and the default params
    inner = inner.replace("\n\t", "\n\t\t\t").replace("\t<osc1", "\t\t\t<osc1", 1)
    out = ['<?xml version="1.0" encoding="UTF-8"?>', "<kit", '\tfirmwareVersion="c1.4.0"',
           '\tearliestCompatibleFirmware="4.1.0-alpha"', '\tlpfMode="24dB"', '\tmodFXType="none">',
           '\t<defaultParams volume="0x00000000" pan="0x00000000" />', "\t<soundSources>"]
    for name, pots in sounds:
        out.append("\t\t<sound\n\t\t\t" + drum_attributes(name, pots, "\t\t\t") + ">")
        out.append(inner.rstrip("\n").rstrip("\t").rstrip("\n"))
        out.append("\t\t</sound>")
    out += ["\t</soundSources>", "\t<selectedDrumIndex>0</selectedDrumIndex>", "</kit>", ""]
    return "\n".join(out)


def notes_of(name):
    """[(tick, velocity)] of a sound over the sixteen bars."""
    if name not in PATTERN:
        return []
    enters, pattern = PATTERN[name]
    notes = []
    for bar in range(enters, BARS):
        line = pattern
        if name in MOVES and bar in (MOVES[name][0], MOVES[name][0] + 1):
            line = MOVES[name][1]
        notes += [(bar * TICKS_A_BAR + step * TICKS_A_STEP, VELOCITY[c]) for step, c in enumerate(line) if c in VELOCITY]
    return notes


def automation(name, pots, live_controls):
    """The attribute for a sound's moving control: its value, then a node a step while it moves, then its own value."""
    if name not in MOVES:
        return None
    first_bar, _, control, low, high = MOVES[name]
    own = pots[live_controls[control - 1]]
    start = first_bar * TICKS_A_BAR
    nodes = ""
    if start > 0:
        nodes += "%08X%08X" % (position(own), 0)
    for step in range(32):
        nodes += "%08X%08X" % (position(round(low + (high - low) * step / 31)), start + step * TICKS_A_STEP)
    nodes += "%08X%08X" % (position(own), start + 2 * TICKS_A_BAR)
    return 'hostedControl%d="0x%08X%s"' % (control, position(own), nodes)


LIVE_CONTROLS = [0, 1, 2, 3, 4, 5, 6, 7]  # the first eight params, in order (Drum::kLiveControls)


def song_file(sounds):
    t = open(SONG_TEMPLATE).read().split("\n")
    first_sound = next(i for i, l in enumerate(t) if l == "\t\t<sound")
    end_sound = next(i for i, l in enumerate(t) if l == "\t\t</sound>")
    clip = next(i for i, l in enumerate(t) if l == "\t\t<instrumentClip")
    end_clip = next(i for i, l in enumerate(t) if l == "\t\t</instrumentClip>")
    head, sound, mid, clip_lines, tail = t[:first_sound], t[first_sound : end_sound + 1], t[end_sound + 1 : clip], t[clip : end_clip + 1], t[end_clip + 1 :]

    def set_attribute(lines, name, value):
        for i, line in enumerate(lines):
            if re.match(r"\s*" + name + '="', line):
                lines[i] = re.sub(r'="[^"]*"', '="%s"' % value, line, count=1)
                return
        raise SystemExit("the template has no " + name)

    # 124 BPM: frames a tick, whole and the rest as a part of 2^32
    frames = 44100 * 60 / (BPM * 96)
    set_attribute(head, "timePerTimerTick", int(frames))
    fraction = round((frames - int(frames)) * 4294967296)
    set_attribute(head, "timerTickFraction", fraction - 4294967296 if fraction >= 2147483648 else fraction)

    # the kit: the template's sound, a row each, without what only a track's instrument has
    osc = next(i for i, l in enumerate(sound) if l.strip() == "<osc1")
    inner = ["\t\t" + l for l in sound[osc:-1]]
    kit = ["\t\t<kit", '\t\t\tpresetName="DRUM KIT"', '\t\t\tpresetFolder="KITS"', '\t\t\tdefaultVelocity="64"',
           '\t\t\tisArmedForRecording="0"', '\t\t\tactiveModFunction="1"', '\t\t\tcolour="0"', '\t\t\tmodFXType="none"',
           '\t\t\tlpfMode="24dB">', "\t\t\t<soundSources>"]
    for name, pots in sounds:
        kit.append("\t\t\t\t<sound\n\t\t\t\t\t" + drum_attributes(name, pots, "\t\t\t\t\t") + ">")
        kit += inner
        kit.append("\t\t\t\t</sound>")
    kit += ["\t\t\t</soundSources>", "\t\t\t<selectedDrumIndex>0</selectedDrumIndex>", "\t\t</kit>"]

    # the clip: the template's, its sound params given to each row
    c = list(clip_lines)
    set_attribute(c, "instrumentPresetName", "DRUM KIT")
    set_attribute(c, "instrumentPresetFolder", "KITS")
    set_attribute(c, "length", BARS * TICKS_A_BAR)
    set_attribute(c, "yScroll", 0)
    # the gold knobs and the Device page on the selected drum, not on the whole kit (a kit clip's default)
    section = next(i for i, l in enumerate(c) if re.match(r'\s*section="', l))
    c.insert(section + 1, '\t\t\taffectEntire="0"')
    a = next(i for i, l in enumerate(c) if l == "\t\t\t<soundParams")
    b = next(i for i, l in enumerate(c) if l == "\t\t\t</soundParams>")
    params = c[a : b + 1]
    rows_at = next(i for i, l in enumerate(c) if l == "\t\t\t<noteRows>")
    rows = ['\t\t\t<kitParams volume="0x00000000" pan="0x00000000" />', "\t\t\t<noteRows>"]
    for index, (name, pots) in enumerate(sounds):
        rows += ["\t\t\t\t<noteRow", '\t\t\t\t\tdrumIndex="%d"' % index]
        notes = notes_of(name)
        if notes:
            data = "".join("%08X%08X%02X14" % (tick, TICKS_A_STEP, velocity) for tick, velocity in notes)
            rows.append('\t\t\t\t\tnoteData="0x%s"' % data)
        rows[-1] += ">"
        row_params = ["\t\t" + l for l in params]
        move = automation(name, pots, LIVE_CONTROLS)
        if move:
            row_params.insert(1, "\t\t\t\t\t\t" + move)
        rows += row_params
        rows.append("\t\t\t\t</noteRow>")
    rows += ["\t\t\t</noteRows>", "\t\t</instrumentClip>"]
    c = c[:a] + rows
    del rows_at
    return "\n".join(head + kit + mid + c + tail)


def files():
    sounds = presets()
    if len(sounds) != 18 or any(len(pots) != VERSION_PARAMS[-1] for _, pots in sounds):
        raise SystemExit("expected the engine's 18 presets of 23 params")
    out = {}
    for index, (name, pots) in enumerate(sounds):
        out["SYNTHS/DRUM/D%02d %s.XML" % (index + 1, name)] = synth_preset(pots)
    out["KITS/DRUM KIT.XML"] = kit_file(sounds[:KIT])
    out["SONGS/DRUMBEAT.XML"] = song_file(sounds[:KIT])
    return out


def main():
    check = sys.argv[1:] == ["--check"]
    if sys.argv[1:] and not check:
        raise SystemExit(__doc__)
    stale = []
    for path, text in files().items():
        full = os.path.join(CARD, path)
        if check:
            if not os.path.exists(full) or open(full).read() != text:
                stale.append(path)
        else:
            os.makedirs(os.path.dirname(full), exist_ok=True)
            open(full, "w").write(text)
            print("wrote", path)
    if stale:
        raise SystemExit("not what drum-presets.py writes (run it): " + ", ".join(stale))


if __name__ == "__main__":
    main()
