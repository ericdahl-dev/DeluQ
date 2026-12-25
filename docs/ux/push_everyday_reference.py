#!/usr/bin/env python3
"""The reference pictures of the frame round the OLED (push-everyday.md, sections 1 to 3) as numbers, for the C++
view's pixel test.

    python3 docs/ux/push_everyday_reference.py
                       writes deluge/tests/unit/surface/push_oled_view_reference.inc
                       and push_oled_view_frames.inc, the OLED images in them

For each such case of push_everyday.py: what it shows and a CRC-32 of every 8 rows of its picture, as RGB bytes. Run it
again after changing the design's renderer.

The designs' stand-in words for the OLED are at places no OLED pixel at 3x can be, so those cases are taken with nothing
on the OLED; the firmware's real frames (push-everyday/oled) are compared as they are.
"""
import zlib
from pathlib import Path

import push_everyday as day
from push_mix_page import H, rows_of

OUT = Path(__file__).resolve().parents[2] / "deluge/tests/unit/surface/push_oled_view_reference.inc"
FRAMES = OUT.with_name("push_oled_view_frames.inc")
BAND = 8


def cases():
    """Each case's name, what oled_view() was given, and its picture."""
    drawn = {}
    draw = day.oled_view

    def oled_view(lines, select=2, master=None, held=None, on=(), late=False, unsaved=None, **change):
        lines = lines if isinstance(lines, str) else ()
        screen = draw(lines, select, master, held, on, late, unsaved, **change)
        drawn[id(screen)] = dict(oled=lines or "", master=master or day.VOLUME, held=held, late=late, on=on, unsaved=unsaved,
                                 change=change)
        return screen
    day.oled_view = oled_view
    try:
        screens = day.cases()
        more = {"muted": oled_view((), mute=True), "every-key": oled_view((), on=day.KEYS),
                "solo-held-clip-off": oled_view((), held="SOLO", off=True),
                **{f"volume-{v}": oled_view((), master={**day.VOLUME, "volume": v}) for v in (0, 1, 3, 127, 128)}}
        return [(name, drawn[id(s)], s) for name, s in {**screens, **more}.items()
                if id(s) in drawn]
    finally:
        day.oled_view = draw


def text(words):
    return '"' + words + '"'


def flag(v):
    return "true" if v else "false"


def master(m):
    if "act" in m:
        under = m.get("how", "")
        return (f'{{.shift = true, .does = {text(m["act"])}, .under = {text(under)}, '
                f'.lasting = {flag(under == day.LASTING)}, .stops = {flag(m.get("stop"))}, '
                f'.touched = {flag(m.get("touched"))}}}')
    if m["does"] == "SONG VOLUME":
        return (f'{{.under = {text(m.get("hint", ""))}, .touched = {flag(m.get("touched"))}, '
                f'.volume = {m["volume"]}}}')
    return f'{{.does = {text(m["does"])}, .under = {text(m.get("how", ""))}}}'


def main():
    out = ["// Made by docs/ux/push_everyday_reference.py: what each reference picture shows, and the CRC-32 of every 8",
           "// rows' RGB bytes. Don't edit: run it again after changing the design's renderer.", ""]
    for name, p, screen in cases():
        rows = list(rows_of(screen))
        sums = [f'0x{zlib.crc32(b"".join(rows[y:y + BAND])):08X}u' for y in range(0, H, BAND)]
        keys = ", ".join(flag(k in p["on"]) for k in day.KEYS)
        out.append(f'{{"{name}", {text(p["oled"])}, {flag(p["change"].get("mute"))}, {flag(p["change"].get("off"))}, '
                   f'{text(", ".join(p["unsaved"] or ()))}, {{{keys}}}, {text(p["held"] or "")}, {flag(p["late"])},')
        out.append(f'    {master(p["master"])}, {{')
        out += ["    " + ", ".join(sums[i:i + 10]) + "," for i in range(0, len(sums), 10)]
        out.append("}},")
    OUT.write_text("\n".join(out) + "\n")
    frames = ["// Made by docs/ux/push_everyday_reference.py: OLED images the firmware drew (docs/ux/push-everyday/oled).", ""]
    for frame in sorted(day.FRAMES.glob("*.txt")):
        data = b"".join(bytes.fromhex(line) for line in frame.read_text().split())
        frames.append(f'{{"{frame.stem}", {{')
        frames += ["    " + ", ".join(f"0x{b:02X}" for b in data[i:i + 20]) + "," for i in range(0, len(data), 20)]
        frames.append("}},")
    FRAMES.write_text("\n".join(frames) + "\n")


if __name__ == "__main__":
    main()
