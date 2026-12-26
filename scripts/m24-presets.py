#!/usr/bin/env python3
"""M24's card files, written from the engine's own preset table (deluge/hosted/m24/m24_hosted.cpp).

  m24-presets.py          writes SYNTHS/M24/Mnn NAME.XML, one a preset, in deluge/tests/unit/headless/card
  m24-presets.py --check  writes nothing: fails if any of those files is not what it would write

A file holds its sound as the engine's record in hex ("M24", a version, the model's number, seven controls of two bytes,
eight settings, and which of those were set by hand: none).
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CARD = os.path.join(ROOT, "deluge/tests/unit/headless/card")
ENGINE = os.path.join(ROOT, "deluge/hosted/m24/m24_hosted.cpp")
TEMPLATE = os.path.join(CARD, "SYNTHS/MINI/A01 FAT BASS.XML")
FOLDER = "SYNTHS/M24"


def presets():
    """[(name, number, [seven controls], [eight settings])] from the engine's table."""
    text = open(ENGINE).read()
    table = text[text.index("const M24::Preset M24::kPreset") :]
    table = table[: table.index("\n};")]
    found = re.findall(r'\{"([^"]+)",\s*(\d+),\s*\{([^}]*)\},\s*\{([^}]*)\}\}', table)
    return [(n, int(m), [int(v) for v in c.split(",")], [int(v) for v in s.split(",")]) for n, m, c, s in found]


def record(number, controls, settings):
    assert len(controls) == 7 and len(settings) == 8
    wide = b"".join(v.to_bytes(2, "big") for v in controls)
    return (b"M24" + bytes([1, number]) + wide + bytes(settings) + b"\0").hex()


def files():
    sounds = presets()
    if len(sounds) != 32:
        raise SystemExit("expected the engine's 32 presets, found %d" % len(sounds))
    template = open(TEMPLATE).read().replace('hostedEngine="mini"', 'hostedEngine="m24"')
    out = {}
    for index, (name, number, controls, settings) in enumerate(sounds):
        text = re.sub(r'hostedRecord="[^"]*"', 'hostedRecord="%s"' % record(number, controls, settings), template)
        text = re.sub(r'hostedVoices="\d+"', 'hostedVoices="%d"' % (settings[4] + 1), text)
        text = re.sub(r'hostedSoundRevision="\d+"', 'hostedSoundRevision="1"', text)
        out["%s/M%02d %s.XML" % (FOLDER, index + 1, name)] = text
    return out


def main():
    check = sys.argv[1:] == ["--check"]
    if sys.argv[1:] and not check:
        raise SystemExit(__doc__)
    wanted = files()
    folder = os.path.join(CARD, FOLDER)
    there = {FOLDER + "/" + name for name in (os.listdir(folder) if os.path.isdir(folder) else [])}
    stale = sorted(there - set(wanted))
    for path, text in wanted.items():
        full = os.path.join(CARD, path)
        if check:
            if not os.path.exists(full) or open(full).read() != text:
                stale.append(path)
        else:
            os.makedirs(os.path.dirname(full), exist_ok=True)
            open(full, "w").write(text)
    if stale:
        raise SystemExit("not what m24-presets.py writes: " + ", ".join(stale))
    print("%d presets" % len(wanted))


if __name__ == "__main__":
    main()
