#!/usr/bin/env python3
"""Renders the export page's mockups: docs/ux/push-export-page.md is the design, this is its picture.

    python3 docs/ux/push_export.py             writes docs/ux/push-export-page/2x/*.png, hdmi/*.png and contact-sheet-2x.png
    python3 docs/ux/push_export_test.py        checks that everything fits and can be read
    python3 docs/ux/push_export_reference.py   the pictures as numbers, for the C++ page's pixel tests

Standard library only. Screen, font, colors and the pages under it are the other pages' own renderers.
"""
import math
from pathlib import Path

import hdmi_mix_page as hdmi
import push_device_page as device
import push_everyday as day
import push_mix_page as mix
import push_song_compressor as song
from push_mix_page import AMBER, BLACK, DIM, H, RED, TEXT, TROUGH, W, WHITE, Screen, shortened, width

OUT = Path(__file__).resolve().parent / "push-export-page"

# --- The names on the pages under it ---
OWN_NAMES = {"TR-808": "KIT 1", "RHODES": "KEYS", "RHODES MK2 STAGE": "KEYS"}  # for those that are a maker's or a product's


def renamed(tracks):
    return lambda *a, **more: [{**t, "name": OWN_NAMES.get(t["name"], t["name"])} for t in tracks(*a, **more)]


device.tracks, hdmi.tracks = renamed(device.tracks), renamed(hdmi.tracks)

# --- Places ---
TITLE_Y = 4
CELLS = (10, 250, 490, 730)         # the left edge of each cell's text, over encoders 1, 3, 5 and 7
CELL_W = 220
NAME_Y, VALUE_Y, SUB_Y, BAR_Y = 34, 56, 84, 103
SAY_Y = 121                         # what a key does, or why there is none
KEY_Y, KEY_W = 140, 236
KEYS = (2, 362, 722)                # over lower buttons 1-2, 4-5 and 7-8
NOTICE_X, NOTICE_W = 242, 476       # between the first and the third key
RIGHT = 950


def title(s, words, color=WHITE):
    s.center(0, TITLE_Y, W, words, 3, color)


def key(s, place, words, chosen, say=None, say_color=TEXT):
    """A key over two lower buttons; chosen: what a press of Master presses."""
    x = KEYS[place]
    (s.fill if chosen else s.frame)(x, KEY_Y, KEY_W, 20, WHITE if chosen else DIM)
    s.center(x, KEY_Y + 3, KEY_W, words, 2, BLACK if chosen else WHITE)
    if say:
        s.center(x, SAY_Y, KEY_W, say, 2, say_color)


def notice(s, words, color=TEXT):
    s.center(NOTICE_X, SAY_Y, NOTICE_W, words, 2, color)


def cell(s, i, name, value, sub, choices=0, at=0, touched=False, ink=WHITE, sub_ink=TEXT, alarm=None):
    """Name, value and a line under it. With choices an encoder turns it, and the bar shows which one is on."""
    x = CELLS[i]
    if touched:
        s.fill(x - 8, NAME_Y - 4, width(name, 2) + 16, 21, WHITE)
    s.text(x, NAME_Y, name, 2, BLACK if touched else WHITE if choices else DIM)
    if alarm:
        s.fill(x - 4, VALUE_Y - 3, width(value, 3) + 8, 27, alarm)
    s.text(x, VALUE_Y, value, 3, BLACK if alarm else ink)
    s.text(x, SUB_Y, sub, 2, sub_ink)
    if choices:
        w = (CELL_W - 20 + 4) // choices - 4
        for n in range(choices):
            (s.fill if n == at else s.frame)(x + n * (w + 4), BAR_Y, w, 8, TEXT if n == at else DIM)


# --- Numbers into words ---
def megabytes(low, high):
    """Room as a range in MB, or in GB with one decimal once the larger is 1000 MB: never rounded to look smaller."""
    if high >= 1000:
        low, high = (math.ceil(v / 100) / 10 for v in (low, high))
        return f"{low:.1f}-{high:.1f} GB" if low != high else f"{high:.1f} GB"
    return f"{math.ceil(low)}-{math.ceil(high)} MB" if low != high else f"{math.ceil(high)} MB"


def free(room):
    return f"OF {math.floor(room / 100) / 10:.1f} GB FREE" if room >= 1000 else f"OF {max(0, math.floor(room))} MB FREE"


def clock(seconds):
    h, m, sec = seconds // 3600, seconds // 60 % 60, seconds % 60
    return f"{h}:{m:02}:{sec:02}" if h else f"{m}:{sec:02}"


def takes(seconds):
    return f"TAKES {max(1, math.ceil(seconds / 60))} MIN"


def left(seconds):
    """None for as long as too little is done to tell."""
    return "" if seconds is None else "UNDER 1 MIN LEFT" if seconds < 60 else f"ABOUT {math.ceil(seconds / 60)} MIN LEFT"


def percent(done):
    """Rounded down, and 99 at most: the folder isn't there before the done page is."""
    return f"{min(99, math.floor(done * 100))} %"


def bars(n):
    return f"{n:g} BAR{'' if n == 1 else 'S'}"


def arranged(n, seconds):
    """The bars alone if the time beside them wouldn't fit."""
    both = f"{bars(n)}, {clock(seconds)}"
    return both if len(both) <= 18 else bars(n)


# --- Ready: also for no room, a song that plays, something in the way, and after a cancel ---
ARRANGEMENT, SONG_VIEW, NONE = "ARRANGEMENT", "SONG VIEW", "NONE"
STEREO_MB = 15.9  # a minute of a file in stereo
FREE = 512       # what is free less the 200 MB that stay so


def ready(p):
    """p: song, tracks (the choice), choices, bars, seconds, clips, need (low, high) or None, free, takes,
    playing, blocked, unknown (the room can't be told), notice, loops_only (what they need),
    notes (tracks as notes, of all) or None, all_audio, touched."""
    s = Screen()
    title(s, f"EXPORT {shortened(p['song'], 24).rstrip()}")
    at = p["choices"].index(p["tracks"])
    sub = {ARRANGEMENT: arranged(p["bars"], p["seconds"]), SONG_VIEW: f"CLIPS ON, {bars(p['bars'])}",
           NONE: "LOOPS ONLY" if len(p["choices"]) > 1 else "NO CLIP IS ON"}[p["tracks"]]
    n = len(p["choices"])
    cell(s, 0, "TRACKS", p["tracks"], sub, n if n > 1 else 0, at, p.get("touched") == 0)
    clips = p["clips"]
    if clips:
        cell(s, 1, "LOOPS", f"{clips} CLIP{'' if clips == 1 else 'S'}", "ALL OF SONG VIEW")
    else:
        cell(s, 1, "LOOPS", "NONE", "NOT IN SONG VIEW")
    need, room = p.get("need"), p["free"]
    fits = need is not None and need[0] <= room
    if need is None:
        cell(s, 2, "ROOM", "--", "NOT KNOWN" if p.get("unknown") else "WORKING IT OUT", ink=DIM, sub_ink=DIM)
    elif not fits:
        cell(s, 2, "ROOM", megabytes(*need), free(room), alarm=RED)
    else:
        tight = need[1] > room
        cell(s, 2, "ROOM", megabytes(*need), free(room), sub_ink=AMBER if tight else TEXT)
    if p.get("notes"):
        some, all_ = p["notes"]
        audio = p.get("all_audio")
        cell(s, 3, "SYNTHS", "ALL AUDIO" if audio else "NOTES", "NO PLUGIN NEEDED" if audio else f"{some} OF {all_} BY PLUGIN", 2,
             1 if audio else 0, p.get("touched") == 6)
    if need is not None and fits and not p.get("blocked"):
        s.right(RIGHT, TITLE_Y + 3, takes(p["takes"]), 2, TEXT)
    start = False
    if p.get("blocked"):
        notice(s, p["blocked"], AMBER)
    elif need is None:
        pass
    elif not fits:
        s.center(KEYS[0], SAY_Y, KEY_W, "NO ROOM FOR IT", 2, RED)
        if p.get("loops_only") and clips:
            key(s, 1, "LOOPS ONLY", False, f"{megabytes(*p['loops_only'])}: FITS")
        else:
            notice(s, "DELETE OLD EXPORTS ON A COMPUTER")
    else:
        start = not p.get("playing") and not p.get("notice")
        said = need[1] > room or p.get("notice")
        key(s, 0, "STOP AND EXPORT" if p.get("playing") else "EXPORT", start,
            "STOPS THE SONG" if p.get("playing") else None if said else "INTO SHARED FOLDER", AMBER if p.get("playing") else TEXT)
        if need[1] > room:
            notice(s, "IT MAY NOT FIT. IF NOT, NOTHING IS KEPT", AMBER)
        elif p.get("notice"):
            notice(s, p["notice"])
    key(s, 2, "CLOSE", not start)
    return s


def nothing(name):
    """No clip with a sound of its own; name None: no song."""
    s = Screen()
    title(s, "NOTHING TO EXPORT")
    s.center(0, 56, W, f"{shortened(name, 24).rstrip()} HAS NO CLIPS WITH A SOUND" if name else "NO SONG IS LOADED", 2, TEXT)
    key(s, 2, "CLOSE", True)
    return s


# --- Working ---
STEPS = ("SONG", "TRACKS", "LOOPS", "SET")


def working(p):
    """p: song, done (0 to 1), step (0 to 3), line (where in it), left (seconds or None), skipped (steps), canceling."""
    s = Screen()
    title(s, f"{'CANCELING' if p.get('canceling') else 'EXPORTING'} {shortened(p['song'], 24).rstrip()}")
    if not p.get("canceling"):
        s.right(RIGHT, TITLE_Y, percent(p["done"]), 3, WHITE)
    s.fill(10, 34, 940, 14, TROUGH)
    s.frame(10, 34, 940, 14, DIM)
    lit = math.floor(936 * min(0.99, max(0, p["done"])))
    if lit:
        s.fill(12, 36, lit, 10, DIM if p.get("canceling") else WHITE)
    for i, name in enumerate(STEPS):
        x = CELLS[i]
        now = i == p["step"] and not p.get("canceling")
        if now:
            s.fill(x - 8, 58, width(name, 2) + 16, 21, WHITE)
        s.text(x, 62, name, 2, BLACK if now else DIM)
        line = "LEFT OUT" if i in p.get("skipped", ()) else "DONE" if i < p["step"] else p["line"] if now else ""
        s.text(x, 84, line, 2, WHITE if now else DIM)
    if p.get("canceling"):
        return s
    s.text(10, SAY_Y, left(p["left"]), 2, TEXT)
    s.text(10, KEY_Y + 3, "THE SONG IS STOPPED. ONLY CANCEL WORKS NOW", 2, DIM)
    key(s, 2, "CANCEL", False, "KEEPS NOTHING")
    return s


# --- The end ---
def folder_name(name, stamp="20261231-143005"):
    return f"{shortened(name, 36).rstrip()}-{stamp}"


def counts(tracks, loops, size):
    parts = [f"{n} {word}{'' if n == 1 else 'S'}" for n, word in ((tracks, "TRACK FILE"), (loops, "LOOP")) if n]
    return ", ".join(parts) + f", {size} MB"


def made(p):
    """The files, and the set: it is made of the loops, so without them there is none."""
    the_set = f", AND THE SET {shortened(p['song'], 24).rstrip()}.ALS" if p["loops"] else ""
    return counts(p["tracks"], p["loops"], p["size"]) + the_set


def done(p):
    s = Screen()
    title(s, f"{shortened(p['song'], 24).rstrip()} IS EXPORTED")
    s.center(0, 36, W, "ON YOUR COMPUTER, IN THE SHARED FOLDER UNDER EXPORTS:", 2, TEXT)
    s.center(0, 57, W, folder_name(p["song"]), 3, WHITE)
    s.center(0, 88, W, made(p), 2, TEXT)
    key(s, 2, "CLOSE", True)
    return s


LINES = 3
WHY = {"MISSING": ": COULDN'T BE WRITTEN", "SILENT": " ISN'T ON THE CARD, OR CAN'T BE PLAYED",
       "CLIPPED": ": TOO LOUD. TURN IT DOWN AND EXPORT AGAIN", "CUT OFF": ": STILL SOUNDS AFTER A MINUTE"}


def check(p):
    """Done, but something isn't right. p: song, wrong (kind, the file or sample without folder and ending), first."""
    s = Screen()
    n = len(p["wrong"])
    title(s, f"EXPORTED, BUT CHECK {n} THING{'' if n == 1 else 'S'}", AMBER)
    s.center(0, 33, W, "EXPORTS/" + folder_name(p["song"]), 2, TEXT)
    for i, (kind, what) in enumerate(p["wrong"][p["first"]:p["first"] + LINES]):
        y = 56 + i * 20
        s.text(10, y, kind, 2, AMBER)
        s.text(118, y, shortened(what, 69 - len(WHY[kind])).rstrip() + WHY[kind], 2, WHITE)
    if n > LINES:
        s.text(10, SAY_Y, f"{p['first'] + 1}-{min(n, p['first'] + LINES)} OF {n}. TURN MASTER FOR MORE", 2, TEXT)
    s.text(10, KEY_Y + 3, "THE FOLDER'S REPORT.TXT HAS IT ALL", 2, DIM)
    key(s, 2, "CLOSE", True)
    return s


FAILED = {  # why: (what happened, what to do)
    "full": ("THERE IS NO ROOM LEFT", "DELETE OLD EXPORTS ON A COMPUTER, OR TURN TRACKS TO NONE"),
    "full-none": ("THERE IS NO ROOM LEFT", "DELETE OLD EXPORTS ON A COMPUTER"),  # TRACKS was NONE, or there are no loops
    "card": ("THE CARD CAN'T BE READ", "SAVE YOUR SONG, THEN TRY AGAIN"),
    "share": ("THE SHARED FOLDER CAN'T BE WRITTEN", "TRY AGAIN. IF IT FAILS AGAIN, SAVE YOUR SONG AND RESTART DELUQ"),
    "memory": ("THERE ISN'T ENOUGH MEMORY", "SAVE YOUR SONG AND RESTART DELUQ, THEN TRY AGAIN"),
    "ended": ("THE EXPORT ENDED BY ITSELF", "TRY AGAIN"),
}


def failed(why):
    s = Screen()
    x = (W - width("EXPORT FAILED", 3)) // 2
    s.fill(x - 8, 0, width("EXPORT FAILED", 3) + 16, 29, RED)
    title(s, "EXPORT FAILED", BLACK)
    what, todo = FAILED[why]
    s.center(0, 42, W, what, 3, WHITE)
    s.center(0, 74, W, todo, 2, TEXT)
    s.center(0, 95, W, "NOTHING WAS KEPT. YOUR SONG IS AS IT WAS", 2, DIM)
    key(s, 0, "BACK TO EXPORT", False)
    key(s, 2, "CLOSE", True)
    return s


# --- The way in ---
def song_page(chosen=False):
    """The song's page on Device with its new key over upper button 8, which is dark there today."""
    s = song.case(loaded=song.LOADED, db=2.6, hold=3.4)
    s.fill(840, 0, 120, 20, BLACK)
    mix.key(s, 7, "EXPORT", chosen)
    return s


CUT_OFF_BANNER = "THE LAST EXPORT WAS CUT OFF AND CLEARED"


def after_power_cut():
    s = day.oled_view(day.SONG_VIEW)
    mix.popup(s, CUT_OFF_BANNER)
    return s


# --- The HDMI screen: one line and a bar, where a WAV take's lines go ---
def hdmi_block(s, kind, done_=0.0, things=0):
    s.fill(16, 62, 596, 97, BLACK)
    if kind == "working":
        s.text(24, 67, "EXPORT", 6, WHITE)
        s.right(604, 67, percent(done_), 6, WHITE)
        s.fill(24, 122, 580, 28, TROUGH)
        s.frame(24, 122, 580, 28, DIM)
        s.fill(28, 126, max(1, math.floor(572 * done_)), 20, WHITE)
        return s
    words, box = {"done": ("EXPORT DONE", None), "check": (f"EXPORT: CHECK {min(things, 99)}", AMBER),
                  "failed": ("EXPORT FAILED", RED)}[kind]
    if box:
        s.fill(16, 64, 588, 50, box)
    s.text(24, 67, words, 6, BLACK if box else WHITE)
    return s


def hdmi_screen(kind, *more):
    silent = {i: dict(db=None, hold=None) for i in range(8)}
    return hdmi_block(hdmi.case(8, silent, state="stopped", position="STOP", out="-INF"), kind, *more)


# --- The cases ---
def room(seconds, files, loop_minutes, tracks=True):
    """The example's room: every file in one channel, and every file in two."""
    minutes = loop_minutes + (files * seconds / 60 if tracks else 0)
    return minutes * STEREO_MB / 2, minutes * STEREO_MB


NIGHT = dict(song="NIGHT BUS", tracks=ARRANGEMENT, choices=(ARRANGEMENT, SONG_VIEW, NONE), bars=32, seconds=64,
             clips=24, need=room(74, 16, 5.6), free=FREE, takes=58)
BIG = {**NIGHT, "song": "FOUR ENGINES", "bars": 128, "seconds": 256, "need": room(266, 23, 5.6),
       "loops_only": room(0, 0, 5.6), "takes": 170}
ONLY_ARRANGED = {**NIGHT, "choices": (ARRANGEMENT,), "clips": 0, "need": room(74, 16, 0), "takes": 41}
LONGEST = "THE VERY LONG NAME OF A SONG THAT NEVER ENDS 12"
WRONG = [("MISSING", "02 DRUMS 03 OPEN HAT"), ("MISSING", "03 LEAD - SECTION 2"), ("SILENT", "CLAP 3"),
         ("CLIPPED", "01 BASS"), ("CUT OFF", "05 PAD")]
LONG_WRONG = [("SILENT", "A VERY LONG NAME OF A SAMPLE 12"), ("CLIPPED", "01 A VERY LONG NAME OF A TRACK 12"),
              ("CUT OFF", "12 A VERY LONG NAME OF A TRACK 01 A VERY LONG NAME OF A DRUM 7")]*40


def cases():
    return {
        "01-way-in-song-page": song_page(),
        "02-ready": ready(NIGHT),
        "03-ready-song-view": ready({**NIGHT, "tracks": SONG_VIEW, "bars": 16, "seconds": 32, "touched": 0, "need": room(42, 16, 5.6),
                                     "takes": 45}),
        "04-ready-no-arrangement": ready({**NIGHT, "choices": (SONG_VIEW, NONE), "tracks": SONG_VIEW, "bars": 16,
                                          "need": room(42, 16, 5.6), "takes": 45}),
        "05-loops-only": ready({**NIGHT, "tracks": NONE, "need": room(0, 0, 5.6), "takes": 40}),
        "06-stops-the-song": ready({**NIGHT, "playing": True}),
        "07-working-out-the-room": ready({**NIGHT, "need": None}),
        "08-may-not-fit": ready({**NIGHT, "need": room(140, 16, 5.6), "bars": 64, "seconds": 128, "takes": 95}),
        "09-no-room": ready(BIG),
        "10-no-room-at-all": ready({**BIG, "loops_only": None, "tracks": NONE, "need": room(0, 0, 5.6), "free": 12}),
        "11-in-the-way-recording": ready({**NIGHT, "blocked": "STOP RECORDING FIRST"}),
        "12-in-the-way-other-export": ready({**NIGHT, "blocked": "ANOTHER EXPORT IS RUNNING. WAIT FOR IT"}),
        "13-nothing-to-export": nothing("NIGHT BUS"),
        "13b-no-song": nothing(None),
        "14-working-song": working(dict(song="NIGHT BUS", done=0.0, step=0, line="COPYING", left=None)),
        "15-working-tracks": working(dict(song="NIGHT BUS", done=0.31, step=1, line="BAR 23 OF 32", left=48)),
        "16-working-loops": working(dict(song="FOUR ENGINES", done=0.785, step=2, line="SECTION 3 OF 4", left=80)),
        "17-working-set": working(dict(song="NIGHT BUS", done=1.0, step=3, line="WRITING", left=5)),
        "18-canceling": working(dict(song="NIGHT BUS", done=0.31, step=1, line="", left=None, canceling=True)),
        "19-canceled": ready({**NIGHT, "notice": "CANCELED. NOTHING WAS KEPT"}),
        "20-done": done(dict(song="NIGHT BUS", tracks=16, loops=30, size=214)),
        "21-done-check": check(dict(song="NIGHT BUS", wrong=WRONG, first=0)),
        "22-done-check-one": check(dict(song="NIGHT BUS", wrong=WRONG[2:3], first=0)),
        "23-failed-full": failed("full"),
        "24-failed-card": failed("card"),
        "25-failed-share": failed("share"),
        "26-failed-memory": failed("memory"),
        "27-failed-ended": failed("ended"),
        "28-power-cut-banner": after_power_cut(),
        "29-power-cut-notice": ready({**NIGHT, "notice": CUT_OFF_BANNER}),
        "30-later-notes": ready({**NIGHT, "notes": (5, 8), "touched": 6}),
        "31-later-all-audio": ready({**NIGHT, "notes": (5, 8), "all_audio": True}),
        "32-longest": ready({**NIGHT, "song": LONGEST, "bars": 9999.5, "seconds": 35999, "clips": 1024,
                             "need": (9900, 19800), "free": 9999, "takes": 35999, "notes": (64, 64), "playing": True,
                             "loops_only": (9900, 19800)}),
        "36-no-clip-is-on": ready({**NIGHT, "choices": (NONE,), "tracks": NONE, "need": room(0, 0, 5.6), "takes": 40}),
        "37-working-loops-only": working(dict(song="NIGHT BUS", done=0.4, step=2, line="SECTION 2 OF 4", left=30, skipped=(1,))),
        "38-in-the-way-wav-take": ready({**NIGHT, "blocked": "STOP THE WAV TAKE FIRST: SETUP + RECORD"}),
        "39-in-the-way-shared-folder": ready({**NIGHT, "need": None, "unknown": True, "blocked": "THE SHARED FOLDER CAN'T BE WRITTEN"}),
        "40-in-the-way-loading": ready({**NIGHT, "blocked": "WAIT UNTIL THE SONG IS LOADED"}),
        "41-only-the-arrangement": ready(ONLY_ARRANGED),
        "42-only-the-arrangement-no-room": ready({**ONLY_ARRANGED, "free": 12}),
        "43-working-only-the-arrangement": working(dict(song="NIGHT BUS", done=0.37, step=1, line="BAR 23 OF 32", left=26, skipped=(2,))),
        "44-done-only-the-arrangement": done(dict(song="NIGHT BUS", tracks=16, loops=0, size=166)),
        "45-working-ending": working(dict(song="NIGHT BUS", done=0.45, step=1, line="ENDING", left=38)),
        "46-working-still-at-it": working(dict(song="FOUR ENGINES", done=0.785, step=2, line="STILL AT IT", left=80)),
        "47-failed-full-loops-only": failed("full-none"),
        "33-longest-working": working(dict(song=LONGEST, done=0.999, step=1, line="BAR 9999 OF 9999", left=35999)),
        "34-longest-done": done(dict(song=LONGEST, tracks=199, loops=1024, size=19800)),
        "35-longest-check": check(dict(song=LONGEST, wrong=LONG_WRONG, first=99)),
    }


def hdmi_cases():
    return {"working": hdmi_screen("working", 0.31), "done": hdmi_screen("done"),
            "check": hdmi_screen("check", 0, 5), "failed": hdmi_screen("failed")}


def write(out):
    for folder in ("2x", "hdmi"):
        (out / folder).mkdir(parents=True, exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        mix.png(out / "2x" / f"{name}.png", 2 * W, 2 * H, mix.rows_of(s, 2))
    mix.contact_sheet(screens, out)
    for name, s in hdmi_cases().items():
        mix.png(out / "hdmi" / f"{name}.png", hdmi.W, hdmi.H, hdmi.palette_rows(s))


if __name__ == "__main__":
    write(OUT)
