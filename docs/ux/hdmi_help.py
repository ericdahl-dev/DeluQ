#!/usr/bin/env python3
"""The HDMI screen's help page (docs/ux/hdmi-help-page.md; Dex n8a3drey): its words, from docs/manual.md, and its design.

The words are the manual's tables between the hdmi-help markers, and nowhere else: this makes hdmi_help_text.inc, which
the kiosk is built with, from them. hdmi_help_test.py, in CI, fails when the two differ. Run it after changing a table:

    python3 docs/ux/hdmi_help.py    # hdmi_help_text.inc, the pictures in hdmi-help-page/, and their checksums

Standard library only. The pictures reuse the Mix page's renderer, hdmi_mix_page.py.
"""
import re
import zlib
from pathlib import Path

import hdmi_mix_page as hdmi
import push_mix_page as push

HERE = Path(__file__).resolve().parent
MANUAL = HERE.parent / "manual.md"
SURFACE = HERE.parent.parent / "deluge/tests/unit/surface"
OUT = HERE / "hdmi-help-page"

# In the order of surface::hdmi::help::View (hdmi_help.h), after none
VIEWS = ("any", "song", "arranger", "clip", "note", "automation", "mix", "device", "songpage", "haze", "menu")
MOST_ROWS, CONTROL_CHARACTERS, DOES_CHARACTERS = 13, 22, 39

# The layout
TITLE_X, TITLE_Y, TITLE_SCALE = 24, 194, 8
ROW_Y, ROW_PITCH, ROW_SCALE = 290, 56, 5
CONTROL_X, DOES_X = 24, 714
CLOSE_Y = 1034
CLOSE = "SHIFT + SETUP: BACK TO THE TRACKS"


def pages(manual):
    """The manual's help tables: {view: (title, [(control, what it does)])}, in capitals. Raises ValueError, saying
    what is wrong, for one that the screen can't show."""
    parts = re.split(r"<!-- hdmi-help: (\w+) -->", manual)
    found = {}
    for view, text in zip(parts[1::2], parts[2::2]):
        if view == "end":
            break
        if view in found:
            raise ValueError(f"{view}: there twice")
        title = re.findall(r"^\*\*(.+)\*\*$", text, re.M)
        rows = [tuple(cell.strip().upper() for cell in line.strip("|").split("|"))
                for line in text.splitlines() if line.startswith("|")][2:]
        if len(title) != 1:
            raise ValueError(f"{view}: {len(title)} titles")
        found[view] = (title[0].upper(), rows)
        if not 1 <= len(rows) <= MOST_ROWS:
            raise ValueError(f"{view}: {len(rows)} rows; the screen has room for {MOST_ROWS}")
        for row in rows:
            if len(row) != 2 or not all(row):
                raise ValueError(f"{view}: not a control and what it does: {row}")
            for cell, room in zip(row, (CONTROL_CHARACTERS, DOES_CHARACTERS)):
                if len(cell) > room:
                    raise ValueError(f"{view}: {cell}: {len(cell)} characters; there is room for {room}")
        for char in "".join([title[0].upper(), *(cell for row in rows for cell in row)]).replace(" ", ""):
            if char not in hdmi.FONT:
                raise ValueError(f"{view}: the screen's font has no {char}")
    if tuple(found) != VIEWS:
        raise ValueError(f"the views are {tuple(found)}, not {VIEWS}")
    return found


def text_inc(found):
    """hdmi_help_text.inc: a Page for each view, in order."""
    out = ["// Made by docs/ux/hdmi_help.py from docs/manual.md, The help page. Don't edit: change the manual's table and run it",
           "// again. docs/ux/hdmi_help_test.py checks that they are the same.", ""]
    for view, (title, rows) in found.items():
        out.append('{"%s", %d, { // %s' % (title, len(rows), view))
        out += ['    {"%s", "%s"},' % row for row in rows]
        out.append("}},")
    return "\n".join(out) + "\n"


def screen(page, **over):
    """The help page under the header, with the popup's banner in its title's place while there is one."""
    s = hdmi.Screen()
    p = {**hdmi.BASE, "tracks": hdmi.tracks(over.pop("tracks", 8)), **over}
    hdmi.header(s, p)
    title, rows = page
    if p.get("popup"):
        hdmi.popup(s, p["popup"])
    else:
        s.text(TITLE_X, TITLE_Y, title, TITLE_SCALE, hdmi.WHITE)
    for i, (control, does) in enumerate(rows):
        y = ROW_Y + i * ROW_PITCH
        s.text(CONTROL_X, y, control, ROW_SCALE, hdmi.WHITE)
        s.text(DOES_X, y, does, ROW_SCALE, hdmi.TEXT)
    s.text(TITLE_X, CLOSE_Y, CLOSE, 4, hdmi.DIM)
    return s


def pictures():
    found = pages(MANUAL.read_text())
    out = {view: screen(page) for view, page in found.items()}
    # Full: 32 tracks, a long song name, recording, late in the song
    out["clip-full"] = screen(found["clip"], tracks=32, current="FIELD RECORDING 128", state="recording",
                              song="THE VERY LONG NAME OF A SONG 1", position="1070.1", bpm="174.5", external=True)
    out["clip-popup"] = screen(found["clip"], popup="FILTER FREQ: 32")
    return out


def reference_inc(screens):
    """Each picture's CRC-32 of every 8 rows' RGB bytes, as hdmi_mix_page.bands()."""
    out = ["// Made by docs/ux/hdmi_help.py: each reference picture's CRC-32 of every 8 rows' RGB bytes. Don't edit.", ""]
    for name, s in screens.items():
        rows = list(hdmi.palette_rows(s))
        crcs = ["0x%08Xu," % zlib.crc32(b"".join(rows[y:y + 8])) for y in range(0, hdmi.H, 8)]
        out.append('{"%s", {' % name)
        out += ["    " + " ".join(crcs[i:i + 8]) for i in range(0, len(crcs), 8)]
        out.append("}},")
    return "\n".join(out) + "\n"


if __name__ == "__main__":
    (SURFACE / "hdmi_help_text.inc").write_text(text_inc(pages(MANUAL.read_text())))
    OUT.mkdir(exist_ok=True)
    made = pictures()
    for name, s in made.items():
        push.png(OUT / f"{name}.png", hdmi.W, hdmi.H, hdmi.palette_rows(s))
    (SURFACE / "hdmi_help_reference.inc").write_text(reference_inc(made))
