#!/usr/bin/env python3
"""Renders the Push 2 Mix page mockups: docs/ux/push-mix-page.md is the design, this is its picture.

    python3 docs/ux/push_mix_page.py            writes docs/ux/push-mix-page/*.png
    python3 docs/ux/push_mix_page.py --contrast prints the contrast of every color pair
    python3 docs/ux/push_mix_page_test.py       checks the rules below against the design's worked examples

Standard library only. The glyphs are the host's own (kFont in deluge/tests/unit/surface/font5x7.cpp), read from
its source, and every color goes through RGB565, so a render shows the pixels the display can show.
"""
import math
import re
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "push-mix-page"
FONT_SOURCE = HERE.parents[1] / "deluge/tests/unit/surface/font5x7.cpp"
W, H, COLUMN = 960, 160, 120

# --- Colors, as RGB565 (section "Colors") ---
BLACK, WHITE, TEXT = 0x0000, 0xFFFF, 0xCE59
DIM, TROUGH, LINE = 0x8C71, 0x2124, 0x4208
GREEN, AMBER, RED, BLUE = 0x4E2D, 0xFD00, 0xFACA, 0x5D7F


def rgb(c):
    r, g, b = c >> 11, c >> 5 & 63, c & 31
    return r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2


def to565(r, g, b):
    return r >> 3 << 11 | g >> 2 << 5 | b >> 3


def contrast(a, b):
    def luminance(c):
        parts = [v / 255 for v in rgb(c)]
        parts = [v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in parts]
        return 0.2126 * parts[0] + 0.7152 * parts[1] + 0.0722 * parts[2]
    low, high = sorted((luminance(a), luminance(b)))
    return (high + 0.05) / (low + 0.05)


def from_hue(hue):
    """RGB::fromHue() of the engine, scaled so its largest channel is 255: 192 hues, red 0, green 64, blue 128."""
    hue %= 192
    def channel(center):
        away = min(abs(hue - center), 192 - abs(hue - center))
        return (1 + math.cos(math.pi * away / 64)) / 2 if away < 64 else 0
    parts = [channel(0), channel(64), channel(128)]
    top = max(parts)
    return tuple(round(255 * p / top) for p in parts)


def track_color(hue):
    """The track's hue at full brightness, then an eighth of the way to white at a time until it is 7:1 on black."""
    r, g, b = from_hue(hue)
    for step in range(9):
        c = to565(*(round(v + (255 - v) * step / 8) for v in (r, g, b)))
        if contrast(c, BLACK) >= 7:
            return c
    return WHITE


def dimmed(c):
    return to565(*(v * 3 // 5 for v in rgb(c)))


# --- Text: 5x7 glyphs in 6-pixel cells ---
def load_font():
    font = {}
    for char, rows in re.findall(r"\{'(\\?.)', \{([01b, ]+)\}\}", FONT_SOURCE.read_text()):
        font[char[-1]] = [int(r, 2) for r in rows.split(",")]
    # On the HDMI dashboard's branch (bypuh0jq) until it merges.
    font.setdefault("+", [0, 4, 4, 31, 4, 4, 0])
    return font


FONT = load_font()


def width(text, scale):
    return (6 * len(text) - 1) * scale if text else 0


def shortened(name, characters):
    """As the HDMI dashboard's shortened(): cut, but keeping a number at the end."""
    if len(name) <= characters:
        return name
    digits = len(name) - len(name.rstrip("0123456789"))
    if digits >= characters:
        digits = 0
    return name[:characters - digits] + name[len(name) - digits:]


# --- The meter: 1.5 pixels a dB, -48 to +6 ---
METER_TOP, METER_H, BOTTOM_DB, TOP_DB = 54, 81, -48, 6


def meter_height(db):
    return 0 if db is None else math.floor((min(max(db, BOTTOM_DB), TOP_DB) - BOTTOM_DB) * 1.5 + 0.5)


def peak_text(db):
    if db is None or round(db) < BOTTOM_DB:
        return ""
    return f"+{round(db)}" if db > 0 else str(round(db))


# --- The volume: the Deluge's volume knob, a number in the encoder header (section "Volume") ---
KNOB_TOP, KNOB_DEFAULT = 128, 102


def volume_text(position):
    """As the Deluge's own popup: the knob's position, 0 to 128, as 0 to 50, halves away from zero (std::round)."""
    return str(math.floor(position * 50 / KNOB_TOP + 0.5))


# --- The fader mark: the volume's place on the meter's scale (section "Fader mark") ---
def mark_height(position):
    """The meter height of the knob's gain against its default (102, the Deluge's 40): synths', kits' and audio's
    volume all go as the position squared, so 40 x log10(position / 102) dB. Position 0 is silence: the bottom."""
    return 0 if position <= 0 else meter_height(40 * math.log10(position / KNOB_DEFAULT))


def fader_mark(s, x, position, ink):
    """A left-pointing triangle, 5 wide and 9 high, its tip at X+109 on the row of the gain's height. Height 0 (under
    -48 dB) sits at y 134, one row higher than the scale gives, so a black row stays between it and the name key."""
    middle = min(METER_TOP + METER_H - mark_height(position), METER_TOP + METER_H - 1)
    for dy in range(-4, 5):
        s.fill(x + 109 + abs(dy), middle + dy, 5 - abs(dy), 1, ink)


class Screen:
    def __init__(self):
        self.px = [BLACK] * (W * H)

    def fill(self, x, y, w, h, c):
        assert x >= 0 and y >= 0 and x + w <= W and y + h <= H, (x, y, w, h)
        for row in range(y, y + h):
            self.px[row * W + x:row * W + x + w] = [c] * w

    def frame(self, x, y, w, h, c):
        self.fill(x, y, w, 1, c)
        self.fill(x, y + h - 1, w, 1, c)
        self.fill(x, y, 1, h, c)
        self.fill(x + w - 1, y, 1, h, c)

    def text(self, x, y, text, scale, c):
        for i, char in enumerate(text.upper()):
            for row, bits in enumerate(FONT.get(char, [0] * 7)):
                for col in range(5):
                    if bits >> (4 - col) & 1:
                        self.fill(x + (i * 6 + col) * scale, y + row * scale, scale, scale, c)

    def right(self, x, y, text, scale, c):
        self.text(x - width(text, scale), y, text, scale, c)

    def center(self, x, y, w, text, scale, c):
        self.text(x + (w - width(text, scale)) // 2, y, text, scale, c)


def readout(s, x, w, labels, value, state):
    """A health readout: quiet (dim), past (amber text) or alarm (filled)."""
    fill, color = {"quiet": (None, DIM), "past": (None, AMBER), "warn": (AMBER, BLACK), "alarm": (RED, BLACK)}[state]
    if fill is not None:
        s.fill(x, 0, w, 20, fill)
    s.text(x + 3, 2, labels[0], 1, color)
    s.text(x + 3, 11, labels[1], 1, color)
    s.text(x + 7 + width(max(labels, key=len), 1), 3, value, 2, color)


def key(s, i, name, chosen):
    """What the encoders turn, over the first two (section "Pans"): the one chosen filled."""
    x = i * COLUMN + 2
    if chosen:
        s.fill(x, 0, COLUMN - 4, 20, WHITE)
    else:
        s.frame(x, 0, COLUMN - 4, 20, DIM)
    s.center(x, 3, COLUMN - 4, name, 2, BLACK if chosen else WHITE)


def haze_key(s, chosen):
    """The third, 16 px narrower than the others: AUDIO LOAD's box begins at x 346 (section "The sends to HAZE")."""
    (s.fill if chosen else s.frame)(242, 0, 100, 20, WHITE if chosen else DIM)
    s.center(242, 3, 100, "HAZE", 2, BLACK if chosen else WHITE)


def status_line(s, p):
    key(s, 0, "VOLUME", not p.get("pans") and not p.get("sends"))
    key(s, 1, "PAN", p.get("pans"))
    haze_key(s, p.get("sends"))
    health_and_transport(s, p)


def health_and_transport(s, p):
    """The strip from x 346 on, the same on the Device page (push_device_page.py)."""
    readout(s, 346, 85, ("AUDIO", "LOAD"), p["load"], p["load_state"])
    readout(s, 434, 75, ("UNDER", "RUNS"), p["underruns"], p["under_state"])
    readout(s, 512, 81, ("OUT", "DBFS"), p["out"], p["out_state"])
    state = p["state"]
    if state == "playing":
        for i in range(12):
            h = 12 - abs(i * 2 - 11) // 2 * 2
            s.fill(606, 4 + i, h, 1, GREEN)
    elif state == "recording":
        for i, w in enumerate((4, 8, 10, 12, 12, 12, 12, 12, 12, 10, 8, 4)):
            s.fill(606 + (12 - w) // 2, 4 + i, w, 1, RED)
    elif state == "stopped":
        s.fill(606, 4, 12, 12, DIM)
    if state != "nosong":
        s.text(626, 3, p["position"], 2, WHITE if state != "stopped" else DIM)
        s.right(814, 3, p["bpm"], 2, WHITE)
        s.text(818, 10, "EXT" if p.get("external") else "BPM", 1, DIM)
    if p.get("bank"):
        s.right(956, 3, p["bank"], 2, TEXT)


# --- The pan: in the volume's place while the encoders turn the pans (section "Pans") ---
def pan_text(position):
    """As the Deluge's popup, -25 to 25 (halves away from zero), with a letter for the side: L13, C, R25."""
    value = position * 50 / KNOB_TOP - 25
    n = math.floor(abs(value) + 0.5)
    return "C" if n == 0 else f"{'L' if value < 0 else 'R'}{n}"


def pan_bar(s, x, position, ink):
    """A bar from the center, X+96, 16 px to either side, over a line."""
    away = (position - 64) * 16 / 64
    n = math.floor(abs(away) + 0.5)
    if position != 64:
        n = max(n, 2)  # one pixel beside the center line doesn't show
    n *= -1 if away < 0 else 1
    s.fill(x + 80, 31, 33, 1, DIM)
    s.fill(x + 96 + min(n, 0), 29, abs(n) + 1, 5, ink)
    s.fill(x + 96, 26, 1, 11, ink)


# --- The send to HAZE: in the volume's place while the encoders turn the sends ---
def send_text(position):
    """Numbered as the volume; one that isn't 0 never says so."""
    return "OFF" if position == 0 else str(max(1, int(volume_text(position))))


def is_quiet(t, any_solo):
    """The engine wouldn't play it: dimmed (section "Colors")."""
    return not t.get("solo") and bool(t.get("mute") or t.get("off") or any_solo)


def column(s, i, t, any_solo, pans=False, sends=False):
    x = i * COLUMN
    color = track_color(t["hue"])
    quiet = is_quiet(t, any_solo)
    shown = dimmed(color) if quiet else color
    volume = t.get("volume")
    heading = str(t["number"]) if volume is not None else f"{t['number']} {t['kind']}"
    small = (pans or sends) and volume is not None and len(heading) > 2  # the pan's letter would touch it
    s.text(x + 10, 32 if small else 25, heading, 1 if small else 2, DIM)
    if volume is not None:
        ink = DIM if quiet else WHITE
        if pans:
            s.right(x + 75, 25, pan_text(t["pan"]), 2, ink)
            pan_bar(s, x, t["pan"], ink)
        elif sends:
            s.right(x + 75, 25, send_text(t["send"]), 2, ink if t["send"] and sends != "dim" else DIM)  # dim: a step is held
        else:
            s.right(x + 75, 25, volume_text(volume), 2, ink)
    s.fill(x + 4, 44, 112, 4, shown)
    if t["kind"] in ("MIDI", "CV"):
        s.center(x + 76, 86, 32, "NO", 1, DIM)
        s.center(x + 76, 95, 32, "METER", 1, DIM)
    else:
        db, hold = t.get("db"), t.get("hold", t.get("db"))
        bottom = METER_TOP + METER_H
        s.fill(x + 76, METER_TOP, 32, METER_H, TROUGH)
        lit = meter_height(db)
        for low, high, c in ((0, 63, GREEN), (63, 72, AMBER), (72, 81, RED)):
            if lit > low:
                top = min(lit, high)
                s.fill(x + 76, bottom - top, 32, top - low, c)
        for tick in (0, -12, -24, -36):
            y = bottom - meter_height(tick)
            s.fill(x + 70, y, 4, 1, DIM)
            s.fill(x + 76, y, 32, 1, BLACK)
        s.text(x + 63, bottom - 72 - 3, "0", 1, DIM)
        if volume is not None:
            fader_mark(s, x, volume, DIM if quiet else WHITE)
        up = meter_height(hold)
        if up >= 2:
            s.fill(x + 76, bottom - up, 32, 2, WHITE)
        text = peak_text(hold)
        if t.get("over"):
            s.fill(x + 6, 51, 52, 20, RED)
            s.text(x + 10, 54, text, 2, BLACK)
        elif text:
            s.text(x + 10, 54, text, 2, TEXT)
    if t.get("solo"):
        s.fill(x + 6, 94, 54, 20, BLUE)
        s.text(x + 10, 97, "SOLO", 2, BLACK)
    if t.get("mute"):
        s.fill(x + 6, 117, 54, 20, AMBER)
        s.text(x + 10, 120, "MUTE", 2, BLACK)
    name_key(s, i, t, any_solo)


def name_key(s, i, t, any_solo):
    """The track's name over its button below the display, the same on the Device page."""
    x = i * COLUMN
    color = track_color(t["hue"])
    quiet = is_quiet(t, any_solo)
    name = shortened(t["name"].upper(), 9).rstrip()
    if t.get("selected") and quiet:
        s.fill(x + 2, 140, 116, 20, color)
        s.fill(x + 4, 142, 112, 16, BLACK)
        s.center(x + 2, 143, 116, name, 2, DIM)
    elif t.get("selected"):
        s.fill(x + 2, 140, 116, 20, color)
        s.center(x + 2, 143, 116, name, 2, BLACK)
    else:
        s.frame(x + 2, 140, 116, 20, dimmed(color) if quiet else color)
        s.center(x + 2, 143, 116, name, 2, DIM if quiet else WHITE)


def popup(s, text):
    s.fill(0, 44, W, 28, WHITE)
    s.fill(2, 46, W - 4, 24, BLACK)
    s.center(0, 48, W, text[:52], 3, WHITE)


def dock(s):
    """The OLED image's place, with a stand-in for the Deluge's picture: the mockup has no engine to draw one."""
    s.fill(351, 44, 258, 96, BLACK)
    s.frame(351, 44, 258, 96, WHITE)
    s.center(352, 56, 256, "SWING", 2, WHITE)
    s.center(352, 84, 256, "50", 4, WHITE)


def page(p):
    s = Screen()
    status_line(s, p)
    if p.get("message"):
        s.center(0, 81, W, p["message"], 3, TEXT)
    solo = any(t.get("solo") for t in p["tracks"])
    for i, t in enumerate(p["tracks"]):
        column(s, i, t, solo, p.get("pans"), p.get("sends"))
    if p.get("popup"):
        popup(s, p["popup"])
    if p.get("dock"):
        dock(s)
    return s


# --- The cases ---
BASE = dict(song="NIGHT BUS", load="5%", load_state="quiet", underruns="0", under_state="quiet", out="-12",
            out_state="quiet", state="playing", position="12.3", bpm="100.0")


def tracks():
    # The last number is the volume knob's position, 0 to 128 (102 shows 40); None: MIDI and CV have no volume.
    rows = [("TR-808", "KIT", 0, -4.2, -3, 102), ("SUB BASS", "SYNTH", 14, -11, -9, 96),
            ("SYNTH 12", "SYNTH", 32, -21, -18, 102), ("RHODES", "SYNTH", 64, -15, -15, 87),
            ("PAD", "SYNTH", 92, -24, -23, 72), ("MIDI 3", "MIDI", 128, None, None, None),
            ("VOX", "AUDIO", 150, -14, -8, 92), ("CV 1", "CV", 172, None, None, None)]
    return [dict(number=i + 1, name=n, kind=k, hue=h, db=d, hold=u, volume=v)
            for i, (n, k, h, d, u, v) in enumerate(rows)]


def case(changes=None, only=8, select=2, **over):
    ts = tracks()[:only]
    ts[select]["selected"] = True
    for i, change in (changes or {}).items():
        ts[i].update(change)
    return page({**BASE, "tracks": ts, **over})


SENDS = {i: dict(send=v) for i, v in enumerate((31, 0, 64, 0, 97, 0, 51, 0))}


def cases():
    silent = {i: dict(db=None, hold=None) for i in range(8)}
    second = [("LONG PAD SOUND", "SYNTH", 20, -13, -12, 102), ("ORCHESTRAL STR", "SYNTH", 45, -19, -16, 90),
              ("FIELD REC 128", "AUDIO", 100, -33, -30, 64), ("MIDI 16", "MIDI", 120, None, None, None)]
    return {
        "normal": case(),
        "muted-soloed": case({1: dict(solo=True), 3: dict(mute=True, db=None, hold=None),
                              0: dict(db=None, hold=None), 2: dict(db=None, hold=None),
                              4: dict(db=None, hold=None), 6: dict(mute=True, db=None, hold=None)},
                             select=3),
        "clipping": case({0: dict(db=2.4, hold=3, over=True), 1: dict(db=-4, hold=-2)}, out="CLIP",
                         out_state="alarm", select=0),
        "underrun": case(load="93%", load_state="alarm", underruns="3", under_state="alarm"),
        "clips-off": case({1: dict(off=True, db=None, hold=None), 3: dict(off=True, db=None, hold=None),
                           7: dict(off=True)}),
        "stopped": case(silent, state="stopped", position="STOP", out="-INF"),
        "few-tracks": case(only=3),
        "bank-long-names": page({**BASE, "song": "THE VERY LONG NAME OF A SONG 1", "position": "128.4",
                                 "bpm": "174.5", "external": True, "state": "recording", "bank": "9-12/12",
                                 "under_state": "past", "underruns": "2",
                                 "tracks": [dict(number=i + 9, name=n, kind=k, hue=h, db=d, hold=u, volume=v,
                                                 selected=i == 1)
                                            for i, (n, k, h, d, u, v) in enumerate(second)]}),
        "volumes": page({**BASE, "bank": "101/108", "tracks": [
            dict(number=101 + i, name=n, kind=k, hue=h, db=d, hold=u, volume=v, selected=i == 3)
            for i, (n, k, h, d, u, v) in enumerate((
                ("KICK", "KIT", 0, -6, -5, 128), ("SNARE", "KIT", 10, -60, None, 0),
                ("HATS", "KIT", 24, -30, -28, 1), ("BASS", "SYNTH", 40, -12, -10, 32),
                ("LEAD", "SYNTH", 64, -9, -7, 64), ("MIDI 2", "MIDI", 128, None, None, None),
                ("CHOIR", "AUDIO", 150, -20, -18, 96), ("RHODES", "SYNTH", 172, -16, -14, 127)))]}),
        "volume-zero-selected": case({2: dict(volume=0)}),
        "volumes-dimmed": case({1: dict(off=True, db=None, hold=None), 2: dict(off=True, db=None, hold=None),
                                6: dict(mute=True, db=None, hold=None)}),
        "pans": case({0: dict(pan=64), 1: dict(pan=64), 2: dict(pan=0), 3: dict(pan=30, off=True, db=None, hold=None),
                      4: dict(pan=100), 6: dict(pan=128)}, select=1, pans=True),
        "pans-from-101": page({**BASE, "bank": "101/108", "pans": True, "tracks": [
            {**t, "number": 101 + i, "pan": pan, "selected": i == 1}
            for i, (t, pan) in enumerate(zip(tracks(), (0, 128, 65, 63, 64, 0, 32, 0)))]}),
        "sends": case(SENDS, sends=True),
        "sends-from-101": page({**BASE, "bank": "101/108", "sends": True, "tracks": [
            {**t, "number": 101 + i, "send": send, "selected": i == 1, "mute": i in (0, 1)}
            for i, (t, send) in enumerate(zip(tracks(), (128, 0, 1, 2, 64, 0, 0, 0)))]}),
        "popup": case(popup="FILTER FREQ: 32"),
        "oled-dock": case(dock=True),
        "no-song": page({**BASE, "song": "", "state": "nosong", "out": "-INF", "tracks": [],
                         "message": "NO SONG"}),
    }


def png(path, w, h, rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    raw = b"".join(b"\0" + row for row in rows)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def rows_of(s, scale=1):
    for y in range(H):
        row = b"".join(bytes(rgb(c)) * scale for c in s.px[y * W:(y + 1) * W])
        for _ in range(scale):
            yield row


def contact_sheet(screens, out=OUT):
    margin, label, sheet_w = 24, 30, 2 * W + 48
    back = bytes(rgb(LINE))
    rows = []
    for name, s in screens.items():
        strip = Screen()
        strip.text(0, 12, name.replace("-", " "), 2, WHITE)
        for y in range(label):
            inner = b"".join(back if c == BLACK else bytes(rgb(c)) for c in strip.px[y * W:(y + 1) * W])
            rows.append(back * margin + inner + back * (sheet_w - margin - W))
        rows += [back * margin + row + back * margin for row in rows_of(s, 2)]
        rows += [back * sheet_w] * margin
    png(out / "contact-sheet-2x.png", sheet_w, len(rows), rows)


def print_contrast():
    pairs = [("WHITE", WHITE, BLACK), ("TEXT", TEXT, BLACK), ("DIM", DIM, BLACK), ("AMBER", AMBER, BLACK),
             ("RED", RED, BLACK), ("BLUE", BLUE, BLACK), ("GREEN", GREEN, BLACK), ("TROUGH", TROUGH, BLACK),
             ("GREEN/TROUGH", GREEN, TROUGH), ("AMBER/TROUGH", AMBER, TROUGH), ("RED/TROUGH", RED, TROUGH),
             ("WHITE/GREEN", WHITE, GREEN)]
    for name, a, b in pairs:
        print(f"{name:14} {a:#06x} #{'%02X%02X%02X' % rgb(a)} {contrast(a, b):5.1f}")
    worst = min(range(1, 193), key=lambda h: contrast(track_color(h), BLACK))
    print(f"track colors: least {contrast(track_color(worst), BLACK):.1f} at hue {worst};"
          f" dimmed outline least {min(contrast(dimmed(track_color(h)), BLACK) for h in range(192)):.1f}")


if __name__ == "__main__":
    if "--contrast" in sys.argv:
        print_contrast()
    else:
        OUT.mkdir(exist_ok=True)
        screens = cases()
        for name, s in screens.items():
            png(OUT / f"{name}.png", W, H, rows_of(s))
        contact_sheet(screens)
