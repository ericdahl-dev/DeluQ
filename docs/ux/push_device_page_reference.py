#!/usr/bin/env python3
"""The Push Device page's reference pictures as numbers, for the C++ page's pixel test.

    python3 docs/ux/push_device_page_reference.py
                       writes deluge/tests/unit/surface/push_device_page_reference.inc

For each case of push_device_page.py: its controls (what the hosted engine would say, positions as Deluge param values)
and a CRC-32 of every 8 rows of its picture, as RGB bytes. Run it again after changing the design's renderer.

The words in the OLED dock are a stand-in: SWING there is one pixel off what an OLED image doubled can show, so its rows
in the dock are black in the checksums, here and in the test.
"""
import zlib
from pathlib import Path

import push_device_page as device
from push_mix_page import BLACK, H, rows_of

OUT = Path(__file__).resolve().parents[2] / "deluge/tests/unit/surface/push_device_page_reference.inc"
BAND = 8


def cases():
    """Each case's name, what it was drawn from, and its picture."""
    drawn = {}
    draw = device.page

    def page(p):
        screen = draw(p)
        drawn[id(screen)] = p
        return screen
    device.page = page
    try:
        return [(name, drawn[id(screen)], screen) for name, screen in device.cases().items()]
    finally:
        device.page = draw


def control(c):
    state = "overridden" if c.get("overridden") else "automated" if c["automated"] else "set" if c["set"] else "unset"
    flag = lambda v: "true" if v else "false"
    return (f'{{"{c["name"]}", "{c["text"]}", {c["position"] - (1 << 31)}, {c["preset"] - (1 << 31)}, {c["choices"]}, '
            f'{flag(c["bipolar"])}, {flag(c["idle"])}, State::{state}}}')


def bands(p, screen):
    if p.get("dock"):
        screen.fill(352, 56, 256, 14, BLACK)
    rows = list(rows_of(screen))
    return [zlib.crc32(b"".join(rows[y:y + BAND])) for y in range(0, H, BAND)]


def main():
    out = ["// Made by docs/ux/push_device_page_reference.py: each reference picture's controls, and the CRC-32 of",
           "// every 8 rows' RGB bytes. Don't edit: run it again after changing the design's renderer.", ""]
    for name, p, screen in cases():
        out.append(f'{{"{name}", {{')
        out += [f"    {control(c)}," for c in p.get("controls", ())]
        out.append("}, {")
        sums = [f"0x{b:08X}u" for b in bands(p, screen)]
        out += ["    " + ", ".join(sums[i:i + 10]) + "," for i in range(0, len(sums), 10)]
        out.append("}},")
    OUT.write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
