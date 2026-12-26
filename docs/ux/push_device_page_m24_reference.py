#!/usr/bin/env python3
"""M24's Device page pictures as numbers, for the C++ page's pixel test.

    python3 docs/ux/push_device_page_m24_reference.py
                       writes deluge/tests/unit/surface/push_device_page_m24_reference.inc

For each case of push_device_page_m24.py: the page shown, the sound, the place on the map of the model that plays and of the
one it was at the touch, whether knobs were let go of, the shown page's columns (what the engine would say, positions
as Deluge param values) and a CRC-32 of every 8 rows of its picture, as RGB bytes. Run it again after changing the
design's renderer or the engine's table of models.
"""
import zlib
from pathlib import Path

import push_device_page_m24 as m24
from push_device_page_2_reference import column
from push_mix_page import H, rows_of

OUT = Path(__file__).resolve().parents[2] / "deluge/tests/unit/surface/push_device_page_m24_reference.inc"
BAND = 8


def cases():
    """Each case's name, what it was drawn from, and its picture."""
    drawn = {}
    draw = m24.page

    def page(p):
        screen = draw(p)
        drawn[id(screen)] = p
        return screen
    m24.page = page
    try:
        screens = m24.cases()
        return [(name, drawn[id(screen)], screen) for name, screen in screens.items()]
    finally:
        m24.page = draw


def main():
    out = ["// Made by docs/ux/push_device_page_m24_reference.py: each reference picture's page, place on the map and columns, and",
           "// the CRC-32 of every 8 rows' RGB bytes. Don't edit: run it again after changing the design's renderer.", ""]
    at = list(m24.BY).index
    for name, p, screen in cases():
        flag = lambda v: "true" if v else "false"
        out.append(f'{{"{name}", {0 if p["page"] == "MAIN" else 1}, "{p["sound"]}", {at(p["model"])}, '
                   f'{at(p.get("was") or p["model"])}, {flag(p.get("let_go"))}, {{')
        cells = p["cells"]
        if p["page"] == "MAIN":
            cells = [m24.model_control(p["model"], p.get("was"), p.get("auto"))] + cells
        out += [f"    {column(c)}," for c in cells]
        out.append("}, {")
        rows = list(rows_of(screen))
        sums = [f"0x{zlib.crc32(b''.join(rows[y:y + BAND])):08X}u" for y in range(0, H, BAND)]
        out += ["    " + ", ".join(sums[i:i + 10]) + "," for i in range(0, len(sums), 10)]
        out.append("}},")
    OUT.write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
