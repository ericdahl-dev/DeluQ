#!/usr/bin/env python3
"""Renders the song's compressor mockups: docs/ux/push-song-compressor.md is the design, this is its picture.

    python3 docs/ux/push_song_compressor.py        writes docs/ux/push-song-compressor/*.png
    python3 docs/ux/push_song_compressor_test.py   checks the rules below against the firmware's formulas

Standard library only. The columns, bars and colors are the Device page's (push_device_page.py), the page keys and the
short top strip those of its settings (push_device_page_2.py), and the HDMI picture the Mix screen's own renderer's.
"""
import math
from pathlib import Path

import hdmi_mix_page as hdmi
import push_device_page as device
import push_device_page_2 as two
import push_mix_page as mix
from push_mix_page import AMBER, BLACK, BLUE, COLUMN, DIM, TEXT, TROUGH, W, WHITE, Screen, shortened, track_color, width

OUT = Path(__file__).resolve().parent / "push-song-compressor"

# --- The compressor's six knobs, as rms_feedback.h maps them (a knob's position over 128) ---
THRESH, RATIO, ATTACK, RELEASE, HPF, BLEND = range(6)
NAMES = ("THRESH", "RATIO", "ATTACK", "RELEASE", "SC HPF", "BLEND")
MOST = (128, 127, 128, 128, 128, 128)  # RATIO stops one short: at 128 the firmware divides by zero
FRESH = (0, 64, 5, 5, 0, 128)          # RMSFeedbackCompressor's own, a new song's


def attack_ms(n):
    return 0.5 + (math.exp(2 * n / 128) - 1) * 10


def release_ms(n):
    return 50 + (math.exp(2 * n / 128) - 1) * 50


def hpf_hz(n):
    return (math.exp(1.5 * n / 128) - 1) * 30


def ratio(n):
    return 1 / (1 - (0.5 + n / 128 / 2))


def text_of(i, n):
    if i == THRESH:
        return "OFF" if n == 0 else str(max(1, n * 50 // 128))
    if i == RATIO:
        return f"{ratio(n):.1f}:1" if ratio(n) < 9.95 else f"{ratio(n):.0f}:1"
    if i == ATTACK:
        return f"{attack_ms(n):.1f} MS"
    if i == RELEASE:
        return f"{release_ms(n):.0f} MS"
    if i == HPF:
        return "OFF" if n == 0 else f"{hpf_hz(n):.0f} HZ"
    return f"{100 * n // 128} %"


def off_of(pots):
    """Why the compressor does nothing, or None. BLEND first: with none of it in the mix the threshold doesn't matter."""
    return "NO BLEND" if pots[BLEND] == 0 else "NO THRESH" if pots[THRESH] == 0 else None


def columns(loaded=FRESH, turned=None):
    """The six columns; turned: a knob to its position. THRESH and BLEND are never idle: each can be what switches it on."""
    pots = [(turned or {}).get(i, v) for i, v in enumerate(loaded)]
    off = off_of(pots)
    place = lambda n: min(n << 25, device.TOP)
    out = []
    for i, name in enumerate(NAMES):
        why = off if i not in (THRESH, BLEND) else None
        out.append(dict(name=name, bipolar=False, choices=0, position=place(pots[i]), preset=place(loaded[i]),
                        set=i in (turned or {}), automated=False, text=text_of(i, pots[i]), idle=why is not None, why=why))
    return out, off


# --- The gain reduction, over columns 7 and 8 ---
METER_X, METER_Y, METER_W, METER_H = 730, 86, 220, 26


def along(db):
    """How far a reduction reaches: 20 px a dB to 8 dB, where glue is, then 5 px a dB to 20."""
    return min(math.floor((db * 20 if db <= 8 else 160 + (db - 8) * 5) + 0.5), METER_W)


def decibels(firmware):
    """The firmware's gainReduction byte (nepers times 16) in dB. Its own comment takes a neper for 4 dB; it is 8.69."""
    return firmware / 16 * 20 / math.log(10)


def reduction(s, db, hold, off=None, glue=False, banner=False):
    """db: how much is taken off now; hold: the most in the last 1.5 s, which the number says."""
    s.text(METER_X, 25, "GAIN REDUCTION", 2, DIM if off else WHITE)
    if glue and not banner:
        s.right(METER_X + METER_W, 62, "+ MST GLUE", 2, DIM)
    if off:
        if not banner:
            s.text(METER_X, 55, "OFF", 3, WHITE)
        s.text(METER_X, 93, off, 2, DIM)
        return
    number = math.floor(hold + 0.5)
    if not banner:
        device.value_text(s, METER_X, 55, f"-{number} DB" if number else "0 DB", WHITE)
    s.fill(METER_X, METER_Y, METER_W, METER_H, TROUGH)
    lit = along(db)
    if lit:
        s.fill(METER_X, METER_Y, lit, METER_H, AMBER)
    for tick in (2, 4, 6, 8, 12, 16):
        s.fill(METER_X + along(tick), METER_Y, 1, METER_H, BLACK)
        s.fill(METER_X + along(tick), METER_Y + METER_H, 1, 4, DIM)
    held = along(hold)
    if held >= 3:
        s.fill(METER_X + held - 3, METER_Y, 3, METER_H, WHITE)
    s.text(METER_X, 119, "0", 2, DIM)
    for tick in (4, 8):
        s.center(METER_X + along(tick) - 5, 119, 10, str(tick), 2, DIM)
    s.right(METER_X + METER_W, 119, "20", 2, DIM)


# --- The top strip ---
KEYS_END = 244  # the names begin after two page keys
SONG_KEY = 6    # the button over column 7


def song_key(s, chosen):
    """In the BPM's place, on every state of the Device page."""
    s.fill(720, 0, 120, 20, BLACK)
    mix.key(s, SONG_KEY, "SONG", chosen)


def said_of(p):
    """What stands in the song's place, first come first: (words, color, in a box, whether the name stays)."""
    held = p.get("held")
    if held == "delete" and any(c["set"] for c in p.get("columns", ())):
        return "TOUCH: RESET", WHITE, True, False
    if held in ("mute", "solo"):
        return f"{held.upper()} A TRACK", AMBER if held == "mute" else BLUE, True, False
    if held == "step" and p["page"] == "COMP":
        return "NOT PER STEP", WHITE, True, False
    if p.get("state") == "recording" and p["page"] == "COMP":
        return "NO AUTO", AMBER, False, True
    return None


def identity(s, p):
    words, color, box, stays = said_of(p) or ("SONG", WHITE, False, True)
    if box:
        s.fill(KEYS_END - 2, 0, width(words, 2) + 8, 20, color)
    s.text(KEYS_END + (2 if box else 0), 3, words, 2, BLACK if box else color)
    if stays:
        x = KEYS_END + width(words, 2) + 14
        s.text(x, 3, shortened(p["song"], ((504 if p.get("alarm") else 594) - x + 2) // 12).rstrip(), 2, TEXT)


def track_keys(s, selected, held=False):
    """The tracks. The song is shown, so none is filled; the selected one has the wide outline, and is filled again while
    Mute or Solo is held, whose tap is for it."""
    for i, t in enumerate(device.tracks(selected)):
        if t.get("selected") and not held:
            x, color = i * COLUMN + 2, track_color(t["hue"])
            s.fill(x, 140, 116, 20, color)
            s.fill(x + 2, 142, 112, 16, BLACK)
            s.center(x, 143, 116, shortened(t["name"], 9).rstrip(), 2, WHITE)
        else:
            mix.name_key(s, i, t, False)


def page(p):
    s = Screen()
    for i, name in enumerate(("COMP", "KNOBS")[:1 if p.get("clip_view") else 2]):
        mix.key(s, i, name, name == p["page"])
        if name == "COMP" and p["changed"]:
            s.fill(i * COLUMN + 104, 7, 6, 6, BLACK if name == p["page"] else TEXT)
    two.transport(s, p)
    song_key(s, True)
    identity(s, p)
    s.fill(4, 44, 952, 4, TEXT)
    if p["page"] == "COMP":
        for i, c in enumerate(p["columns"]):
            if p.get("held") == "step":
                c = {**c, "idle": True, "why": None}
            column(s, i, c, i == p.get("touched"), bool(p.get("popup")))
        reduction(s, p.get("db", 0), p.get("hold", p.get("db", 0)), p["off"], p.get("glue"),
                  bool(p.get("popup")))
    else:
        for i, knob in enumerate(p["gold"]):
            device.gold_knob(s, i, *knob[:2], TEXT, *knob[2:])
        s.center(240, 84, 480, p["line"], 2, WHITE)
        s.text(730, 25, "SCROLL X", 2, WHITE)
        s.text(850, 25, "SCROLL Y", 2, WHITE)
    track_keys(s, p.get("selected", 3), p.get("held") in ("mute", "solo"))
    if p.get("popup"):
        mix.popup(s, p["popup"])
    return s


def column(s, i, c, touched, banner):
    """The Device page's column, in the song's color, TEXT."""
    x = i * COLUMN
    ink = DIM if c["idle"] else WHITE
    if touched and not c["idle"]:
        s.fill(x + 2, 21, 116, 21, WHITE)
        s.text(x + 10, 25, c["name"], 2, BLACK)
    else:
        s.text(x + 10, 25, c["name"], 2, ink)
    if not banner:
        device.value_text(s, x + 10, 55, c["text"], ink)
    if not c["idle"]:
        device.bar(s, x, c, TEXT)
    elif c["why"]:
        s.text(x + 10, 93, c["why"], 2, DIM)


def case(turned=None, loaded=FRESH, **over):
    cells, off = columns(loaded, turned)
    return page({"page": "COMP", "song": "NIGHT BUS", "columns": cells, "off": off, "changed": bool(turned), **over})


def knobs(**over):
    return page({"page": "KNOBS", "song": "NIGHT BUS", "changed": False, "gold": (("MASTER LEVEL", 64), ("PAN", 64, True)),
                 "line": "ENCODERS 1 AND 2 TURN THE SONG", **over})


def with_song_key(s):
    song_key(s, False)
    return s


# --- The HDMI screen's small cell, under the dB scale's labels ---
CELL_X, CELL_Y = 8, 996


def hdmi_cell(s, db):
    s.text(CELL_X, CELL_Y, "COMP", 4, DIM)
    s.text(CELL_X + 92 - width(f"-{db}" if db else "0", 4), CELL_Y + 36, f"-{db}" if db else "0", 4, TEXT)
    return s


GLUED = {THRESH: 38, RATIO: 0, ATTACK: 40, RELEASE: 28, HPF: 96}
LOADED = (38, 0, 40, 28, 96, 128)
ALARM = (("AUDIO", "LOAD"), "93%", "alarm")


def cases():
    return {
        "off": case(),
        "comp": case(loaded=LOADED, db=2.6, hold=3.4),
        "turned": case(GLUED, db=2.6, hold=3.4, touched=0),
        "heavy": case({THRESH: 70, RATIO: 100, BLEND: 64}, db=13, hold=17.2),
        "none-now": case(loaded=LOADED, db=0),
        "blend-0": case({BLEND: 0}, LOADED),
        "glue-on": case(loaded=LOADED, db=2.6, hold=3.4, glue=True),
        "record-on": case(loaded=LOADED, db=2.6, hold=3.4, state="recording"),
        "step-held": case(loaded=LOADED, db=2.6, hold=3.4, held="step", clip_view=True),
        "delete-held": case(GLUED, db=2.6, hold=3.4, held="delete"),
        "mute-held": case(loaded=LOADED, db=2.6, hold=3.4, held="mute"),
        "alarm": case(loaded=LOADED, db=2.6, hold=3.4, alarm=ALARM),
        "clip-view": case(loaded=LOADED, db=2.6, hold=3.4, clip_view=True, selected=2),
        "popup": case(loaded=LOADED, db=2.6, hold=3.4, popup="SONG SAVED"),
        "knobs": knobs(),
        "sound-with-song-key": with_song_key(device.case("FM1-8P", 2, controls=device.fm18p(device.SOUNDTRACK))),
        "drum-with-song-key": with_song_key(two.case("SHAPE", "KICK")),
    }


def hdmi_pictures():
    normal = hdmi.cases()
    return {name: hdmi_cell(normal[source], 3) for name, source in (("hdmi", "normal"), ("hdmi-32", "tracks-32"))}


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        mix.png(OUT / f"{name}.png", W, mix.H, mix.rows_of(s))
    mix.contact_sheet(screens, OUT)
    for name, s in hdmi_pictures().items():
        mix.png(OUT / f"{name}.png", hdmi.W, hdmi.H, hdmi.palette_rows(s))
