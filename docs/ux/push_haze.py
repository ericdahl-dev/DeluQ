#!/usr/bin/env python3
"""Renders the mockups of HAZE, the song's texture effect: docs/ux/push-haze.md is the design, this is its picture.

    python3 docs/ux/push_haze.py             writes docs/ux/push-haze/*.png and its contact sheet
    python3 docs/ux/push_haze_test.py        checks the rules below against the design's worked examples
    python3 docs/ux/push_haze_reference.py   the pictures as numbers, for the C++ pages' pixel tests

Standard library only. The glyphs, colors, bars and keys are the other pages' own renderers'. Values are examples, worked
out by the formulas of the design's section 10.
"""
from pathlib import Path

import hdmi_mix_page as hdmi
import push_button_leds as leds
import push_device_page as device
import push_device_page_2 as two
import push_device_page_m24 as m24
import push_everyday as everyday
import push_mix_page as mix
import push_song_compressor as comp
from push_mix_page import AMBER, BLACK, BLUE, COLUMN, DIM, LINE, TEXT, W, WHITE, Screen, track_color, width

OUT = Path(__file__).resolve().parent / "push-haze"
NAME = "HAZE"
MODES = ("GRANULAR", "DELAY")  # the third key is STRETCH's, later
TOP = device.TOP
MEMORY = 1022  # ms: 32696 samples at 32 kHz


# --- What the engine would say (design.md, section 10) ---
def place(v):
    return min(int(v * TOP + 0.5), TOP)


def ratio(semitones):
    return 2 ** (semitones / 12)


def grain_ms(size, semitones=0):
    """SIZE from 0 to 1, as it sounds: an upward pitch leaves less of the memory to a grain."""
    ms, r = 32 * 2 ** (3.4 * size), ratio(semitones)
    return min(ms, MEMORY / 4 / r) if r > 1 else ms


def position_ms(at, size, semitones=0):
    return at * (MEMORY - grain_ms(size, semitones) * (1 + ratio(semitones)))


NOTES = (("1/32", 1 / 8), ("1/16T", 1 / 6), ("1/16", 1 / 4), ("1/8T", 1 / 3), ("1/16.", 3 / 8), ("1/8", 1 / 2), ("1/4T", 2 / 3),
         ("1/8.", 3 / 4), ("1/4", 1), ("1/2T", 4 / 3), ("1/4.", 3 / 2), ("1/2", 2))  # in quarter notes


def notes_that_fit(bpm):
    return [n for n, quarters in NOTES if quarters * 60000 / bpm <= MEMORY - 6]


def sounding(note, bpm):
    """A note too long for the memory at this tempo sounds at half its length, or half again. A half that isn't in the list
    gives way to the next shorter that is, or to the shortest. MAX: not even that fits, and the memory's length sounds."""
    fit = notes_that_fit(bpm)
    if not fit:
        return "MAX"
    while note not in fit:
        half = dict(NOTES)[note] / 2
        note = next((n for n, q in reversed(NOTES) if q <= half + 1e-6), NOTES[0][0])
    return note


def steps_back(loop, bpm):
    """How many sixteenths back the frozen loop can begin."""
    heard = sounding(loop, bpm)
    return 0 if heard == "MAX" else int((MEMORY / (60000 / bpm) - dict(NOTES)[heard]) * 4 + 1e-6)


def tone_text(v):
    """0 to 1: left of the middle a lowpass, right of it a highpass."""
    if v == 0.5:
        return "OPEN"
    hz = 16000 * 2 ** (18 * (v - 0.5)) if v < 0.5 else 8000 * 2 ** (18 * (v - 1))
    said = f"{hz:.0f}" if hz < 1000 else f"{hz / 1000:.1f}K" if hz < 9950 else f"{hz / 1000:.0f}K"
    return ("LP " if v < 0.5 else "HP ") + said


def cell(name, text, v, home=None, set_=False, bipolar=False, why=None, under=None):
    """under: words below the bar, (text, color)."""
    return dict(name=name, text=text, position=place(v), preset=place(v if home is None else home), set=set_, bipolar=bipolar,
                choices=0, automated=False, idle=why is not None, why=why, under=under)


def percent(name, v, home=None, **more):
    return cell(name, f"{round(v * 100)} %", v, home, home is not None, **more)


def pitch(st, home=None):
    at = lambda s: 0.5 + s / 48
    return cell("PITCH", f"{'+' if st > 0 else ''}{st} ST", at(st), None if home is None else at(home), home is not None, True)


def level(db, home=None):
    at = lambda d: 0 if d is None else (d + 49) / 55
    return cell("RETURN", "OFF" if db is None else f"{'+' if db > 0 else ''}{db} DB", at(db), None if home is None else at(home), home is not None)


GRAN = dict(at=.15, size=.71, st=0, density=.5, smooth=.7, feedback=.25, reverb=.35, db=0)
ECHO = dict(time="1/8.", loop="1/4", st=0, blur=0.0, tone=.5, feedback=.35, reverb=.1, db=0)


def granular(turned=(), frozen=False, limited=False, **over):
    v, own = {**GRAN, **over}, lambda key: GRAN[key] if key in over and over[key] != GRAN[key] else None
    out = [cell("POSITION", f"{position_ms(v['at'], v['size'], v['st']):.0f} MS", v["at"], own("at"), own("at") is not None),
           cell("SIZE", f"{grain_ms(v['size'], v['st']):.0f} MS", v["size"], own("size"), own("size") is not None),
           pitch(v["st"], own("st")),
           percent("DENSITY", v["density"], own("density"), under=("LIMITED", AMBER) if limited else None),
           percent("SMOOTH", v["smooth"], own("smooth")),
           percent("FEEDBACK", v["feedback"], own("feedback"), why="FROZEN" if frozen else None),
           percent("REVERB", v["reverb"], own("reverb")), level(v["db"], own("db"))]
    return silenced(out) if v["db"] is None else out


def silenced(cells):
    return [{**c, "idle": True, "why": "NO RETURN", "under": None} for c in cells[:7]] + cells[7:]


def note_cell(name, note, bpm, home, under=None):
    fit, heard = notes_that_fit(bpm), sounding(note, bpm)
    at = lambda n: fit.index(n) / max(len(fit) - 1, 1) if n in fit else 1  # its place among those that fit
    if heard != note:
        under = ("FOR " + note, DIM)
    return cell(name, heard, at(heard), at(home), note != home, under=under)


def delay(frozen=False, back=0, bpm=126, **over):
    v, own = {**ECHO, **over}, lambda key: ECHO[key] if key in over and over[key] != ECHO[key] else None
    if frozen:  # performance, not a value of the song: always an outline
        most = steps_back(v["loop"], bpm)
        back = min(back, most)
        first = cell("POSITION", f"-{back}/16" if back else "NEWEST", back / max(most, 1), why=None if most else "NO ROOM")
    else:
        first = note_cell("TIME", v["time"], bpm, ECHO["time"])
    out = [first, note_cell("LOOP", v["loop"], bpm, ECHO["loop"], None if frozen else ("AT FREEZE", DIM)), pitch(v["st"], own("st")),
            percent("BLUR", v["blur"], own("blur")), cell("TONE", tone_text(v["tone"]), v["tone"], own("tone"), own("tone") is not None, True),
            percent("FEEDBACK", v["feedback"], own("feedback"), why="FROZEN" if frozen else None),
            percent("REVERB", v["reverb"], own("reverb")), level(v["db"], own("db"))]
    return silenced(out) if v["db"] is None else out


# --- HAZE's page ---
IDENTITY = 364  # after three keys, though there are two: the third is STRETCH's


def frozen_box(s, x, words="FROZEN"):
    s.fill(x, 0, width(words, 2) + 8, 20, WHITE)
    s.text(x + 4, 3, words, 2, BLACK)
    return x + width(words, 2) + 8


ENDS = "LET GO: ENDS"  # as Mute's LET GO: NOTHING


def identity(s, p):
    held = p.get("held")
    if held == "delete":
        words, color = "TOUCH: RESET", WHITE
    elif held in ("mute", "solo"):
        words, color = f"{held.upper()} A TRACK", AMBER if held == "mute" else BLUE
    elif held == "step":
        words, color = "NOT PER STEP", WHITE
    elif p.get("ends"):  # Convert held for more than 0.4 s
        words, color = ENDS, WHITE
    else:
        s.text(IDENTITY, 3, NAME, 2, WHITE)
        x = IDENTITY + width(NAME, 2) + 14
        if p.get("frozen"):
            x = frozen_box(s, x - 4) + 14
        if p.get("state") == "recording":
            words, color = "NO AUTO", AMBER
        elif p.get("kit") and not p.get("frozen"):  # "TR-808: 12"
            words, color = p["kit"], TEXT
        elif p.get("unsent"):
            words, color = "NO TRACK SENDS", DIM
        else:
            return
        if x + width(words, 2) <= (508 if p.get("alarm") else 598):  # else it gives way to the readout, whole
            s.text(x, 3, words, 2, color)
        return
    s.fill(IDENTITY - 2, 0, width(words, 2) + 8, 20, color)
    s.text(IDENTITY + 2, 3, words, 2, BLACK)
    if p.get("frozen") and not p.get("ends") and not p.get("alarm"):
        frozen_box(s, 516)


def column(s, i, c, touched=False, banner=False, color=TEXT):
    if c is None:  # a drum with no sound of its own
        s.text(i * COLUMN + 10, 93, "NO SEND", 2, DIM)
        return
    x, ink = i * COLUMN, DIM if c["idle"] else WHITE
    assert width(c["name"], 2) <= 106 and all(width(w, 2) <= 106 for w in (c["why"] or "", (c["under"] or ("",))[0])), c
    first, _, rest = c["text"].partition(" ")
    assert width(first, 3) + (4 + width(rest, 2) if rest else 0) <= 108, c["text"]
    if touched and not c["idle"]:
        s.fill(x + 2, 21, 116, 21, WHITE)
    s.text(x + 10, 25, c["name"], 2, BLACK if touched and not c["idle"] else ink)
    if not banner:
        device.value_text(s, x + 10, 55, c["text"], ink)
    if c["idle"]:
        s.text(x + 10, 93, c["why"], 2, DIM)
        return
    device.bar(s, x, c, color)
    if c["under"]:
        s.text(x + 10, 118, c["under"][0], 2, c["under"][1])


def page(p):
    s = Screen()
    for i, name in enumerate(p.get("modes", MODES)):
        if not p.get("drums"):
            mix.key(s, i, name, name == p["mode"])
            if name in p.get("changed", ()):
                s.fill(i * COLUMN + 110, 7, 6, 6, BLACK if name == p["mode"] else TEXT)
    two.transport(s, p)
    if p.get("back"):
        s.fill(6 * COLUMN, 0, COLUMN, 20, BLACK)
        mix.key(s, 6, "BACK", False)
    else:
        device.song_key(s, False)
    identity(s, p)
    kit = device.tracks(p.get("selected", 3))[p.get("selected", 3)]["kind"] == "KIT"
    if kit:
        s.fill(840, 0, 120, 20, BLACK)
        mix.key(s, 7, "DRUMS 1/2" if p.get("drums") else "DRUMS", bool(p.get("drums")))
    color = track_color(0) if p.get("drums") else TEXT
    silent = p.get("frozen") and not p.get("drums") and p["cells"][7]["text"] == "OFF"
    line = "HAZE'S RETURN IS OFF: TURN RETURN UP" if silent else "TO HEAR IT: PRESS MIX, THEN HAZE, AND TURN A TRACK UP" if p.get("unsent") else None
    s.fill(4, 44, 952, 4, color)
    for i, c in enumerate(p["cells"]):
        if p.get("held") == "step" and c:
            c = {**c, "idle": True, "why": "", "under": None}
        if (line or p.get("dock")) and c:  # the line has the row under the bars alone; under a dock it would be cut
            c = {**c, "under": None}
        column(s, i, c, i == p.get("touched"), bool(p.get("popup")), color)
    if line and not p.get("dock"):
        s.center(0, 119, W, line, 2, WHITE)
    if p.get("drums"):
        two.drum_keys(s, 0, 0, 0)
        if p.get("midi_drum") is not None:
            x = p["midi_drum"] * COLUMN + 2
            s.fill(x, 140, 116, 20, BLACK)
            s.frame(x, 140, 116, 20, color)
            s.center(x, 143, 116, "MIDI 3", 2, WHITE)
        s.fill(840, 0, 120, 20, BLACK)
        mix.key(s, 7, "DRUMS 1/2", True)
    else:
        comp.track_keys(s, p.get("selected", 3), p.get("held") in ("mute", "solo"))
    if p.get("popup"):
        mix.popup(s, p["popup"])
    if p.get("dock"):
        mix.dock(s)
    return s


def haze(mode, cells, **over):
    return page({"mode": mode, "cells": cells, **over})


def drum_cells(shares, kit_off=False):
    return [cell("SHARE", "OUT" if v == 0 else f"{v} %", v / 100, 1, v != 100, why="KIT OFF" if kit_off else None) if v is not None else None
            for v in shares]


# --- On the other pages ---
def frozen_key(s):
    """Over upper button 7 on every page of the host's but HAZE's own: BPM's place on Mix, SONG's on Device."""
    s.fill(6 * COLUMN, 0, COLUMN, 20, BLACK)
    mix.key(s, 6, "FROZEN", True)
    return s


def ends_box(s):
    """The same once Convert has been held for 0.4 s: as wide as Master's box with Shift."""
    s.fill(6 * COLUMN, 0, 2 * COLUMN, 20, BLACK)
    s.fill(722, 0, 236, 20, WHITE)
    s.center(722, 3, 236, ENDS, 2, BLACK)
    return s


def frozen_oled(s, words=NAME + " FROZEN"):
    """Round the Deluge's OLED: at the foot of the left panel."""
    s.fill(6, 121, width(words, 2) + 8, 18, WHITE)
    s.text(10, 123, words, 2, BLACK)
    return s


def not_recorded(s):
    """Record on while the encoders turn the sends: in the bank's place."""
    s.right(956, 3, "NO AUTO", 2, AMBER)
    return s


def not_per_step():
    """A step held: no send turns."""
    s = mix.case(mix.SENDS, sends="dim")
    s.fill(6 * COLUMN, 0, 2 * COLUMN, 20, BLACK)
    s.fill(722, 0, 236, 20, WHITE)
    s.center(722, 3, 236, "NOT PER STEP", 2, BLACK)
    return s


def mix_page(chosen="VOLUME"):
    return mix.cases()["sends" if chosen == NAME else "normal"]


def song_page():
    return comp.cases()["comp"]


def hdmi_frozen(**over):
    """In SELECTED's place, which the framed name key says too."""
    s = hdmi.case(**over)
    s.fill(16, 108, 588, 48, BLACK)
    s.fill(16, 110, width(NAME + " FROZEN", 5) + 16, 45, WHITE)
    s.text(24, 115, NAME + " FROZEN", 5, BLACK)
    return s


ALARM = (("AUDIO", "LOAD"), "93%", "alarm")
STOPPED = dict(state="stopped", position="STOP")


def cases():
    return {
        "01-granular": haze("GRANULAR", granular()),
        "02-granular-turned": haze("GRANULAR", granular(at=.42, st=12, density=.78, smooth=.85, reverb=.5), changed=("GRANULAR",), touched=0),
        "03-delay": haze("DELAY", delay()),
        "04-delay-turned": haze("DELAY", delay(time="1/4", tone=.36, blur=.4, feedback=.6, db=-4), changed=("DELAY",)),
        "05-granular-frozen": haze("GRANULAR", granular(frozen=True, at=.62), frozen=True, changed=("GRANULAR",), touched=0),
        "06-delay-frozen": haze("DELAY", delay(frozen=True, back=2, loop="1/8"), frozen=True, changed=("DELAY",)),
        "07-frozen-stopped": stopped(haze("GRANULAR", granular(frozen=True), frozen=True, state="stopped")),
        "08-no-track-sends": haze("GRANULAR", granular(), unsent=True),
        "09-return-off": haze("GRANULAR", granular(db=None), changed=("GRANULAR",)),
        "10-limited": haze("GRANULAR", granular(density=.9, limited=True), changed=("GRANULAR",), alarm=ALARM),
        "11-tempo-too-slow": haze("DELAY", delay(time="1/2", bpm=100), changed=("DELAY",)),
        "12-record-on": haze("GRANULAR", granular(), state="recording"),
        "13-delete-held": haze("GRANULAR", granular(at=.42, density=.78), changed=("GRANULAR",), held="delete"),
        "14-step-held": haze("GRANULAR", granular(), held="step"),
        "15-frozen-alarm": haze("GRANULAR", granular(frozen=True, limited=True), frozen=True, alarm=ALARM),
        "16-kit-selected": haze("GRANULAR", granular(), selected=0),
        "17-drums": haze("GRANULAR", drum_cells((0, 60, 100, 100, 100, 40, 100, 100)), drums=True, selected=0, kit="TR-808: 12"),
        "18-drums-kit-off": haze("GRANULAR", drum_cells((100,) * 8, True), drums=True, selected=0, kit="TR-808: OFF"),
        "19-mix-sends": mix_page(NAME),
        "20-mix-without-it": mix_page(),
        "21-mix-frozen": frozen_key(mix_page()),
        "22-synth-frozen": frozen_key(device.case("FM1-8P", 2, controls=device.fm18p(device.SOUNDTRACK))),
        "23-m24-frozen": frozen_key(m24.cases()["1-melodic"]),
        "24-oled-frozen": frozen_oled(everyday.oled_view(everyday.SONG_VIEW)),
        "25-oled-frozen-mute-held": frozen_oled(everyday.oled_view(everyday.SONG_VIEW, held="MUTE")),
        "26-oled-nothing-sent": nothing_sent(),
        "27-song-page": song_page(),
        "31-delay-no-track-sends": haze("DELAY", delay(), unsent=True),
        "32-no-track-sends-alarm": haze("GRANULAR", granular(), unsent=True, alarm=ALARM),
        "33-let-go-ends": haze("GRANULAR", granular(frozen=True), frozen=True, ends=True),
        "34-mix-let-go-ends": ends_box(mix_page()),
        "35-oled-let-go-ends": frozen_oled(everyday.oled_view(everyday.SONG_VIEW), f"{NAME} {ENDS}"),
        "36-from-frozen-back": haze("GRANULAR", granular(frozen=True), frozen=True, back=True),
        "37-loop-too-slow": haze("DELAY", delay(bpm=58)),
        "38-frozen-return-off": haze("DELAY", delay(frozen=True, db=None), frozen=True, changed=("DELAY",)),
        "39-frozen-delete-held": haze("GRANULAR", granular(frozen=True, at=.42), frozen=True, changed=("GRANULAR",), held="delete"),
        "40-mix-nothing-to-freeze": banner(mix_page(), "NOTHING TO FREEZE: NO TRACK SENDS"),
        "41-no-room": haze("DELAY", delay(frozen=True, loop="1/2"), frozen=True, changed=("DELAY",)),
        "42-mix-sends-record-on": not_recorded(mix_page(NAME)),
        "43-mix-sends-record-on-frozen": frozen_key(not_recorded(mix_page(NAME))),
        "44-mix-sends-step-held": not_per_step(),
        "45-no-track-sends-menu": haze("GRANULAR", granular(), unsent=True, dock=True),
        "46-frozen-return-off-menu": haze("DELAY", delay(frozen=True, db=None), frozen=True, changed=("DELAY",), dock=True),
        "47-drums-long-name-alarm": haze("GRANULAR", drum_cells((100,) * 8), drums=True, selected=0, kit="T24: 12", alarm=ALARM),
        "48-drums-midi-drum": haze("GRANULAR", drum_cells((0, 60, None, 100, 100, 40, 100, 100)), drums=True, selected=0, kit="TR-808: 12", midi_drum=2),
        "28-later-stretch": haze("STRETCH", granular(), modes=MODES + ("STRETCH",)),
    }


def nothing_sent():
    return everyday.oled_view(("NOTHING TO FREEZE:", "NO TRACK SENDS"))


def banner(s, words):
    mix.popup(s, words)
    return s


def stopped(s):
    s.fill(620, 0, 100, 20, BLACK)
    s.text(626, 3, "STOP", 2, DIM)
    return s


# --- Where the button is: the Push from above, from the LED design's own rectangles ---
def surface():
    s = hdmi.Screen()
    s.fill(0, 0, hdmi.W, hdmi.H, BLACK)
    k, dx, dy = .62, 20, -60
    at = lambda x, y, w, h: (round(x * k) + dx, round(y * k) + dy, round(w * k), round(h * k))
    s.frame(*at(20, 110, 2020, 1510), LINE, 3)
    s.frame(*at(400, 285, 1205, 235), LINE, 2)
    for i in range(8):
        x, y, w, h = at(430 + 152.5 * i, 120, 70, 56)
        s.frame(x, y, w, h, LINE, 2)
        for r in range(8):
            s.frame(*at(400 + 152.5 * i, 672 + 115.5 * r, 137, 101), 0x2124, 2)
    for cc, b in leds.layout().items():
        (s.fill if cc == 35 else lambda *a: s.frame(*a, LINE, 2))(*at(*b[:4]), *((WHITE,) if cc == 35 else ()))
    x, y, w, h = at(*leds.layout()[35][:4])
    s.frame(x - 8, y - 8, w + 16, h + 16, WHITE, 3)
    for i, words in enumerate(("CONVERT", "IS FREEZE")):
        s.fill(150, 372 + i * 50, 10 + width(words, 5), 46, BLACK)
        s.text(156, 377 + i * 50, words, 5, WHITE)
    for i, (words, c) in enumerate((("TAP", WHITE), ("STAYS FROZEN", TEXT), ("UNTIL THE NEXT TAP", TEXT), ("", TEXT), ("HOLD", WHITE), ("FROZEN UNTIL", TEXT),
                                    ("YOU LET GO", TEXT), ("", TEXT), ("WITH SHIFT", WHITE), ("OPENS HAZE", TEXT), ("AND CLOSES IT", TEXT), ("", TEXT),
                                    ("LIGHT", WHITE), ("DARK: NOTHING SENT", TEXT), ("DIM: READY", TEXT), ("BRIGHT: HELD", TEXT), ("BLINKS: STAYS ON", TEXT))):
        s.text(1340, 60 + i * 56, words, 5, c)
    return s


# --- Files: every screen at 1x and 2x, and a sheet for a phone ---
def crop(s, x0, x1, scale, room):
    """A part of a screen, black to the sheet's width."""
    for y in range(mix.H):
        row = b"".join(bytes(mix.rgb(c)) * scale for c in s.px[y * W + x0:y * W + x1])
        row += bytes(room * 3 - len(row))
        for _ in range(scale):
            yield row


def halves(s, cut):
    """Left and right, parted between columns 4 and 5; the top strip where cut says, so no word in it is parted."""
    left, right = Screen(), Screen()
    for y in range(mix.H):
        at = cut if y < 20 else 480
        left.px[y * W:y * W + at] = s.px[y * W:y * W + at]
        right.px[y * W + at:(y + 1) * W] = s.px[y * W + at:(y + 1) * W]
    return left, right


SHEET = (("01-granular", "HAZE, GRAINS OF THE LAST SECOND", 480), ("03-delay", "HAZE AS A DELAY, IN TIME", 480),
         ("05-granular-frozen", "FROZEN: TURN POSITION", 504), ("06-delay-frozen", "FROZEN DELAY: A LOOP", 504), ("33-let-go-ends", "FREEZE HELD: LETTING GO ENDS IT", 512),
         ("38-frozen-return-off", "FROZEN, BUT ITS RETURN IS OFF", None), ("19-mix-sends", "MIX, HAZE: WHO SENDS", 482),
         ("17-drums", "IN A KIT: THE KICK STAYS OUT", 540), ("10-limited", "TOO MUCH FOR THE ENGINE", 480),
         ("22-synth-frozen", "FROZEN, ON ANOTHER PAGE", 482), ("36-from-frozen-back", "ITS KEY OPENS HAZE, AND BACK", 504), ("24-oled-frozen", "FROZEN, IN SONG VIEW", None),
         ("08-no-track-sends", "NOTHING SENT YET", None))


def words_rows(text, scale, height, sheet_w, back):
    s = hdmi.Screen()
    s.text(0, (height - 7 * scale) // 2, text, scale, WHITE)
    for y in range(height):
        yield b"".join(back if c == BLACK else bytes(mix.rgb(c)) for c in s.px[y * hdmi.W:y * hdmi.W + sheet_w])


def contact_sheet(screens, wide):
    """One column. A Push screen is six times as wide as high, so each is in two halves, the left over the right."""
    m, back = 24, bytes(mix.rgb(LINE))
    room = 1080
    sheet_w = room + 2 * m
    side, rows = back * m, []
    gap = lambda n: rows.extend([back * sheet_w] * n)
    titled = lambda t: rows.extend(side + r + side for r in words_rows(t, 5, 60, room, back))
    gap(12)

    def big(title, s):
        titled(title)
        rows.extend(side + r + bytes((room - 960) * 3) + side for r in hdmi.palette_rows(s, 2))
        gap(m)
    big(*wide[0])
    for name, title, cut in SHEET:
        titled(title)
        parts = [(screens[name], 0, W, 1)] if cut is None else [(h, x, x + 540 if x == 0 else W, 2) for h, x in zip(halves(screens[name], cut), (0, 480))]
        for s, x0, x1, scale in parts:
            rows.extend(side + r + side for r in crop(s, x0, x1, scale, room))
            gap(6)
        gap(m)
    big(*wide[1])
    mix.png(OUT / "contact-sheet.png", sheet_w, len(rows), rows)


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        mix.png(OUT / f"{name}.png", W, mix.H, mix.rows_of(s))
    screen, where = hdmi_frozen(), surface()
    for name, s in (("29-hdmi-frozen", screen), ("30-where-freeze-is", where)):
        mix.png(OUT / f"{name}.png", hdmi.W, hdmi.H, hdmi.palette_rows(s))
    contact_sheet(screens, [("THE FREEZE BUTTON", where), ("FROZEN, ON THE HDMI SCREEN", screen)])
