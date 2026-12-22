#!/usr/bin/env python3
"""The Push 2 button LED rule of push-button-leds.md, and the pictures of it.

value(cc, surface) is the palette index a Push 2 button LED gets; main() draws the Push 2's buttons in each mode of the
document into push-button-leds/*.svg. Standard library only. If this file and the document disagree, the document is
right; push_button_leds_test.py checks the two agree.
"""
from dataclasses import dataclass, field
import os
import sys

# Palette indexes (Push 2 doc, Default Color Palettes; surface_mapping.h).
OFF = 0
WHITE_DIM = 16     # white buttons: the white palette's dark gray (32 of 128)
WHITE_ON = 127     # white buttons: full white (128)
RGB_WHITE = 122    # stock 204, 204, 204
RGB_GRAY = 123     # stock "light gray" 64, 64, 64: the gray dim of the RGB buttons
EMPTY_ROW = 124    # stock "dark gray" 20, 20, 20: a black audition square in a clip view, which still auditions
GREEN = 126        # stock 0, 255, 0
RED = 127          # stock 255, 0, 0
DIM_GREEN = 4      # DeluQ's cube: 16 r + 4 g + b by level (0, 40, 120, 255): 0, 40, 0
DIM_RED = 16       # 40, 0, 0. Entry 16 on a WHITE button is kLedDim; on an RGB button it is dark red
RATE_DIM = 21      # 40, 40, 40: what note_repeat_page.cpp sends today for the rates not chosen
RATE_ON = 63       # 255, 255, 255

LEVELS = (0, 40, 120, 255)

# Push 2 CCs (Push 2 doc, MIDI Mapping).
PLAY, RECORD, AUTOMATE = 85, 86, 89
LOWER_ROW = tuple(range(20, 28))
UPPER_ROW = tuple(range(102, 110))
SCENES = tuple(range(36, 44))
MIX, SETUP, REPEAT = 112, 30, 56
ARROW_LEFT, ARROW_RIGHT, PAGE_LEFT, PAGE_RIGHT = 44, 45, 62, 63
MASTER, METRONOME = 28, 9

# kButtons in surface_mapping.cpp: the Push buttons that stand for Deluge buttons, by CC, with the Deluge's name.
DELUGE_BUTTONS = {
    85: "PLAY", 86: "RECORD", 49: "SHIFT", 51: "SONG", 113: "CLIP", 50: "KEYBOARD", 119: "BACK", 111: "LOAD",
    87: "SAVE", 58: "SCALE", 31: "CROSS SCREEN", 3: "TAP TEMPO", 89: "LEARN", 116: "SYNC SCALING", 56: "TRIPLETS",
    110: "AFFECT ENTIRE", 22: "SYNTH", 23: "KIT", 24: "MIDI", 25: "CV", 20: "upper gold knob push",
    21: "lower gold knob push", 26: "X encoder push", 27: "Y encoder push", 28: "select encoder push",
    9: "tempo encoder push",
}
# Of those, the ones whose Deluge button has no LED (indicator_leds.h has none at x 0 or x 4): today always dark.
NO_DELUGE_LED = {20, 21, 26, 27, MASTER, METRONOME}
# The RGB buttons among the mapped ones (Push 2 doc, MIDI Mapping figure); the rest are white.
RGB_MAPPED = {PLAY, RECORD, AUTOMATE, *LOWER_ROW}
HOST_BUTTONS = {MIX, SETUP, ARROW_LEFT, ARROW_RIGHT, PAGE_LEFT, PAGE_RIGHT}


@dataclass
class Surface:
    """What the surface knows when it picks an LED value (surface_core.cpp, note_repeat_page.cpp, wav_take.cpp)."""
    lit: set = field(default_factory=set)        # Push CCs whose Deluge LED is lit now (a blink's lit phase included)
    held: set = field(default_factory=set)       # Push CCs held down now
    mix: bool = False                            # the Mix page shown
    note_view: bool = False                      # the keyboard screen (NoteRepeatPage::inNoteView())
    repeat: bool = False                         # note repeat on (only in Note view)
    rate: int = 4                                # note repeat's rate, 0 (1/4) to 7 (1/32t); 4 is 1/16, the default
    palette_set: bool = True                     # DeluQ's colors are in entries 1-63 (Core::paletteSet_)
    take: str = "idle"                           # the WAV take: idle, starting, stopping, recording, gap, error
    ms: int = 0                                  # the host's clock, for the take's blinks
    can: set = field(default_factory=lambda: {ARROW_RIGHT})  # arrows and Page that can move (Core::scrollLeds())
    sidebar: dict = field(default_factory=dict)  # scene and upper-row CCs: the Deluge pad color's palette index
    clip_view: bool = False                      # the instrument clip view is up: the strip's RowPlace is present


def rate_cc(rate):
    """The scene button of a rate: 1/4 on the top one (CC 43), as note_repeat_page.cpp has it."""
    return 43 - rate


def setup_value(s):
    """Setup (CC 30): the WAV take's LED when a take is on, otherwise dim, and full while held."""
    t = s.take
    if t == "recording":
        return WHITE_ON if s.ms % 1000 < 500 else WHITE_DIM
    if t == "gap":
        return WHITE_ON if s.ms % 500 < 250 else OFF
    if t == "error":
        return WHITE_ON if s.ms % 250 < 125 else OFF
    if t in ("starting", "stopping"):
        return WHITE_ON  # was 16; 16 is now idle (open question 2)
    return WHITE_ON if SETUP in s.held else WHITE_DIM


def lit_value(cc):
    """surface_mapping.cpp litValue()."""
    return {PLAY: GREEN, RECORD: RED, AUTOMATE: RGB_WHITE}.get(cc, RGB_WHITE if cc in LOWER_ROW else WHITE_ON)


def dim_value(cc, s):
    """The resting value of a mapped button: dim, in its own color where it has one."""
    if cc == PLAY:
        return DIM_GREEN if s.palette_set else RGB_GRAY
    if cc == RECORD:
        return DIM_RED if s.palette_set else RGB_GRAY
    if cc in RGB_MAPPED:
        return RGB_GRAY
    return WHITE_DIM


def value(cc, s):
    """The palette index the button's LED shows."""
    if cc in SCENES and s.note_view and s.repeat:
        return RATE_ON if cc == rate_cc(s.rate) else RATE_DIM
    if cc in SCENES and s.clip_view and s.sidebar.get(cc, OFF) == OFF:
        return EMPTY_ROW  # black, but it auditions its row (section 3.3)
    if cc in SCENES or cc in UPPER_ROW:
        return s.sidebar.get(cc, OFF)  # the Deluge's pad color; black stays black
    if cc == SETUP:
        return setup_value(s)
    if cc == MIX:
        return WHITE_ON if s.mix else WHITE_DIM
    if cc in (ARROW_LEFT, ARROW_RIGHT, PAGE_LEFT, PAGE_RIGHT):
        return WHITE_DIM if cc in s.can else OFF
    if cc == REPEAT and s.note_view:
        return WHITE_ON if s.repeat else WHITE_DIM
    if cc in DELUGE_BUTTONS:
        on = (cc in s.held) if cc in NO_DELUGE_LED else (cc in s.lit)
        return lit_value(cc) if on else dim_value(cc, s)
    return OFF


# ---- Pictures -------------------------------------------------------------------------------------------------------

def cube(entry):
    return LEVELS[entry // 16 % 4], LEVELS[entry // 4 % 4], LEVELS[entry % 4]


def look(cc, index, rgb):
    """How an LED reads, as a fill color for the picture. Dim levels are drawn a little brighter than their numbers so
    they read on a screen as they do on the Push (a lit LED in a dark room); the picture compares states, not lux."""
    if index == OFF:
        return "#121212"
    if not rgb:
        return {WHITE_DIM: "#4c4c4c", WHITE_ON: "#f4f4f4"}.get(index, "#9a9a9a")
    stock = {122: (230, 230, 230), 123: (92, 92, 92), 124: (44, 44, 44), 125: (40, 60, 255), 126: (40, 230, 40),
             127: (245, 45, 45)}
    if index in stock:
        r, g, b = stock[index]
    else:
        boost = {0: 18, 40: 92, 120: 170, 255: 250}
        r, g, b = (boost[c] for c in cube(index))
    return "#%02x%02x%02x" % (r, g, b)


def state_of(cc, index):
    if index == OFF:
        return "off"
    if (cc in SCENES or cc in UPPER_ROW) and index != EMPTY_ROW:
        return "deluge"
    if index in (WHITE_DIM, RGB_GRAY, DIM_GREEN, DIM_RED, RATE_DIM, EMPTY_ROW):
        return "dim"
    return "bright"


# Button rectangles in the Push 2 doc's MIDI Mapping figure (2064 wide), halved when drawn. cc: (x, y, w, h, label)
def layout():
    b = {
        3: (70, 190, 137, 55, "Tap Tempo"), 9: (207, 190, 137, 55, "Metronome"),
        30: (1795, 190, 98, 55, "Setup"), 59: (1893, 190, 98, 55, "User"),
        118: (70, 308, 100, 98, "Delete"), 119: (70, 408, 100, 98, "Undo"),
        52: (1662, 308, 100, 98, "Add Dev"), 53: (1662, 408, 100, 98, "Add Trk"),
        110: (1795, 308, 98, 98, "Device"), 112: (1893, 308, 98, 98, "Mix"),
        111: (1795, 408, 98, 98, "Browse"), 113: (1893, 408, 98, 98, "Clip"),
        60: (70, 573, 91, 57, "Mute"), 61: (162, 573, 91, 57, "Solo"), 29: (253, 573, 91, 57, "Stop"),
        28: (1662, 573, 100, 57, "Master"),
        46: (1860, 576, 67, 50, "Up"), 47: (1860, 718, 67, 50, "Down"),
        44: (1798, 640, 60, 67, "Left"), 45: (1929, 640, 60, 67, "Right"),
        35: (70, 672, 100, 96, "Convert"), 117: (70, 768, 100, 96, "Dbl Loop"), 116: (70, 866, 100, 96, "Quantize"),
        88: (70, 978, 100, 98, "Duplicate"), 87: (70, 1078, 100, 98, "New"),
        90: (70, 1193, 100, 90, "Fixed Len"), 89: (70, 1285, 100, 90, "Automate"),
        86: (70, 1377, 100, 98, "Record"), 85: (70, 1483, 100, 98, "Play"),
        56: (1795, 1020, 98, 98, "Repeat"), 57: (1893, 1020, 98, 98, "Accent"),
        58: (1795, 1135, 98, 55, "Scale"), 31: (1893, 1135, 98, 55, "Layout"),
        50: (1795, 1192, 98, 98, "Note"), 51: (1893, 1192, 98, 98, "Session"),
        55: (1860, 1311, 67, 50, "Oct Up"), 54: (1860, 1453, 67, 50, "Oct Dn"),
        62: (1798, 1375, 60, 67, "Page L"), 63: (1929, 1375, 60, 67, "Page R"),
        49: (1795, 1523, 98, 57, "Shift"), 48: (1893, 1523, 98, 57, "Select"),
    }
    lower_names = ["Knob 1", "Knob 2", "SYNTH", "KIT", "MIDI", "CV", "X push", "Y push"]
    for i in range(8):
        b[102 + i] = (400 + 152.5 * i, 190, 137, 57, "Upper %d" % (i + 1))
        b[20 + i] = (400 + 152.5 * i, 573, 137, 57, lower_names[i])
    rates = ["1/4", "1/4t", "1/8", "1/8t", "1/16", "1/16t", "1/32", "1/32t"]
    for k in range(8):
        cc = 43 - k
        b[cc] = (1662, 672 + 115.5 * k, 100, 101, "Scene %d" % (k + 1), rates[k])
    return b


MODES = [
    ("session", "Session view, stopped", "SONG lit. Every mapped button is dim; Session bright (the Deluge's SONG LED).",
     Surface(lit={51}, sidebar={102: 12, 103: 12, 104: 32, 105: 32, 43: 51, 42: 15, 41: 60, 40: 7})),
    ("clip-kit", "Clip view, kit, playing", "CLIP, KIT, PLAY lit. One drum selected (its color); the other audition "
     "squares are black on the Deluge but audition: dim 124.",
     Surface(lit={113, 23, 85}, can={ARROW_RIGHT, PAGE_RIGHT, PAGE_LEFT}, clip_view=True,
             sidebar={**{102 + i: 12 for i in range(6)}, 41: 51})),
    ("clip-synth", "Clip view, synth, stopped", "CLIP, SYNTH lit. The root note's audition square lit; the rest black "
     "on the Deluge, dim 124 here.",
     Surface(lit={113, 22}, can={ARROW_RIGHT, PAGE_RIGHT}, clip_view=True, sidebar={38: 28})),
    ("note", "Note view, Repeat off", "KEYBOARD lit. Repeat is note repeat here: dim 16 (it was off).",
     Surface(lit={50}, note_view=True)),
    ("note-repeat", "Note view, Repeat on, playing", "Repeat 127; scene buttons are the rates: 1/16 white 63, others 21.",
     Surface(lit={50, 85}, note_view=True, repeat=True)),
    ("mix", "Mix page shown (over Session)", "Mix 127. Nothing else changes: every other button still does its job.",
     Surface(lit={51}, mix=True, sidebar={102: 12, 103: 12, 104: 32, 105: 32, 43: 51, 42: 15, 41: 60, 40: 7})),
    ("setup-held", "Setup held, no WAV take", "Setup 127 while held. Record and Browse (the combos) keep their values.",
     Surface(lit={51}, held={SETUP}, sidebar={102: 12, 103: 12, 104: 32, 105: 32, 43: 51, 42: 15, 41: 60, 40: 7})),
    ("browse", "Deluge LOAD menu (Browse pressed)", "The Deluge blinks LOAD: Browse 127/16. Not a DeluQ mode.",
     Surface(lit={111}, can=set())),
    ("startup", "Start, palette not read yet", "Play and Record dim gray 123 until DeluQ's colors are set.",
     Surface(lit={51}, palette_set=False)),
]


def esc(t):
    return t.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def svg(mode):
    key, title, note, s = mode
    k = 0.5
    top = 64
    W, H = int(2064 * k), int(1640 * k) + top + 70
    out = ['<?xml version="1.0" encoding="UTF-8"?>',
           f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" '
           'font-family="Helvetica, Arial, sans-serif" font-size="10">',
           f'<title>Push 2 button LEDs: {esc(title)}</title>',
           f'<rect width="{W}" height="{H}" fill="#2a2a2e"/>',
           f'<text x="16" y="26" font-size="17" font-weight="bold" fill="#f2f2f2">{esc(title)}</text>',
           f'<text x="16" y="48" font-size="12" fill="#c8c8c8">{esc(note)} Not yet tried on the Push.</text>',
           f'<rect x="{20*k}" y="{top+30*k}" width="{2004*k}" height="{1580*k}" rx="8" fill="#1b1b1d" '
           'stroke="#444"/>']
    # Encoders, display, touch strip, pads: context only.
    for i, x in enumerate([128, 285] + [469 + 152.5 * j for j in range(8)] + [1893]):
        out.append(f'<circle cx="{x*k:.1f}" cy="{top+115*k:.1f}" r="{33*k:.1f}" fill="#0d0d0d" stroke="#555"/>')
    out.append(f'<rect x="{392*k}" y="{top+298*k}" width="{1220*k}" height="{218*k}" fill="#000" stroke="#555"/>')
    out.append(f'<text x="{1002*k}" y="{top+412*k}" text-anchor="middle" fill="#666" font-size="12">display'
               + (' (Mix page)' if s.mix else '') + '</text>')
    out.append(f'<rect x="{228*k}" y="{top+672*k}" width="{115*k}" height="{910*k}" rx="3" fill="#0d0d0d" '
               'stroke="#444"/>')
    for r in range(8):
        for c in range(8):
            out.append(f'<rect x="{(400+152.5*c)*k:.1f}" y="{top+(672+115.5*r)*k:.1f}" width="{137*k:.1f}" '
                       f'height="{101*k:.1f}" rx="3" fill="#161616" stroke="#333"/>')
    out.append(f'<text x="{1002*k}" y="{top+1135*k}" text-anchor="middle" fill="#5a5a5a" font-size="12">'
               'pads: the Deluge\'s colors, unchanged by this design</text>')
    for cc, spec in layout().items():
        x, y, w, h, label = spec[:5]
        sub = spec[5] if len(spec) > 5 else None
        v = value(cc, s)
        rgb = cc in RGB_MAPPED or cc in SCENES or cc in UPPER_ROW
        fill = look(cc, v, rgb)
        st = state_of(cc, v)
        mapped = cc in DELUGE_BUTTONS or cc in HOST_BUTTONS or cc in SCENES or cc in UPPER_ROW
        stroke = {"off": "#3a3a3a", "dim": "#777", "bright": "#ffffff", "deluge": "#9a8cff"}[st]
        dash = ' stroke-dasharray="4 3"' if cc in s.held or (key == "browse" and cc == 111) else ""
        X, Y, Wd, Hd = x * k, top + y * k, w * k, h * k
        out.append(f'<rect x="{X:.1f}" y="{Y:.1f}" width="{Wd:.1f}" height="{Hd:.1f}" rx="3" fill="{fill}" '
                   f'stroke="{stroke}" stroke-width="{2 if st == "bright" else 1}"{dash}/>')
        lum = int(fill[1:3], 16) * 0.3 + int(fill[3:5], 16) * 0.59 + int(fill[5:7], 16) * 0.11
        ink = "#000" if lum > 150 else ("#e8e8e8" if mapped else "#5c5c5c")
        out.append(f'<text x="{X+Wd/2:.1f}" y="{Y+Hd/2-1:.1f}" text-anchor="middle" fill="{ink}" font-size="9">'
                   f'{esc(sub if sub and s.note_view and s.repeat else label)}</text>')
        if mapped:
            tag = str(v)
            if key == "browse" and cc == 111:
                tag = "127/16"
            out.append(f'<text x="{X+Wd/2:.1f}" y="{Y+Hd/2+10:.1f}" text-anchor="middle" fill="{ink}" '
                       f'font-size="9" font-weight="bold">{tag}</text>')
    # Legend.
    ly = H - 44
    items = [("#121212", "#3a3a3a", "off: does nothing here (0)"), ("#4c4c4c", "#777", "dim: does something (16, 123, 124, 4, 16)"),
             ("#f4f4f4", "#ffffff", "bright: on, held or active"), ("#5c3cff", "#9a8cff", "Deluge pad color (sidebar)")]
    for i, (f, st, t) in enumerate(items):
        x = 16 + i * 252
        out.append(f'<rect x="{x}" y="{ly}" width="22" height="14" rx="2" fill="{f}" stroke="{st}"/>')
        out.append(f'<text x="{x+28}" y="{ly+11}" fill="#d0d0d0" font-size="11">{esc(t)}</text>')
    out.append(f'<text x="16" y="{ly+32}" fill="#9a9a9a" font-size="10">Numbers are the palette index sent. '
               'Dashed outline: held or blinking. Dim levels are drawn brighter than their lux so they read on a '
               'screen. docs/ux/push-button-leds.md is the rule.</text>')
    out.append('</svg>')
    return "\n".join(out) + "\n"


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    folder = os.path.join(here, "push-button-leds")
    os.makedirs(folder, exist_ok=True)
    for mode in MODES:
        with open(os.path.join(folder, mode[0] + ".svg"), "w") as f:
            f.write(svg(mode))
    print("wrote", len(MODES), "pictures to", folder, file=sys.stderr)


if __name__ == "__main__":
    main()
