#!/usr/bin/env python3
"""The Device page's settings pictures as numbers, for the C++ page's pixel test.

    python3 docs/ux/push_device_page_2_reference.py
                       writes deluge/tests/unit/surface/push_device_page_2_reference.inc

For each first-build case of push_device_page_2.py (the lower keys are the tracks): the page shown, its eight columns
(what the engine would say, positions as Deluge param values; an empty place has no name) and a CRC-32 of every 8 rows
of its picture, as RGB bytes. Run it again after changing the design's renderer. The cases of the later builds have
the kit's drums on the lower keys, which the page doesn't draw yet.
"""
import zlib
from pathlib import Path

import push_device_page_2 as two
from push_mix_page import H, rows_of

OUT = Path(__file__).resolve().parents[2] / "deluge/tests/unit/surface/push_device_page_2_reference.inc"
BAND = 8


def cases():
    """Each first-build case's name, what it was drawn from, and its picture."""
    drawn = {}
    draw = two.page

    def page(p):
        screen = draw(p)
        drawn[id(screen)] = p
        return screen
    two.page = page
    try:
        return [(name, drawn[id(screen)], screen) for name, screen in two.cases().items()
                if id(screen) in drawn and drawn[id(screen)].get("build") == 1]
    finally:
        two.page = draw


def column(c):
    if c is None:
        return '{"", "", 0, 0, 0, false, false, State::unset, ""}'
    state = "automated" if c["automated"] else "set" if c["set"] else "unset"
    flag = lambda v: "true" if v else "false"
    return (f'{{"{c["name"]}", "{c["text"]}", {c["position"] - (1 << 31)}, {c["preset"] - (1 << 31)}, {c["choices"]}, '
            f'{flag(c["bipolar"])}, {flag(c["idle"])}, State::{state}, "{c["why"] or ""}"}}')


def bands(screen):
    rows = list(rows_of(screen))
    return [zlib.crc32(b"".join(rows[y:y + BAND])) for y in range(0, H, BAND)]


def main():
    out = ["// Made by docs/ux/push_device_page_2_reference.py: each reference picture's page and columns, and the CRC-32",
           "// of every 8 rows' RGB bytes. Don't edit: run it again after changing the design's renderer.", ""]
    for name, p, screen in cases():
        out.append(f'{{"{name}", {list(two.PAGES).index(p["page"])}, "{p["drum"]}", {{')
        out += [f"    {column(c)}," for c in p["params"]]
        out.append("}, {")
        out += [f'    "{key}",' for key in p["changed"]]
        out.append("}, {")
        sums = [f"0x{b:08X}u" for b in bands(screen)]
        out += ["    " + ", ".join(sums[i:i + 10]) + "," for i in range(0, len(sums), 10)]
        out.append("}},")
    OUT.write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
