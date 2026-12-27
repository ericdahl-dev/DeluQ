#!/usr/bin/env python3
"""HAZE's pictures as numbers, for the C++ pages' pixel tests.

    python3 docs/ux/push_haze_reference.py
                       writes deluge/tests/unit/surface/push_haze_reference.inc (what the Push's display shows)
                       and deluge/tests/unit/surface/hdmi_haze_reference.inc (the HDMI screen's box)

For each case of push_haze.py but STRETCH's, which isn't built: its name, and a CRC-32 of every 8 rows of its picture, as
RGB bytes. What the engine would say in each is in push_haze_cases.h, in numbers of its own. Run it again after changing the
design's renderer.

Those round the OLED are taken with nothing on it, and those under a menu without its first line: the design's stand-in
words are at places no OLED pixel can be.
"""
import push_everyday as everyday
import push_haze as haze
from hdmi_mix_page import H as HDMI_H, palette_rows
from push_mix_page import BLACK, H, rows_of
from push_song_compressor_reference import OUT, sums


def write(name, pictures):
    out = ["// Made by docs/ux/push_haze_reference.py: each reference picture's name and the CRC-32 of every 8 rows' RGB",
           "// bytes. Don't edit: run it again after changing the design's renderer.", ""]
    for case, rows, height in pictures:
        out += [f'{{"{case}", {{', *sums(rows, height, 10), "}},"]
    (OUT / name).write_text("\n".join(out) + "\n")


def cases():
    screens = haze.cases()
    del screens["28-later-stretch"]
    for name, screen in screens.items():
        if name.endswith("-menu"):
            screen.fill(352, 56, 256, 14, BLACK)
    return {**screens, "24-oled-frozen": haze.frozen_oled(everyday.oled_view(())),
            "25-oled-frozen-mute-held": haze.frozen_oled(everyday.oled_view((), held="MUTE")),
            "26-oled-nothing-sent": everyday.oled_view(()),
            "35-oled-let-go-ends": haze.frozen_oled(everyday.oled_view(()), f"{haze.NAME} {haze.ENDS}")}


if __name__ == "__main__":
    write("push_haze_reference.inc", [(name, list(rows_of(s)), H) for name, s in cases().items()])
    write("hdmi_haze_reference.inc", [("29-hdmi-frozen", list(palette_rows(haze.hdmi_frozen())), HDMI_H)])
