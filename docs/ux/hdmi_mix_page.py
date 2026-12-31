#!/usr/bin/env python3
"""Renders the HDMI screen's mockups: docs/ux/hdmi-mix-page.md is the design, this is its picture.

    python3 docs/ux/hdmi_mix_page.py                  writes docs/ux/hdmi-mix-page/*.png, 1920x1080 each
    python3 docs/ux/hdmi_mix_page.py --sheet PATH     also writes a half-scale contact sheet of every case to PATH
    python3 docs/ux/hdmi_mix_page.py --bands PATH     also writes each case's band checksums as C++ (the build's
                                                      pixel test: deluge/tests/unit/surface/hdmi_mix_page_bands.inc)
    python3 docs/ux/hdmi_mix_page_test.py             checks the rules against the design

Standard library only. It reuses the Push Mix page's renderer (push_mix_page.py) for the host's 5x7 glyphs, the
RGB565 colors, the track colors and the PNG writer, so the two screens say the same thing in the same colors.
"""
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import push_mix_page as push  # noqa: E402

OUT = HERE / "hdmi-mix-page"
W, H = 1920, 1080
FONT = push.FONT
BLACK, WHITE, TEXT, DIM, TROUGH, LINE = push.BLACK, push.WHITE, push.TEXT, push.DIM, push.TROUGH, push.LINE
GREEN, AMBER, RED, BLUE = push.GREEN, push.AMBER, push.RED, push.BLUE
MAGENTA = 0xF81F  # Only in the needs-data picture: marks what the engine doesn't give yet. Never on the real screen.
MIN_SCALE = 4     # 28 px: the smallest text anywhere on the screen (section 3)
BANNER_H = 92     # the popup banner: y 176-267
PANEL_TOP, PANEL_BOTTOM = 180, 508  # the menu panel with its white lines

# --- Layout (section 2) ---
HEADER_H = 160          # y 0-159; a 2 px rule at y 160
MIX_Y, MIX_H = 176, 896  # the mix area: y 176-1071
SCALE_RIGHT = 92         # the dB labels' right edge
STRIP_X = 104            # the first strip's left edge; strips fill x 104-1895
MIX_W = 1792
GAP = 8                  # between rows, and between strips (4 px inside each edge)
POSITION_X, BPM_X = 700, 1104
POSITION_GAP = 48        # at least this between the position and the BPM: more than the widest gap inside a position
POSITION_ROOM = BPM_X - POSITION_GAP - POSITION_X  # 356 px: the position's place (section 5)
METER_BOTTOM_DB, METER_TOP_DB = -48, 6


def plan(tracks):
    """(columns, rows, template) for this many places: wide strips to 4 (5 x 448 px would pass the 1792 px mix area),
    then one Push bank of 8 a row up to 32, then 16 a row."""
    tracks = min(tracks, 64)
    if tracks <= 4:
        return 4, 1, "wide"
    if tracks <= 8:
        return 8, 1, "full"
    if tracks <= 16:
        return 8, 2, "half"
    if tracks <= 32:
        return 8, 4, "quarter"
    return 16, 4, "mini"


def strip_rect(i, columns, rows, places=None):
    """The strip's box: x, y, w, h. Strip i is grid column i: left to right, then the next row. One row with fewer
    places than columns is centered: it moves right by half the empty columns."""
    w = MIX_W // columns
    h = (MIX_H - (rows - 1) * GAP) // rows
    shift = (columns - places) * w // 2 if rows == 1 and places is not None and places < columns else 0
    return STRIP_X + shift + (i % columns) * w, MIX_Y + (i // columns) * (h + GAP), w, h


# Each template's parts, relative to the strip's top left. Meter: x, y, w, h. Left column: where the numbers and words
# go. Text sizes are the font's scale (7 px a step).
TEMPLATES = {
    "wide": dict(head=4, head_scale=5, bar=40, peak_label=60, peak=(96, 10), level_label=200, level=(236, 9),
                 solo=(330, 60, 6), lower=(402, 60, 6), meter=(212, 60, 200, 702), key=(800, 92), name_lines=2,
                 name_scale=5, ticks=(0, -12, -24, -36), labels=(-24, -36)),
    "full": dict(head=4, bar=40, peak_label=60, peak=(96, 7), level_label=160, level=(196, 6), solo=(260, 50, 5),
                 lower=(320, 50, 5), meter=(144, 60, 68, 702), key=(800, 92), name_lines=2, ticks=(0, -12, -24, -36)),
    "half": dict(head=4, bar=40, peak_label=56, peak=(88, 6), level_label=140, level=(172, 5), solo=(222, 44, 4),
                 lower=(272, 44, 4), meter=(144, 56, 68, 324), key=(392, 48), name_lines=1, ticks=(0, -12, -24, -36)),
    "quarter": dict(head=None, bar=None, peak_label=None, peak=(48, 6), level_label=None, level=(100, 4),
                    solo=(134, 36, 4), lower=(176, 36, 4), meter=(144, 48, 68, 162), key=(0, 40), name_lines=1,
                    ticks=(0, -12, -24, -36)),
    "mini": dict(head=None, bar=None, peak_label=None, peak=(84, 4), level_label=None, level=None, solo=(128, 36, 4),
                 lower=(170, 36, 4), meter=(82, 84, 22, 126), key=(0, 40), name_lines=1, ticks=(0, -24)),
}


def meter_height(db, pixels):
    """Lit pixels of a meter this tall: even in dB from -48 to +6, as the Push's, at pixels / 54 a dB."""
    if db is None:
        return 0
    return math.floor((min(max(db, METER_BOTTOM_DB), METER_TOP_DB) - METER_BOTTOM_DB) * pixels / 54 + 0.5)


def fader_height(position, pixels):
    """The fader mark's height on a meter this tall for a volume knob position, 0 to 128: the Push's curve
    (push-mix-page.md section 13), 40 x log10(position / 102) dB. 0, silence, is the bottom."""
    return meter_height(40 * math.log10(position / 102), pixels) if position else 0


# The fader mark beside each template's meter: its width, and its rows above and below the middle one
FADER = {"wide": (18, 17), "full": (10, 9), "half": (10, 9), "quarter": (8, 7), "mini": (6, 5)}


def fader_mark(s, x, y, w, h, t, mode, quiet):
    """A left-pointing triangle, 2 px right of the meter x, y, w, h, its tip on the volume's row; never under the
    meter's bottom row, so its lowest rows stay clear of the name key. WHITE; DIM when the track is dimmed."""
    if t.get("volume") is None:
        return
    mark_w, half = FADER[mode]
    middle = min(y + h - fader_height(t["volume"], h), y + h - 1)
    left = x + w + 2
    s.faders.append((left, middle - half, mark_w, 2 * half + 1))
    inset, s.box = s.box, (s.box[0] - GAP // 2, s.box[1], s.box[2] + GAP, s.box[3])  # it may use the strip's edge
    for d in range(-half, half + 1):
        s.fill(left + abs(d), middle + d, mark_w - abs(d), 1, DIM if quiet else WHITE)
    s.box = inset


def width(text, scale):
    return push.width(text, scale)


def fit_scale(text, base, room, least=1):
    """The largest scale, at most base, at which text is no wider than room (at least least)."""
    scale = base
    while scale > least and width(text, scale) > room:
        scale -= 1
    return scale


def fits(characters, room, scale):
    """How many characters fit in room pixels at this scale."""
    return max(0, (room + scale) // (6 * scale))


# --- Readouts (section 6) ---
UNDERRUN_ALARM_SECONDS, UNDERRUN_PAST_SECONDS, CLIP_SECONDS = 30, 60, 10


def load_alert(percent, was="quiet"):
    """readout::LoadAlert: a warning from 70%, quiet again under 65; an alarm from 90, a warning again under 85."""
    if percent >= 90 or (was == "alarm" and percent >= 85):
        return "alarm"
    if percent >= 70 or (was in ("warn", "alarm") and percent >= 65):
        return "warn"
    return "quiet"


def underrun_alert(seconds_since_last):
    """readout::UnderrunWatch(30, 60): a RED box for 30 s after the count last rose, AMBER text to 60 s, then quiet."""
    if seconds_since_last is None or seconds_since_last >= UNDERRUN_PAST_SECONDS:
        return "quiet"
    return "alarm" if seconds_since_last < UNDERRUN_ALARM_SECONDS else "past"


# --- Drawing ---
class Screen:
    def __init__(self):
        self.px = [BLACK] * (W * H)
        self.texts = []   # (x, y, text, scale, color, on): every string drawn, for the test
        self.strip_texts = []  # the same, for the strings drawn inside a strip
        self.meters = []  # x, y, w, h of every meter drawn
        self.faders = []  # x, y, w, h of every fader mark drawn
        self.box = None   # while a strip draws: nothing may fall outside it
        self.cover = None  # the bottom edge of the banner or panel: a string it would cut in two isn't drawn

    def _inside(self, x, y, w, h):
        assert x >= 0 and y >= 0 and x + w <= W and y + h <= H, ("off screen", x, y, w, h)
        if self.box:
            bx, by, bw, bh = self.box
            assert x >= bx and y >= by and x + w <= bx + bw and y + h <= by + bh, ("outside", self.box, x, y, w, h)

    def fill(self, x, y, w, h, c):
        self._inside(x, y, w, h)
        for row in range(y, y + h):
            self.px[row * W + x:row * W + x + w] = [c] * w

    def frame(self, x, y, w, h, c, t=1):
        self.fill(x, y, w, t, c)
        self.fill(x, y + h - t, w, t, c)
        self.fill(x, y, t, h, c)
        self.fill(x + w - t, y, t, h, c)

    def dashed(self, x, y, w, h, c, t=3, dash=12):
        for i in range(x, x + w, dash * 2):
            self.fill(i, y, min(dash, x + w - i), t, c)
            self.fill(i, y + h - t, min(dash, x + w - i), t, c)
        for j in range(y, y + h, dash * 2):
            self.fill(x, j, t, min(dash, y + h - j), c)
            self.fill(x + w - t, j, t, min(dash, y + h - j), c)

    def text(self, x, y, text, scale, c, on=BLACK):
        text = text.upper()
        if self.cover is not None and y < self.cover < y + 7 * scale:
            return
        self._inside(x, y, width(text, scale), 7 * scale)
        self.texts.append((x, y, text, scale, c, on))
        if self.box:
            self.strip_texts.append((x, y, text, scale, c, on))
        for i, char in enumerate(text):
            for row, bits in enumerate(FONT.get(char, [0] * 7)):
                for col in range(5):
                    if bits >> (4 - col) & 1:
                        self.fill(x + (i * 6 + col) * scale, y + row * scale, scale, scale, c)

    def right(self, x, y, text, scale, c, on=BLACK):
        self.text(x - width(text, scale), y, text, scale, c, on)

    def center(self, x, y, w, text, scale, c, on=BLACK):
        self.text(x + (w - width(text.upper(), scale)) // 2, y, text, scale, c, on)


# --- The header: the dashboard's information (section 4) ---
TILES = {  # x, y of each health tile; 268 x 72
    "load": (1352, 6), "cpu": (1628, 6), "underruns": (1352, 82), "output": (1628, 82)}
TILE_W, TILE_H = 268, 72
LABELS = {"load": ("LOAD",), "cpu": ("CPU",), "underruns": ("UNDER", "RUNS"), "output": ("OUT",)}


def tile(s, name, value, state):
    x, y = TILES[name]
    fill, color, label = {"quiet": (None, TEXT, DIM), "past": (None, AMBER, AMBER), "warn": (AMBER, BLACK, BLACK),
                          "alarm": (RED, BLACK, BLACK)}[state]
    on = fill if fill is not None else BLACK
    if fill is not None:
        s.fill(x, y, TILE_W, TILE_H, fill)
    else:
        s.frame(x, y, TILE_W, TILE_H, LINE, 2)
    lines = LABELS[name]
    if len(lines) == 1:
        s.text(x + 10, y + 22, lines[0], 4, label, on)
    else:
        s.text(x + 10, y + 6, lines[0], 4, label, on)
        s.text(x + 10, y + 38, lines[1], 4, label, on)
    s.right(x + TILE_W - 12, y + 15, value, 6, color, on)


def header(s, p):
    engine = p.get("engine", "running")
    nosong = p["state"] == "nosong"
    # Song, mode, selected track
    if engine == "running":
        song = "NO SONG" if nosong else push.shortened((p["song"] or "UNSAVED SONG").upper(), 16).rstrip()
        s.text(24, 16, song, 6, DIM if nosong else WHITE)
        if not nosong:
            mode = "ARRANGER" if p.get("arranger") else "SESSION"
            shown, count = min(len(p["tracks"]), 64), p.get("track_count", len(p["tracks"]))
            tracks = f"{shown} TRACK{'S' if shown != 1 else ''}" if shown == count else f"{shown}/{count} TRACKS"
            s.text(24, 76, f"{mode} - {tracks}", 4, DIM)
            if p.get("current"):
                s.text(24, 116, "SELECTED", 4, DIM)
                s.text(24 + width("SELECTED ", 4) + 4, 116, push.shortened(p["current"].upper(), 10).rstrip(), 4,
                       TEXT)
    # Transport
    state = p["state"]
    if engine == "running" and not nosong:
        s.text(628, 12, "BAR.BEAT", 4, DIM)
        if state == "recording":
            s.text(628 + width("BAR.BEAT ", 4) + 20, 12, "RECORDING", 4, RED)
        if state == "playing":
            for i in range(56):
                w = 56 - abs(i * 2 - 55)
                s.fill(628, 58 + i, max(w, 1), 1, GREEN)
        elif state == "recording":
            for i in range(56):
                half = math.sqrt(max(0, 28 ** 2 - (i - 27.5) ** 2))
                s.fill(628 + 28 - round(half), 58 + i, 2 * round(half), 1, RED)
        elif state == "stopped":
            s.fill(632, 62, 48, 48, DIM)
        # Bar 1000 on shrinks to keep its gap to the BPM, on the same bottom line, y 127 (section 5)
        scale = fit_scale(p["position"], 11, POSITION_ROOM, MIN_SCALE)
        s.text(POSITION_X, 50 + 7 * (11 - scale), p["position"], scale, DIM if state == "stopped" else WHITE)
        s.text(BPM_X, 12, "BPM", 4, DIM)
        scale = fit_scale(p["bpm"], 8, 240)
        s.text(BPM_X, 50 + 7 * (8 - scale), p["bpm"], scale, WHITE)
        s.text(BPM_X, 118, "EXT CLOCK" if p.get("external") else "INT CLOCK", 4, DIM)
    # Health
    dash = "--"
    running = engine == "running"
    tile(s, "load", p["load"] if running else dash, p["load_state"] if running else "quiet")
    tile(s, "cpu", p.get("cpu", "19%"), "quiet")
    tile(s, "underruns", p["underruns"] if running else dash, p["under_state"] if running else "quiet")
    tile(s, "output", p["out"] if running else dash, p["out_state"] if running else "quiet")
    s.fill(0, HEADER_H, W, 2, LINE)


# --- The mix area (section 5) ---
def peak_text(db):
    return push.peak_text(db)


def level_text(db):
    return "" if db is None or round(db) < METER_BOTTOM_DB else str(round(db)) if db <= 0 else f"+{round(db)}"


def meter(s, x, y, w, h, t, mode):
    """The meter: trough, level by its dB zone, ticks cut through, the peak line."""
    bottom = y + h
    s.meters.append((x, y, w, h))
    s.fill(x, y, w, h, TROUGH)
    lit = meter_height(t.get("db"), h)
    zones = ((METER_BOTTOM_DB, -6, GREEN), (-6, 0, AMBER), (0, METER_TOP_DB, RED))
    for low_db, high_db, c in zones:
        low, high = meter_height(low_db, h), meter_height(high_db, h)
        if lit > low:
            top = min(lit, high)
            s.fill(x, bottom - top, w, top - low, c)
    cut = 2 if mode in ("wide", "full", "half") else 1
    for tick in TEMPLATES[mode]["ticks"]:
        ty = bottom - meter_height(tick, h)
        s.fill(x, ty, w, cut, BLACK)
    up = meter_height(t.get("hold"), h)
    line = 3 if mode in ("wide", "full", "half") else 2
    if up >= line:
        s.fill(x, bottom - up, w, line, WHITE)


def name_lines(name, lines, characters):
    """The name in at most this many lines: whole words where they fit, the last line cut keeping its number."""
    name = name.upper()
    if lines == 1 or len(name) <= characters:
        return [push.shortened(name, characters).rstrip()]
    words, first = name.split(" "), ""
    while words and len((first + " " + words[0]).strip()) <= characters:
        first = (first + " " + words.pop(0)).strip()
    if not first:  # one long word
        first, rest = name[:characters], name[characters:]
    else:
        rest = " ".join(words)
    rest = rest.strip()
    if len(rest) > characters and not rest[-1].isdigit() and " " in rest[:characters + 1]:
        rest = rest[:characters + 1].rsplit(" ", 1)[0]  # whole words only, when there's no number to keep
    return [first, push.shortened(rest, characters).rstrip()]


def heading(number, kind, name):
    """The strip's heading: its grid column and type (`1 KIT`), or `TRACK 1` when the name's first word is the type
    (a default name, `SYNTH 0`), so a number above a number never reads as swapped (section 13)."""
    if name.upper().split(" ")[0] == kind:
        return f"TRACK {number}"
    return f"{number} {kind}"


def strip(s, i, t, columns, rows, mode, any_solo, places=None):
    x, y, w, h = strip_rect(i, columns, rows, places)
    x, w = x + GAP // 2, w - GAP  # 4 px inside each edge
    s.box = (x, y, w, h)
    tp = TEMPLATES[mode]
    color = push.track_color(t["hue"])
    quiet = not t.get("solo") and (t.get("mute") or t.get("off") or any_solo)
    shown = push.dimmed(color) if quiet else color
    selected = t.get("selected")
    metered = t["kind"] not in ("MIDI", "CV")
    # Heading: number and type (full, half)
    if tp["head"] is not None:
        s.text(x + 6, y + tp["head"], heading(t["number"], t["kind"], t["name"]), tp.get("head_scale", 4),
               WHITE if selected else DIM)
        s.fill(x, y + tp["bar"], w, 8, shown)
    # Name key
    ky, kh = tp["key"]
    if mode == "mini":
        label_lines = [str(t["number"])]
    elif mode == "quarter":
        number = str(t["number"])
        room = fits(0, w - 16 - width(number + " ", 4), 4)
        label_lines = [number + " " + push.shortened(t["name"].upper(), room).rstrip()]
    else:
        label_lines = name_lines(t["name"], tp["name_lines"], fits(0, w - 8, tp.get("name_scale", 4)))
    name_scale = tp.get("name_scale", 4)
    pitch = 7 * name_scale + 8  # 36 at scale 4
    if selected:
        s.frame(x, y + ky, w, kh, WHITE, 2)
        s.fill(x + 4, y + ky + 4, w - 8, kh - 8, color)
        if quiet:
            s.fill(x + 7, y + ky + 7, w - 14, kh - 14, BLACK)
        ink, on = (DIM, BLACK) if quiet else (BLACK, color)
    else:
        s.frame(x, y + ky, w, kh, shown, 2)
        ink, on = (DIM if quiet else WHITE), BLACK
    first = y + ky + (kh - (len(label_lines) * pitch - 8)) // 2
    for n, line in enumerate(label_lines):
        s.center(x, first + n * pitch, w, line, name_scale, ink, on)
    if mode == "mini":  # the name, cut to 4, under the number
        s.center(x, y + 46, w, push.shortened(t["name"].upper(), 4).rstrip(), 4, DIM if quiet else TEXT)
    # Meter, or why there is none
    mx, my, mw, mh = tp["meter"]
    if not metered:
        mid = y + my + mh // 2
        if mode == "mini":
            s.center(x, mid - 14, w, t["kind"], 4, DIM)
        else:
            s.center(x, mid - 32, w, "NO", 4, DIM)
            s.center(x, mid + 4, w, "METER", 4, DIM)
    else:
        meter(s, x + mx - 4, y + my, mw, mh, t, mode)
        fader_mark(s, x + mx - 4, y + my, mw, mh, t, mode, quiet)
        hold = t.get("hold", t.get("db"))
        py, pscale = tp["peak"]
        text = peak_text(hold)
        if tp["peak_label"] is not None:
            s.text(x + 6, y + tp["peak_label"], "PEAK", 4, DIM)
        if t.get("over") and not t.get("covered"):
            s.fill(x, y + py - 4, mx - 12, 7 * pscale + 8, RED)
            s.text(x + 6, y + py, text, pscale, BLACK, RED)
        else:  # silence: a dash, so an empty place never looks broken
            s.text(x + 6, y + py, text or "--", pscale, TEXT if text else DIM)
        if tp["level"] is not None:
            ly, lscale = tp["level"]
            if tp["level_label"] is not None:
                s.text(x + 6, y + tp["level_label"], "LEVEL", 4, DIM)
            level = level_text(t.get("db"))
            s.text(x + 6, y + ly, level or "--", lscale, TEXT if level and mode != "quarter" else DIM)
    # SOLO, then MUTE (Arranger) or CLIP OFF (Session) in the same place: the two never both apply
    left = (mx - 12) if metered else w
    sy, sh, sscale = tp["solo"]
    ly2, lh, lscale2 = tp["lower"]
    solo_word, mute_word = ("S", "M") if mode == "mini" else ("SOLO", "MUTE")
    box_w = (7 * sscale + 8 if mode == "mini" else min(left, width("SOLO", sscale) + 16))
    def cut(top, height):  # a box the banner's or panel's edge would cut in two isn't drawn, nor its word
        return s.cover is not None and top < s.cover < top + height
    if t.get("solo") and not cut(y + sy, sh):
        s.fill(x, y + sy, box_w, sh, BLUE)
        s.center(x, y + sy + (sh - 7 * sscale) // 2, box_w, solo_word, sscale, BLACK, BLUE)
    if t.get("mute") and not cut(y + ly2, lh):
        s.fill(x, y + ly2, box_w, lh, AMBER)
        s.center(x, y + ly2 + (lh - 7 * lscale2) // 2, box_w, mute_word, lscale2, BLACK, AMBER)
    elif t.get("off") and mode != "mini" and not t.get("mute"):
        # CLIP OFF is 188 px at scale 4: beside a full or half strip's meter it takes two lines, CLIP at the MUTE
        # box's top and OFF 36 px under it. Quarter strips say OFF. Without a meter it is one line, centered.
        if mode == "quarter":
            lines = ["OFF"]
        elif mode == "wide":  # 188 px: one line fits the 200 px left of a wide strip's meter
            lines = ["CLIP OFF"]
        elif metered:
            lines = ["CLIP", "OFF"]
        else:
            lines = ["CLIP OFF"]
        top = y + ly2 if len(lines) == 2 else y + ly2 + (lh - 28) // 2
        for n, word in enumerate(lines):
            if metered:
                s.text(x + 6, top + 36 * n, word, 4, DIM)
            else:
                s.center(x, top + 36 * n, w, word, 4, DIM)
    s.box = None


def scale_labels(s, columns, rows, mode, used, places):
    """The meters' dB scale at the left of the first strip, on their ticks: full and wide strips only, and not 0,
    which would sit in the peak number's row and read as part of it (nor -12 beside wide strips: their level's row). Elsewhere the tick cuts carry the scale. The
    labels' right edge is 12 px left of the first strip's box: x 92 when the row is full."""
    if mode not in ("full", "wide"):
        return
    _, my, _, mh = TEMPLATES[mode]["meter"]
    right = strip_rect(0, columns, rows, places)[0] - (STRIP_X - SCALE_RIGHT)
    for r in range(used):
        _, y, _, _ = strip_rect(r * columns, columns, rows, places)
        bottom = y + my + mh
        for tick in TEMPLATES[mode].get("labels", TEMPLATES[mode]["ticks"][1:]):
            ty = bottom - meter_height(tick, mh)
            s.right(right, ty - 14, str(tick), 4, DIM)


def message(s, text, color, band=None):
    y = MIX_Y + MIX_H // 2 - 42
    if band:
        s.fill(0, y - 36, W, 156, band)
        s.center(0, y, W, text, 12, BLACK, band)
    else:
        s.center(0, y, W, text, 12, color)


def start_screen(s, build, starting):
    """What this is, in the mix's place: until the engine's song is up, 3 s at least (section 10)."""
    s.center(0, 260, W, "DELUQ", 24, WHITE)
    s.center(0, 460, W, f"BUILD {build}", 6, DIM)
    s.center(0, 580, W, "THE DELUGE FIRMWARE, MODIFIED", 10, WHITE)
    s.center(0, 710, W, "RXL: MODIFIED DRUM VOICES, SEE THE MANUAL", 6, TEXT)
    if starting:
        s.center(0, 900, W, "ENGINE STARTING", 6, DIM)


def popup(s, text):
    """The banner: over the tops of the strips, white frame, black inside, white text (section 8)."""
    y, h = MIX_Y, BANNER_H
    scale = 10 if width(text, 10) <= W - 96 else 8
    text = text[:fits(0, W - 96, scale)]
    s.fill(24, y, W - 48, h, WHITE)
    s.fill(28, y + 4, W - 56, h - 8, BLACK)
    s.center(0, y + (h - 7 * scale) // 2, W, text, scale, WHITE)


def menu_panel(s):
    """While a menu is open: the Push's own picture at 2x, as today's mirror, over the top of the mix (section 2)."""
    frame = push.case(dock=True)
    top = MIX_Y + 8
    s.fill(0, top - 4, W, 4, WHITE)
    s.fill(0, top + 320, W, 4, WHITE)
    for fy in range(160):
        row = []
        for c in frame.px[fy * 960:(fy + 1) * 960]:
            row += [c, c]
        for dy in range(2):
            start = (top + fy * 2 + dy) * W
            s.px[start:start + W] = row


def page(p):
    s = Screen()
    header(s, p)
    engine = p.get("engine", "running")
    if engine == "starting":
        start_screen(s, BUILD, True)
        return s
    if engine == "off":
        message(s, "ENGINE NOT RUNNING", BLACK, band=RED)
        return s
    if p["state"] == "nosong":
        message(s, "NO SONG", TEXT)
        overlays(s, p)  # a menu with no song (the browser, loading one) still shows (section 8)
        return s
    if p.get("start"):
        start_screen(s, BUILD, False)
        return s
    tracks = p["tracks"]
    places = min(len(tracks), 64)
    columns, rows, mode = plan(places)
    scale_labels(s, columns, rows, mode, -(-places // columns), places)
    any_solo = any(t.get("solo") for t in tracks)
    covered = bool(p.get("popup") or p.get("menu"))
    s.cover = MIX_Y + BANNER_H if p.get("popup") else PANEL_BOTTOM if p.get("menu") else None
    for i, t in enumerate(tracks[:64]):
        if covered and t.get("over"):
            t = dict(t, covered=True)
        strip(s, i, t, columns, rows, mode, any_solo, places)
    s.cover = None
    overlays(s, p)
    if p.get("future"):
        future(s)
    return s


def overlays(s, p):
    """The banner or the panel, over the strips or over NO SONG (section 8)."""
    if p.get("popup"):
        popup(s, p["popup"])  # its text comes in SharedMirror version 4 (section 11)
    if p.get("menu"):
        menu_panel(s)


def future(s):
    """The needs-data picture: where fields would go once the engine gives them (section 9)."""
    # Section, in the header under the mode
    s.fill(24, 116, 560, 28, BLACK)
    s.text(24, 116, "SECTION 2", 4, MAGENTA)
    # Volume and pan, in the full strip under SOLO / MUTE
    for i in range(3):
        x, y, w, h = strip_rect(i, 8, 1)
        s.text(x + 10, y + 400, "VOL", 4, MAGENTA)
        s.text(x + 10, y + 436, "-6.0", 4, MAGENTA)
        s.text(x + 10, y + 488, "PAN", 4, MAGENTA)
        s.text(x + 10, y + 524, "L12", 4, MAGENTA)
    s.dashed(STRIP_X + 4, MIX_Y + 388, 128, 260, MAGENTA)
    s.fill(STRIP_X + 7, MIX_Y + 572, 122, 72, BLACK)
    s.text(STRIP_X + 12, MIX_Y + 576, "NEEDS", 4, MAGENTA)
    s.text(STRIP_X + 12, MIX_Y + 612, "DATA", 4, MAGENTA)
    # The OLED, docked, at 4x
    ox, oy = 1000, MIX_Y + 300
    s.fill(ox, oy, 520, 200, BLACK)
    s.frame(ox, oy, 520, 200, WHITE, 4)
    s.center(ox, oy + 40, 520, "SWING", 6, WHITE)
    s.center(ox, oy + 110, 520, "50", 8, WHITE)
    s.dashed(ox - 12, oy - 12, 544, 224, MAGENTA)
    s.text(ox - 12, oy + 224, "NEEDS DATA: OLED IMAGE", 4, MAGENTA)
    # The Push's window: a bar over the 8 strips the Push shows
    s.fill(STRIP_X + 4, MIX_Y - 12, 8 * 224 - 8, 6, MAGENTA)


# --- The cases (section 10) ---
BUILD = "1A2B3C4D"
BASE = dict(song="NIGHT BUS", load="5%", load_state="quiet", underruns="0", under_state="quiet", out="-12",
            out_state="quiet", state="playing", position="12.3", bpm="100.0", cpu="19%", current="SYNTH 12")

ROWS = [("TR-808", "KIT", 0, -4.2, -3), ("SUB BASS", "SYNTH", 14, -11, -9), ("SYNTH 12", "SYNTH", 32, -21, -18),
        ("RHODES MK2 STAGE", "SYNTH", 64, -15, -15), ("WARM PAD", "SYNTH", 92, -24, -23),
        ("MIDI 3", "MIDI", 128, None, None), ("LEAD VOX", "AUDIO", 150, -14, -8), ("CV 1", "CV", 172, None, None)]
MORE = ["HATS", "CLAP", "PERC LOOP", "ARP", "STRINGS", "BRASS", "FX RISER", "NOISE", "BELL", "PLUCK", "ORGAN",
        "CHOIR", "GTR DI", "BASS DI", "ROOM MIC", "SUB 2"]
# The volume knob's position of each of ROWS, 0 to 128 (102 shows 40), as push_mix_page.tracks(); MIDI and CV have none
VOLUMES = [102, 96, 102, 87, 72, None, 92, None]


def tracks(n):
    out = []
    for i in range(n):
        if i < len(ROWS):
            name, kind, hue, db, hold = ROWS[i]
        else:
            name = MORE[(i - 8) % len(MORE)] + ("" if i < 24 else f" {i // 16}")
            kind = ("SYNTH", "KIT", "AUDIO", "SYNTH", "MIDI")[i % 5]
            hue = (i * 37) % 192
            db = None if kind == "MIDI" else -6 - (i * 7) % 30
            hold = None if db is None else db + 2
        volume = VOLUMES[i] if i < len(ROWS) else None if kind == "MIDI" else (i * 29) % 129
        out.append(dict(number=i + 1, name=name, kind=kind, hue=hue, db=db, hold=hold, volume=volume))
    return out


def case(n=8, changes=None, select=2, **over):
    ts = tracks(n)
    if select is not None:
        ts[select]["selected"] = True
        over.setdefault("current", ts[select]["name"])
    for i, change in (changes or {}).items():
        ts[i].update(change)
    return page({**BASE, "tracks": ts, "track_count": over.pop("track_count", n), **over})


def cases():
    silent = {i: dict(db=None, hold=None) for i in range(8)}
    return {
        "normal": case(),
        "few-tracks": case(3),
        "one-track": case(1, select=0),
        "four-tracks": case(4, select=1),
        # The first live grab (song HEADLESS): two synths with default names, the song's last output in column 1
        "two-tracks": case(2, {0: dict(name="SYNTH 1", kind="SYNTH", hue=0, db=-16, hold=-15),
                               1: dict(name="SYNTH 0", kind="SYNTH", hue=0, db=-16, hold=-13)}, select=1,
                           song="HEADLESS", current="SYNTH 0", position="1070.1", bpm="100.0", load="8%",
                           cpu="43%", out="-11"),
        "tracks-16": case(16, {9: dict(off=True, db=None, hold=None)}, select=10,
                          load="74%", load_state="warn"),
        "tracks-32": case(32, {3: dict(over=True, db=1.2, hold=2)}, select=12),
        "tracks-48": case(48, select=30, track_count=50),
        "solo-mute-arranger": case(8, {1: dict(solo=True), 3: dict(mute=True, db=None, hold=None),
                                       0: dict(db=None, hold=None), 2: dict(db=None, hold=None),
                                       4: dict(db=None, hold=None), 6: dict(mute=True, solo=True)},
                                   select=3, arranger=True),
        "clips-off-session": case(8, {1: dict(off=True, db=None, hold=None), 3: dict(off=True, db=None, hold=None),
                                      7: dict(off=True)}),
        "clipping": case(8, {0: dict(db=2.4, hold=3, over=True), 1: dict(db=-4, hold=-2)}, out="CLIP",
                         out_state="alarm", select=0),
        "overload": case(8, load="93%", load_state="alarm", underruns="3", under_state="alarm"),
        "underrun-past": case(8, underruns="3", under_state="past", load="66%", load_state="warn"),
        "recording-long-names": case(8, song="THE VERY LONG NAME OF A SONG 1", position="128.4", bpm="174.5",
                                     external=True, state="recording"),
        "stopped": case(8, {**silent, 0: dict(db=-31, hold=-19), 1: dict(db=-38, hold=-27),
                            6: dict(db=-35, hold=-22)}, state="stopped", position="STOP", out="-INF"),
        "no-song": page({**BASE, "song": "", "state": "nosong", "out": "-INF", "tracks": []}),
        "popup": case(8, {0: dict(db=2.4, hold=3, over=True)}, popup="FILTER FREQ: 32", select=0),
        "menu": case(8, menu=True),
        "no-song-menu": page({**BASE, "song": "", "state": "nosong", "out": "-INF", "tracks": [], "menu": True}),
        "engine-starting": page({**BASE, "engine": "starting", "tracks": []}),
        "engine-started": case(8, start=True, select=2),
        "engine-not-running": page({**BASE, "engine": "off", "cpu": "4%", "tracks": []}),
        "needs-data": case(8, future=True, select=2),
    }


# --- Output ---
def palette_rows(s, step=1):
    cache = {}
    for y in range(0, H, step):
        row = s.px[y * W:(y + 1) * W:step]
        out = []
        for c in row:
            b = cache.get(c)
            if b is None:
                b = cache[c] = bytes(push.rgb(c))
            out.append(b)
        yield b"".join(out)


def contact_sheet(screens, path):
    """Every case at half scale (every other pixel), two to a row, each under its name."""
    hw, hh, margin, label = W // 2, H // 2, 24, 44
    sheet_w = 2 * hw + 3 * margin
    back = bytes(push.rgb(LINE))
    names = list(screens)
    rows = []
    for k in range(0, len(names), 2):
        pair = names[k:k + 2]
        strip_label = Screen()
        for j, name in enumerate(pair):
            strip_label.text(j * (hw + margin), 8, name.replace("-", " "), 4, WHITE)
        for y in range(label):
            line = strip_label.px[y * W:(y + 1) * W]
            inner = b"".join(back if c == BLACK else bytes(push.rgb(c)) for c in line[:2 * hw + margin])
            rows.append(back * margin + inner + back * (sheet_w - margin - len(inner) // 3))
        halves = [list(palette_rows(screens[n], 2)) for n in pair]
        for y in range(hh):
            row = back * margin + halves[0][y] + back * margin
            row += halves[1][y] if len(halves) > 1 else back * hw
            rows.append(row + back * margin)
        rows += [back * sheet_w] * margin
    push.png(Path(path), sheet_w, len(rows), rows)


BAND = 8  # rows a checksum covers


def bands(screens, path):
    """Each case's picture as a CRC-32 (zlib's) of every BAND rows' 24-bit RGB bytes, top to bottom: the C++ page's
    pixel test (hdmi_mix_page_tests.cpp) draws the same cases and compares band by band. needs-data is design only."""
    import zlib
    out = ["// Made by docs/ux/hdmi_mix_page.py --bands: each reference picture's CRC-32 of every %d rows' RGB bytes." % BAND,
           "// Don't edit: run it again after changing the design's renderer.", ""]
    for name, s in screens.items():
        if name == "needs-data":
            continue
        rows = list(palette_rows(s))
        crcs = [zlib.crc32(b"".join(rows[y:y + BAND])) for y in range(0, H, BAND)]
        out.append('{"%s", {' % name)
        for i in range(0, len(crcs), 8):
            out.append("    " + " ".join("0x%08Xu," % c for c in crcs[i:i + 8]))
        out.append("}},")
    Path(path).write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        push.png(OUT / f"{name}.png", W, H, palette_rows(s))
    if "--sheet" in sys.argv:
        contact_sheet(screens, sys.argv[sys.argv.index("--sheet") + 1])
    if "--bands" in sys.argv:
        bands(screens, sys.argv[sys.argv.index("--bands") + 1])
