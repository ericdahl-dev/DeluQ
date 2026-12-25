#!/usr/bin/env python3
"""The Push's start screen (push-everyday.md, section 8) as numbers, for the C++ screen's pixel test.

    python3 docs/ux/push_start_screen_reference.py
                       writes deluge/tests/unit/surface/push_start_screen_reference.inc

A CRC-32 of every 8 rows of the picture, as RGB bytes. Run it again after changing the design's renderer.
"""
import zlib
from pathlib import Path

import push_everyday as day
from push_mix_page import H, rows_of

OUT = Path(__file__).resolve().parents[2] / "deluge/tests/unit/surface/push_start_screen_reference.inc"
BAND = 8


def main():
    rows = list(rows_of(day.start_screen(day.BUILD)))
    sums = [f'0x{zlib.crc32(b"".join(rows[y:y + BAND])):08X}u' for y in range(0, H, BAND)]
    out = ["// Made by docs/ux/push_start_screen_reference.py: the CRC-32 of every 8 rows' RGB bytes of the start screen's",
           f"// picture, for build {day.BUILD}. Don't edit: run it again after changing the design's renderer.", ""]
    out += [", ".join(sums[i:i + 10]) + "," for i in range(0, len(sums), 10)]
    OUT.write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
