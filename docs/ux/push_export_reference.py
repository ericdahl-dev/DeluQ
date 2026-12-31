#!/usr/bin/env python3
"""The export page's pictures as numbers, for the C++ page's pixel tests.

    python3 docs/ux/push_export_reference.py
                       writes deluge/tests/unit/surface/push_export_page_reference.inc

For each case of push_export.py that is this page's own and is built: its name, and a CRC-32 of every 8 rows of its picture, as
RGB bytes. Run it again after changing the design's renderer.
"""
import push_export as ex
from push_mix_page import H, rows_of
from push_song_compressor_reference import OUT, sums

# Other pages' pictures, and those with the SYNTHS cell, which comes with the plugin.
LEFT_OUT = ("01-way-in-song-page", "28-power-cut-banner", "30-later-notes", "31-later-all-audio", "32-longest")


def main():
    out = ["// Made by docs/ux/push_export_reference.py: each reference picture's name and the CRC-32 of every 8 rows' RGB",
           "// bytes. Don't edit: run it again after changing the design's renderer.", ""]
    for name, screen in ex.cases().items():
        if name not in LEFT_OUT:
            out += [f'{{"{name}", {{', *sums(list(rows_of(screen)), H, 10), "}},"]
    (OUT / "push_export_page_reference.inc").write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
