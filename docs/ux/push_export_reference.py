#!/usr/bin/env python3
"""The export page's pictures as numbers, for the C++ pages' pixel tests.

    python3 docs/ux/push_export_reference.py
                       writes deluge/tests/unit/surface/push_export_page_reference.inc
                       and deluge/tests/unit/surface/hdmi_export_reference.inc (the HDMI screen's block)

For each case of push_export.py that is this page's own and is built: its name, and a CRC-32 of every 8 rows of its picture, as
RGB bytes. Run it again after changing the design's renderer.
"""
import zlib

import push_export as ex
import push_mix_page as mix
from push_mix_page import H, rows_of
from push_song_compressor_reference import OUT, sums

# Other pages' pictures, and those with the SYNTHS cell, which comes with the plugin.
LEFT_OUT = ("01-way-in-song-page", "28-power-cut-banner", "30-later-notes", "31-later-all-audio", "32-longest")


BLOCK = (16, 62, 612, 159)  # of the HDMI screen


def block(screen):
    x0, y0, x1, y1 = BLOCK
    rows = [b"".join(bytes(mix.rgb(c)) for c in screen.px[y * ex.hdmi.W + x0:y * ex.hdmi.W + x1]) for y in range(y0, y1)]
    return [f"0x{zlib.crc32(b''.join(rows[y:y + 8])):08X}u" for y in range(0, len(rows), 8)]


def main():
    out = ["// Made by docs/ux/push_export_reference.py: each reference picture's name and the CRC-32 of every 8 rows' RGB",
           "// bytes. Don't edit: run it again after changing the design's renderer.", ""]
    for name, screen in ex.cases().items():
        if name not in LEFT_OUT:
            out += [f'{{"{name}", {{', *sums(list(rows_of(screen)), H, 10), "}},"]
    (OUT / "push_export_page_reference.inc").write_text("\n".join(out) + "\n")
    cases = {**ex.hdmi_cases(), "most": ex.hdmi_screen("working", 0.99), "many": ex.hdmi_screen("check", 0, 120)}
    lines = [f'{{"{name}", {{{", ".join(block(screen))}}}}},' for name, screen in cases.items()]
    (OUT / "hdmi_export_reference.inc").write_text("\n".join(out[:3] + lines) + "\n")


if __name__ == "__main__":
    main()
