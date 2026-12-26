#!/usr/bin/env python3
"""Renders the M24 synth's Device page: docs/ux/push-device-page-m24.md is the design, this is its picture.

    python3 docs/ux/push_device_page_m24.py             writes docs/ux/push-device-page-m24/*.png
    python3 docs/ux/push_device_page_m24_test.py        checks the rules
    python3 docs/ux/push_device_page_m24_reference.py   writes the C++ page's references

Standard library only. The models, their groups, names and lines are read from the engine's own table
(deluge/hosted/m24/m24_labels.h), those that play in this build alone; the controls' values are examples.
"""
import re
from pathlib import Path

import push_device_page as device
import push_device_page_2 as two
import push_mix_page as mix
from push_mix_page import BLACK, COLUMN, DIM, TEXT, W, WHITE, Screen, track_color, width

OUT = Path(__file__).resolve().parent / "push-device-page-m24"
LABELS = Path(__file__).resolve().parents[2] / "deluge/hosted/m24/m24_labels.h"


def models():
    """The map, in its order: the models this build plays, with their knobs 2, 3, 4 and 8."""
    row = re.compile(r'^    \{(\d+), (true|false), "([^"]+)", "([^"]+)", \{([^}]*)\}, "([^"]+)"', re.M)
    return [dict(number=int(n), group=g, name=m, knobs=re.findall(r'"([^"]*)"', k), line=line)
            for n, plays, g, m, k, line in row.findall(LABELS.read_text()) if plays == "true"]


M = models()
GROUPS = list(dict.fromkeys(m["group"] for m in M))
BY = {m["name"]: m for m in M}


def undo(was, let_go):
    """The strip while a model is chosen: what Undo brings back, with KNOBS if any set by hand was let go of."""
    return f"UNDO: {was}" + (" + KNOBS" if let_go else "")


def place(v):
    return min(int(v * two.TOP / 100), two.TOP)


def c(name, text, v, home=None, set_=False, why=None, bipolar=False, choices=0, auto=False):
    return dict(name=name, text=text, position=place(v) if not choices else device.choice_position(v, choices),
                preset=place(v if home is None else home) if not choices else device.choice_position(v if home is None else home, choices),
                set=set_, automated=auto, idle=why is not None, why=why, bipolar=bipolar, choices=choices)


def model_control(name, was=None, auto=False):
    """MODEL as a control: its place on the map from 0 to 100 %."""
    at = lambda n: list(BY).index(n) * 100 / (len(BY) - 1)
    return c("MODEL", name, at(name), at(was or name), bool(was) or bool(auto), auto=bool(auto))


def model_cell(s, name, hue, was=None, auto=False):
    """Column 1: the model's name, 3x to 6 characters, else 2x, and an ordinary bar: its place on the map."""
    s.text(10, 25, "MODEL", 2, WHITE)
    big = len(name) <= 6 and " " not in name
    s.text(10, 55 if big else 62, name, 3 if big else 2, WHITE)
    device.bar(s, 0, model_control(name, was, auto), track_color(hue))
    if auto:
        s.fill(6, 116, 54, 18, track_color(hue)); s.text(10, 118, "AUTO", 2, BLACK)


def model_map(s, name, was, hue):
    """While MODEL is turned: all of them, a column a group; the one chosen filled, the one it was outlined."""
    s.fill(0, 21, W, 22, BLACK); s.fill(0, 48, W, 91, BLACK)
    s.fill(2, 21, 116, 21, WHITE); s.text(10, 25, "MODEL", 2, BLACK)
    s.text(130, 25, BY[name]["line"], 2, WHITE)
    for i, g in enumerate(GROUPS):
        x = i * COLUMN
        s.text(x + 10, 50, g, 2, DIM)
        for row, m in enumerate([m for m in M if m["group"] == g]):
            y = 65 + row * 18  # the last ends at 136, clear of the name keys
            if m["name"] == name:
                s.fill(x + 4, y, 112, 18, track_color(hue))
            elif m["name"] == was:
                s.frame(x + 4, y, 112, 18, WHITE)
            s.text(x + 10, y + 2, m["name"], 2, BLACK if m["name"] == name else WHITE)


def page(p):
    s, hue = Screen(), p["hue"]
    for i, name in enumerate(("MAIN", "SHAPE")):
        mix.key(s, i, name, name == p["page"])
        if name in p.get("changed", ()):
            s.fill(i * COLUMN + 104, 7, 6, 6, BLACK if name == p["page"] else TEXT)
    two.transport(s, p); device.song_key(s, False)
    if p.get("map"):
        s.text(246, 3, undo(p["was"], p.get("let_go")), 2, TEXT)
    elif p.get("stays"):
        s.text(246, 3, "AUTO STAYS", 2, WHITE)
    else:
        s.text(244, 3, "M24", 2, WHITE); s.text(244 + 34 + 14, 3, p["sound"], 2, TEXT)
    s.fill(4, 44, 952, 4, track_color(hue))
    if p["page"] == "MAIN":
        model_cell(s, p["model"], hue, p.get("was"), p.get("auto"))
        if p.get("touched"):
            s.fill(2, 21, 116, 21, WHITE); s.text(10, 25, "MODEL", 2, BLACK)
    for i, cell in enumerate(p["cells"], 1 if p["page"] == "MAIN" else 0):
        if cell:
            two.column(s, i, cell, hue)
    if p.get("map"):
        model_map(s, p["model"], p["was"], hue)
    if p.get("drums"):
        two.drum_keys(s, 0, p["drums"] - 1, hue)
    else:
        for i, t in enumerate(p["tracks"]):
            mix.name_key(s, i, t, False)
    return s


def tracks(sel, name):
    rows = [("TR-808", "KIT", 0), ("A02 ACID", "SYNTH", 14), (name, "SYNTH", 45), ("RHODES", "SYNTH", 64),
            ("T10 ORGAN 2", "SYNTH", 92), ("MIDI 3", "MIDI", 110), ("VOX", "AUDIO", 150), ("CV 1", "CV", 172)]
    out = [dict(number=i + 1, name=n, kind=k, hue=h) for i, (n, k, h) in enumerate(rows)]
    out[sel]["selected"] = True
    return out


def synth(model, sound, cells, **over):
    return page({"page": "MAIN", "model": model, "sound": sound, "hue": 45, "cells": cells, "tracks": tracks(2, sound), **over})


env = lambda why=None, e=0, d=50, dt="1.10 s", su=0, set_=False: [
    c("ENV AMT", f"{'+' if e else ''}{e} %", 50 + e / 2, why=why, bipolar=True), c("DECAY", dt, d, why=why, set_=set_, home=d - 14 if set_ else None),
    c("SUSTAIN", f"{su} %", su, why=why)]
FILTER = [c("RES", "RES:68 SLOPE:24", 12, bipolar=True), c("CUTOFF", "+19 ST", 36), c("WAVE", "SAW", 25), *env(e=55, d=42, dt="620 ms"), c("HIGHS", "OFF", 0)]
TURNED = [c("RES", "RES:68 SLOPE:24", 12, bipolar=True), c("CUTOFF", "+48 ST", 60, 36, True), c("WAVE", "SQUARE", 50, 25, True), *env(e=55, d=56, dt="1.60 s", set_=True),
          c("HIGHS", "OFF", 0)]
CHORDS = [c("CHORD", "MIN7", 4, choices=11) | dict(choices=0, position=place(41), preset=place(41)), c("INVERT", "30 %", 30), c("WAVE", "ORGAN", 15),
          *env(d=62, dt="2.10 s"), c("ROOT", "OFF", 0)]
WIRE = [c("MATERIAL", "25 %", 25), c("BRIGHT", "45 %", 45), c("LENGTH", "62 %", 62), *env(why="OWN ENV", dt="--"), c("PICK", "OFF", 0)]
KICK = [c("PUNCH", "30 %", 30), c("TONE", "50 %", 50), c("DECAY", "50 %", 50), c("PITCH", "0 ST", 50, bipolar=True), None, None, c("KICK 2", "OFF", 0)]
KICKED = [c("PUNCH", "72 %", 72, 30, True), c("TONE", "50 %", 50), c("DECAY", "64 %", 64, 50, True), c("PITCH", "-2 ST", 46, 50, True, bipolar=True), None, None,
          c("KICK 2", "OFF", 0)]
KNOBS = [c("KNOB 2", "76 %", 76, auto=False), c("KNOB 3", "36 %", 36, 36, True, auto=True), c("KNOB 4", "25 %", 25), *env(d=42, dt="620 ms"),
         c("KNOB 8", "OFF", 0)]
BELL = [c("MATERIAL", "30 %", 30), c("BRIGHT", "40 %", 40), c("LENGTH", "55 %", 55), *env(why="OWN ENV", dt="--"), c("STRIKE", "OFF", 0)]
SHAPE = [c("ATTACK", "OFF", 0), c("RELEASE", "DECAY", 0), c("DARKEN", "50 %", 50), c("VEL TONE", "20 %", 20),
         c("VOICES", "6", 5, choices=8), c("GLIDE", "OFF", 0), c("FINE", "0 CT", 50, bipolar=True), c("LEVEL", "96", 76)]
STAYS = [c("MATERIAL", "30 %", 30), c("BRIGHT", "36 %", 36, 40, True, auto=True), c("LENGTH", "55 %", 55), *env(why="OWN ENV", dt="--"), c("STRIKE", "OFF", 0)]


def cases():
    return {
        "1-melodic": synth("FILTER", "M01 RUBBER BASS", FILTER),
        "1-melodic-turned": synth("FILTER", "M01 RUBBER BASS", TURNED, changed=("MAIN",)),
        "1-chords": synth("CHORDS", "M18 HOUSE STAB", CHORDS),
        "1-own-envelope": synth("PLUCK", "M24 STEEL WIRE", WIRE),
        "1-drum": page({"page": "MAIN", "model": "KICK", "sound": "KICK", "hue": 0, "cells": KICK, "drums": 1}),
        "1-drum-turned": page({"page": "MAIN", "model": "KICK", "sound": "KICK", "hue": 0, "cells": KICKED, "drums": 1, "changed": ("MAIN",)}),
        "model-touched": synth("FILTER", "M01 RUBBER BASS", TURNED, changed=("MAIN",), touched=True),
        "model-turned": synth("BELL", "M01 RUBBER BASS", BELL, map=True, was="FILTER", let_go=True, changed=("MAIN",)),
        "model-chosen": synth("BELL", "M01 RUBBER BASS", BELL, was="FILTER", changed=("MAIN",)),
        "model-automated": synth("FILTER", "M01 RUBBER BASS", KNOBS, auto=True, changed=("MAIN",)),
        "auto-stays": synth("BELL", "M01 RUBBER BASS", STAYS, was="FILTER", stays=True, changed=("MAIN",)),
        "2-shape": synth("FILTER", "M01 RUBBER BASS", SHAPE, page="SHAPE"),
    }


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        mix.png(OUT / f"{name}.png", W, mix.H, mix.rows_of(s))
    mix.contact_sheet(screens, OUT)
