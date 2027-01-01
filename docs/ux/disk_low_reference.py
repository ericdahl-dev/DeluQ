#!/usr/bin/env python3
"""The low disk's pictures as numbers, for the C++ pixel tests.

    python3 docs/ux/disk_low_reference.py
                       writes deluge/tests/unit/surface/disk_low_reference.inc (the Push's tag, x 0-151, y 0-19)
                       and deluge/tests/unit/surface/hdmi_disk_low_reference.inc (the HDMI header's left block, x 16-611,
                       y 62-158)

For each case of disk_low.py that has them: its name, and a CRC-32 of the place's RGB bytes. The tests check on their own
that nothing outside the place changes. Run it again after changing the design's renderer.
"""
import zlib
from pathlib import Path

import disk_low as low

OUT = Path(__file__).resolve().parents[2] / "deluge/tests/unit/surface"


def place(screen, width, x, y, w, h):
    rgb = b"".join(bytes(low.push.rgb(c)) for row in range(y, y + h)
                   for c in screen.px[row * width + x:row * width + x + w])
    return zlib.crc32(rgb)


def write(name, sums):
    out = ["// Made by docs/ux/disk_low_reference.py: each picture's name and the CRC-32 of its place's RGB bytes. Don't edit:",
           "// run it again after changing the design's renderer.", ""]
    out += [f'{{"{case}", 0x{value:08X}}},' for case, value in sums]
    (OUT / name).write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    write("disk_low_reference.inc", [(name, place(s, low.push.W, 0, 0, low.TAG_W, 20)) for name, s in
                                     low.push_cases().items() if name != "03-idle-after-mix"])
    write("hdmi_disk_low_reference.inc", [(name, place(s, low.hdmi.W, 16, 62, 596, 97)) for name, s in
                                          low.hdmi_cases().items()])
