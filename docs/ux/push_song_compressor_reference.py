#!/usr/bin/env python3
"""The song's compressor pictures as numbers, for the C++ pages' pixel tests.

    python3 docs/ux/push_song_compressor_reference.py
                       writes deluge/tests/unit/surface/push_song_compressor_reference.inc (the Push's Device page)
                       and deluge/tests/unit/surface/hdmi_song_compressor_reference.inc (the HDMI screen's cell)

For each case of push_song_compressor.py that shows the song: its six controls (what the engine would say, positions as
Deluge param values), how much is taken off now and at most lately, in tenths of a dB, why it is off, and a CRC-32 of every
8 rows of its picture, as RGB bytes. The two cases that show a sound are the sister pages' own, with their own references.
Run it again after changing the design's renderer.
"""
import zlib
from pathlib import Path

import hdmi_mix_page as hdmi
import push_song_compressor as song
from push_mix_page import H, rows_of

OUT = Path(__file__).resolve().parents[2] / "deluge/tests/unit/surface"
BAND = 8


def cases():
    """Each case's name, what it was drawn from, and its picture."""
    drawn = {}
    draw = song.page

    def page(p):
        screen = draw(p)
        drawn[id(screen)] = p
        return screen
    song.page = page
    try:
        screens = song.cases()
        return [(name, drawn[id(screen)], screen) for name, screen in screens.items() if id(screen) in drawn]
    finally:
        song.page = draw


def control(c):
    flag = lambda v: "true" if v else "false"
    return (f'{{"{c["name"]}", "{c["text"]}", {c["position"] - (1 << 31)}, {c["preset"] - (1 << 31)}, {c["choices"]}, '
            f'{flag(c["bipolar"])}, {flag(c["idle"])}, State::{"set" if c["set"] else "unset"}, "{c["why"] or ""}"}}')


def sums(rows, height, each):
    crcs = [f"0x{zlib.crc32(b''.join(rows[y:y + BAND])):08X}u" for y in range(0, height, BAND)]
    return ["    " + ", ".join(crcs[i:i + each]) + "," for i in range(0, len(crcs), each)]


def header(what):
    return [f"// Made by docs/ux/push_song_compressor_reference.py: each reference picture's {what}the CRC-32 of every",
            "// 8 rows' RGB bytes. Don't edit: run it again after changing the design's renderer.", ""]


def main():
    out = header("controls and gain reduction, and ")
    for name, p, screen in cases():
        db = p.get("db", 0)
        out.append(f'{{"{name}", {round(10 * db)}, {round(10 * p.get("hold", db))}, "{p.get("off") or ""}", {{')
        out += [f"    {control(c)}," for c in p.get("columns", ())]
        out.append("}, {")
        out += sums(list(rows_of(screen)), H, 10)
        out.append("}},")
    (OUT / "push_song_compressor_reference.inc").write_text("\n".join(out) + "\n")
    out = header("name and ")
    for name, screen in song.hdmi_pictures().items():
        out.append(f'{{"{name}", {{')
        out += sums(list(hdmi.palette_rows(screen)), hdmi.H, 10)
        out.append("}},")
    (OUT / "hdmi_song_compressor_reference.inc").write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
