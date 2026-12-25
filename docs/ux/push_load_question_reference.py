#!/usr/bin/env python3
"""The reference pictures of the load question and of the screens while it saves and loads (push-everyday.md, section 5)
as numbers, for the C++ display's pixel test.

    python3 docs/ux/push_load_question_reference.py
                       writes deluge/tests/unit/surface/push_load_question_reference.inc

For each such case of push_everyday.py: its name and a CRC-32 of every 8 rows of its picture, as RGB bytes. Run it again
after changing the design's renderer.
"""
import zlib
from pathlib import Path

import push_everyday as day
from push_mix_page import H, rows_of

OUT = Path(__file__).resolve().parents[2] / "deluge/tests/unit/surface/push_load_question_reference.inc"
BAND = 8


def main():
    out = ["// Made by docs/ux/push_load_question_reference.py: each reference picture's name, and the CRC-32 of every 8",
           "// rows' RGB bytes. Don't edit: run it again after changing the design's renderer.", ""]
    for name, screen in day.cases().items():
        if not name.startswith("load-"):
            continue
        rows = list(rows_of(screen))
        sums = [f'0x{zlib.crc32(b"".join(rows[y:y + BAND])):08X}u' for y in range(0, H, BAND)]
        out.append(f'{{"{name}", {{')
        out += ["    " + ", ".join(sums[i:i + 10]) + "," for i in range(0, len(sums), 10)]
        out.append("}},")
    OUT.write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
