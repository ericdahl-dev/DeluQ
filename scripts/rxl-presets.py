#!/usr/bin/env python3
"""RXL's card files, written from the engine's own preset table (deluge/hosted/rxl/rxl_hosted.cpp).

  rxl-presets.py          writes, in deluge/tests/unit/headless/card:
                            SYNTHS/RXL/Rnn NAME.XML   one synth preset a drum sound
                            KITS/RXL KIT.XML          a kit of all of them, a row each, the hats choking each other
                            KITS/DRUM RXL KIT.XML     the two drum synths together: kick, snare and clap from DRUM (as
                                                      KITS/DRUM KIT.XML has them), hats, ride, cowbell and rim from RXL
                            SONGS/RXLBEAT.XML         the listening clip's beat on RXL KIT: one 16-bar clip in Session,
                                                      two knob moves as automation, Affect Entire off
  rxl-presets.py --check  writes nothing: fails if any of those files is not what it would write

A file holds its sound as the engine's record in hex ("RXL", a version, a byte a param). The files are laid out by
drum-presets.py's functions, which this script uses; run that one first when DRUM's presets change.
"""
import importlib.util
import os
import re
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("drum_presets", os.path.join(HERE, "drum-presets.py"))
drum = importlib.util.module_from_spec(spec)
spec.loader.exec_module(drum)

ENGINE = os.path.join(drum.ROOT, "deluge/hosted/rxl/rxl_hosted.cpp")
KIT, MIXED = "RXL KIT", "DRUM RXL KIT"
HATS = ("CLOSED HAT", "OPEN HAT")
CHOKE_GROUP = 2  # as DRUM's hats
MIXED_DRUM = ("KICK", "SNARE", "CLAP")
MIXED_RXL = ("CLOSED HAT", "OPEN HAT", "RIDE", "COWBELL", "RIM")

# The clip's beat, as drum-presets.py has one: the sound, the bar it comes in at, its bar (X 127, x 99, o 64)
PATTERN = {
    "KICK": (0, "X.....x...X....."),
    "SNARE": (1, "....X.......X..."),
    "CLOSED HAT": (2, "x.o.x.o.x.o.x..."),  # its last eighth is the open hat's
    "OPEN HAT": (4, "..............X."),
    "FM TOM": (5, "..........x..x.X"),
    "COWBELL": (7, "..x..x........x."),
    "WOOD": (8, "...x..x....x.o.."),
    "RIM": (9, ".......x.x......"),
    "RIDE": (10, "X...x...X...x.x."),
    "ZAP": (11, "...........x...."),
}
# the sound, its first bar, the pattern of those two bars, the live control (1 to 8), the pots it moves between
MOVES = {
    "CLOSED HAT": (2, "xoxoxoxoxoxoxoxo", 6, 0, 70),  # FM 3: none to the preset's
    "FM TOM": (5, "x..x..x.x..x..x.", 7, 0, 127),  # FM: none to all
}


def presets():
    """[(name, [pots])] from the engine's table."""
    text = open(ENGINE).read()
    table = text[text.index("const Rxl::Preset Rxl::kPreset") :]
    table = table[: table.index("\n};")]
    found = re.findall(r'\{"([^"]+)",\s*\{([^}]*)\}\}', table)
    return [(name, [int(v) for v in pots.split(",")]) for name, pots in found]


def record(pots):
    return (b"RXL" + bytes([1]) + bytes(pots)).hex()


def drum_attributes(name, pots, indent):
    lines = [
        'name="%s"' % name,
        'path="SYNTHS/RXL"',  # where the Deluge's own save of this drum goes
        'polyphonic="%s"' % ("choke" if name in HATS else "poly"),
        'voicePriority="1"',
        'mode="fm"',
        'hostedEngine="rxl"',
        'hostedRecord="%s"' % record(pots),
        'hostedSoundRevision="1"',
        'hostedVoices="1"',
    ]
    if name in HATS:
        lines.append('chokeGroup="%d"' % CHOKE_GROUP)
    return ("\n" + indent).join(lines)


def synth_preset(pots):
    text = open(drum.SYNTH_TEMPLATE).read()
    text = text.replace('hostedEngine="mini"', 'hostedEngine="rxl"')
    return re.sub(r'hostedRecord="[^"]*"', 'hostedRecord="%s"' % record(pots), text)


def rows(kit):
    """{name: the lines of its <sound>} of a kit file's text."""
    found = re.findall(r'\t\t<sound\n.*?\n\t\t</sound>\n', kit, re.S)
    return {re.search(r'name="([^"]*)"', row).group(1): row for row in found}


def mixed_kit(rxl_kit):
    drums = rows(open(os.path.join(drum.CARD, "KITS/DRUM KIT.XML")).read())
    rxls = rows(rxl_kit)
    head = rxl_kit[: rxl_kit.index("\t\t<sound\n")]
    tail = rxl_kit[rxl_kit.index("\t</soundSources>") :]
    return head + "".join(drums[name] for name in MIXED_DRUM) + "".join(rxls[name] for name in MIXED_RXL) + tail


def files():
    sounds = presets()
    if len(sounds) != 15:
        raise SystemExit("expected the engine's 15 presets, found %d" % len(sounds))
    # drum-presets.py's layout, with this engine's rows and this beat
    drum.drum_attributes, drum.PATTERN, drum.MOVES = drum_attributes, PATTERN, MOVES
    kit = drum.kit_file(sounds)
    out = {"SYNTHS/RXL/R%02d %s.XML" % (i + 1, name): synth_preset(pots) for i, (name, pots) in enumerate(sounds)}
    out["KITS/%s.XML" % KIT] = kit
    out["KITS/%s.XML" % MIXED] = mixed_kit(kit)
    out["SONGS/RXLBEAT.XML"] = drum.song_file(sounds).replace('"DRUM KIT"', '"%s"' % KIT)
    return out


def main():
    check = sys.argv[1:] == ["--check"]
    if sys.argv[1:] and not check:
        raise SystemExit(__doc__)
    stale = []
    for path, text in files().items():
        full = os.path.join(drum.CARD, path)
        if check:
            if not os.path.exists(full) or open(full).read() != text:
                stale.append(path)
        else:
            os.makedirs(os.path.dirname(full), exist_ok=True)
            open(full, "w").write(text)
            print("wrote", path)
    if stale:
        raise SystemExit("not what rxl-presets.py writes (run it): " + ", ".join(stale))


if __name__ == "__main__":
    main()
