#!/usr/bin/env python3
"""Renders the Device page's settings mockups: docs/ux/push-device-page-2.md is the design, this is its picture.

    python3 docs/ux/push_device_page_2.py        writes docs/ux/push-device-page-2/*.png
    python3 docs/ux/push_device_page_2_test.py   checks the rules below

Standard library only. The columns, bars and colors are the Device page's (push_device_page.py). The drum's presets are
copied from the engine's table (deluge/hosted/drum/drum_hosted.cpp, pull request 260), as are its curves.
"""
from pathlib import Path

import push_device_page as device
import push_mix_page as mix
from push_device_page import COLUMN, DIM, HALF, TEXT, TOP, W, WHITE, Screen, shortened, track_color, width
from push_mix_page import AMBER, BLACK, BLUE

OUT = Path(__file__).resolve().parent / "push-device-page-2"

# pitch drop drop-time tone-decay noise-filter noise-decay mix drive | wave fine tone-attack filter-type Q
# noise-attack clap vibrato-rate vibrato-depth volume click | noise-slope eq-freq eq-gain noise-width
(PITCH, DROP, DROP_TIME, T_DECAY, N_FILTER, N_DECAY, MIX, DRIVE, WAVE, FINE, T_ATTACK, FLT_TYPE, FLT_RES, N_ATTACK, CLAP,
 VIB_RATE, VIB_DPTH, LEVEL, CLICK, N_SLOPE, EQ_FREQ, EQ_GAIN, N_WIDTH) = range(23)
PRESETS = {
    "KICK": (31, 60, 64, 71, 88, 19, 43, 20, 0, 64, 0, 102, 14, 0, 0, 0, 0, 96, 0, 0, 64, 64, 0),
    "SNARE": (54, 18, 46, 62, 96, 65, 76, 38, 1, 64, 0, 92, 14, 0, 0, 0, 0, 69, 0, 0, 64, 64, 0),
    "CLOSED HAT": (114, 0, 62, 28, 112, 42, 127, 13, 3, 94, 0, 127, 32, 0, 0, 0, 0, 35, 0, 0, 64, 64, 0),
    "CLAP": (55, 48, 62, 28, 72, 70, 127, 44, 0, 109, 0, 64, 47, 0, 3, 0, 0, 48, 0, 0, 64, 64, 0),
    "COWBELL": (73, 0, 62, 66, 87, 40, 13, 32, 3, 6, 0, 64, 73, 0, 0, 93, 50, 35, 0, 0, 64, 64, 0),
    "BLIP": (81, 24, 25, 47, 82, 68, 0, 13, 0, 64, 0, 64, 19, 0, 0, 0, 0, 38, 0, 0, 64, 64, 0),
}
KIT = ("KICK", "SNARE", "CLOSED HAT", "OPEN HAT", "CLAP", "TOM", "ZAP", "METAL", "DEEP KICK", "HARD KICK", "TIGHT SNARE",
       "RIM", "LOW TOM", "SHAKER", "COWBELL", "BLIP")

# --- The pages: each slot a param, or None. The tone's on the left, the noise's on the right ---
PAGES = {"MAIN": (PITCH, DROP, DROP_TIME, T_DECAY, N_FILTER, N_DECAY, MIX, DRIVE),
         "SHAPE": (WAVE, T_ATTACK, VIB_RATE, VIB_DPTH, FLT_TYPE, FLT_RES, N_ATTACK, CLAP),
         "TRIM": (FINE, CLICK, EQ_FREQ, EQ_GAIN, N_WIDTH, N_SLOPE, None, LEVEL)}
NAMES = {PITCH: "PITCH", DROP: "DROP", DROP_TIME: "DROPTIME", T_DECAY: "T DECAY", N_FILTER: "N FILTER", N_DECAY: "N DECAY",
         MIX: "MIX", DRIVE: "DRIVE", WAVE: "WAVE", FINE: "FINE", T_ATTACK: "T ATTACK", FLT_TYPE: "FLT TYPE",
         FLT_RES: "FLT RES", N_ATTACK: "N ATTACK", CLAP: "CLAP", VIB_RATE: "VIB RATE", VIB_DPTH: "VIB DPTH",
         LEVEL: "LEVEL", CLICK: "CLICK", N_SLOPE: "N SLOPE", EQ_FREQ: "EQ FREQ", EQ_GAIN: "EQ GAIN",
         N_WIDTH: "N WIDTH"}
CHOICES = {WAVE: 4, CLAP: 5}
BIPOLAR = (FINE, FLT_TYPE, EQ_GAIN)


def text_of(id_, pot):
    """What the engine would say; for the live eight, as drum_hosted.cpp's controlText()."""
    time = lambda base, octaves: device.ms_text(max(1, round(base * 2 ** (pot * octaves / 127))))
    percent = f"{(pot * 100 + 63) // 127} %"
    if id_ == PITCH:
        return device.hz_text((device.milli_hz(pot * 100) + 500) // 1000)
    if id_ == DROP:
        return f"{pot // 2}.{pot % 2 * 5} st"
    if id_ == DROP_TIME:
        return time(1, 10)
    if id_ in (T_DECAY, N_DECAY):
        return time(2, 10.5)
    if id_ in (N_FILTER, EQ_FREQ):
        return device.hz_text((device.milli_hz(2800 + pot * 10400 // 127) + 500) // 1000)
    if id_ == MIX:
        return "TONE" if pot == 0 else "NOISE" if pot == 127 else percent + " N"
    if id_ == WAVE:
        return ("SINE", "TRI", "SAW", "SQUARE")[pot]
    if id_ == FINE:
        cents = int((pot - 64) * 50 / 64)
        return f"{cents:+d} CT" if cents else "0 CT"
    if id_ in (T_ATTACK, N_ATTACK):
        ms = 0.5 * 2 ** (pot * 8 / 127)
        return "OFF" if pot == 0 else f"{ms:.1f} MS" if ms < 9.95 else f"{ms:.0f} MS"
    if id_ == FLT_TYPE:
        if pot in (0, 64, 127):
            return {0: "LOW", 64: "BAND", 127: "HIGH"}[pot]
        # as the hit mixes the filter's outputs: the pot over 63.5 is how far from lowpass, 1 bandpass, 2 highpass
        up = min(max((pot * 200 + 63) // 127 if pot < 64 else ((2 * pot - 127) * 100 + 63) // 127, 1), 99)
        return f"LOW:{100 - up} BAND:{up}" if pot < 64 else f"BAND:{100 - up} HIGH:{up}"
    if id_ == FLT_RES:
        return f"{0.5 * 2 ** (pot * 4.5 / 127):.1f} Q"
    if id_ == CLAP:
        return "OFF" if pot == 0 else f"{pot} BURST" + "S" * (pot > 1)
    if id_ == VIB_RATE:
        hz = 0.99085 * 2 ** (pot * 11 / 127)
        return f"{hz:.1f} HZ" if hz < 9.95 else device.hz_text(round(hz))
    if id_ == VIB_DPTH:
        return "OFF" if pot == 0 else f"{pot // 10}.{pot % 10} ST"
    if id_ == CLICK:
        return "OFF" if pot == 0 else f"{max(1, (pot * 100 + 63) // 127)} %"
    if id_ == EQ_GAIN:
        steps = max(-63, pot - 64)
        tenths = (abs(steps) * 150 + 31) // 63
        size = f"{tenths // 10}.{tenths % 10}" if tenths < 100 else f"{(tenths + 5) // 10}"
        return f"{'-' if steps < 0 else '+'}{size} DB" if steps else "0 DB"
    if id_ == N_WIDTH and pot == 0:
        return "MONO"
    if id_ == N_SLOPE and pot in (0, 127):
        return "LINE" if pot else "CURVE"
    if id_ in (N_WIDTH, N_SLOPE):
        return f"{max(1, (pot * 100 + 63) // 127)} %"
    return str(pot) if id_ == LEVEL else percent


def idle_of(id_, pots):
    """Why a param changes nothing now, or None: the first reason that holds."""
    if id_ in (PITCH, DROP, DROP_TIME, T_DECAY, WAVE, FINE, T_ATTACK, VIB_RATE, VIB_DPTH) and pots[MIX] == 127:
        return "MIX NOISE"
    if id_ in (N_FILTER, N_DECAY, FLT_TYPE, FLT_RES, N_ATTACK, CLAP, N_SLOPE, N_WIDTH) and pots[MIX] == 0:
        return "MIX TONE"
    if id_ == DROP_TIME and pots[DROP] == 0:
        return "NO DROP"
    if id_ == EQ_FREQ and pots[EQ_GAIN] == 64:
        return "NO GAIN"
    return "NO DEPTH" if id_ == VIB_RATE and pots[VIB_DPTH] == 0 else None


def position(id_, pot):
    if id_ in CHOICES:
        return device.choice_position(pot, CHOICES[id_])
    if id_ in BIPOLAR:  # 64 is the center exactly
        return pot * HALF // 64 if pot <= 64 else HALF + (pot - 64) * (TOP - HALF) // 63
    return device.linear_position(pot, 0, 127)


def params(page, preset, turned=None, automated=(), saved=False):
    """A page's eight columns as a preset has them, None for an empty one; turned: a param to its pot."""
    own = PRESETS[preset]
    pots = [(turned or {}).get(i, v) for i, v in enumerate(own)]
    if saved:  # what was turned is the preset's now
        own, turned = pots, None
    out = []
    for id_ in PAGES[page]:
        if id_ is None:
            out.append(None)
            continue
        why = idle_of(id_, pots)
        out.append(dict(name=NAMES[id_], bipolar=id_ in BIPOLAR, choices=CHOICES.get(id_, 0),
                        position=position(id_, pots[id_]), preset=position(id_, own[id_]), set=id_ in (turned or {}),
                        automated=id_ in automated, text=text_of(id_, pots[id_]), idle=why is not None, why=why))
    return out


# --- The top strip: the page's keys, whose sound it is, and the transport ---
KEYS_END = 364  # where the names begin, after three keys


def page_keys(s, chosen, changed=()):
    """The keys, the page shown filled. A square after the word: something on its page isn't the preset's."""
    for i, name in enumerate(PAGES):
        mix.key(s, i, name, name == chosen)
        if name in changed:
            s.fill(i * COLUMN + 104, 7, 6, 6, BLACK if name == chosen else TEXT)


def said_of(p):
    """What takes the name's place, first come first: (words, color, in a box). The Device page's order, and three more."""
    held, main = p.get("held"), p["page"] == "MAIN"
    if held == "delete" and any(c and c["set"] for c in p["params"]):
        return "TOUCH: RESET", WHITE, True
    if held == "mute":
        return "MUTE A TRACK", AMBER, True
    if held == "solo":
        return "SOLO A TRACK", BLUE, True
    if held == "shift":
        return "DEVICE: KIT", WHITE, True
    if held == "step":
        return ("STEP" if main else "NOT PER STEP"), WHITE, True
    if p.get("whose"):  # for 1.5 s: whether a turn here is this clip's or every clip's
        return ("THIS CLIP" if main else "ALL CLIPS"), WHITE, False
    if p.get("state") == "recording" and not main:
        return "NO AUTO", AMBER, False
    if p.get("mute") or p.get("off"):
        return "MUTED" if p.get("mute") else "CLIP OFF", AMBER, False
    return ("OTHER SOLO", BLUE, False) if p.get("other_solo") else None


LASTING = ("NO AUTO", "MUTED", "CLIP OFF", "OTHER SOLO")


def identity(s, p):
    """The synth and the drum. A notice of the hand's, or whose a turn is, takes the place of both: at most 12 characters,
    ending before an alarm. A lasting one takes only the synth's: which drum it is must stay."""
    words, color, box = said_of(p) or (p["engine"], WHITE, False)
    if words != p["engine"] and words not in LASTING:
        if box:
            s.fill(KEYS_END - 2, 0, width(words, 2) + 8, 20, color)
        s.text(KEYS_END + 2, 3, words, 2, BLACK if box else color)
        return
    s.text(KEYS_END, 3, words, 2, color)
    x = KEYS_END + width(words, 2) + 14
    room = ((504 if p.get("alarm") else 594) - x + 2) // 12
    if room > 0:
        s.text(x, 3, shortened(p.get("named", p["drum"]), room).rstrip(), 2, TEXT)


def transport(s, p):
    """The Mix page's transport; its health readouts only when one isn't quiet: the most serious, at x 512."""
    s_ = Screen()
    mix.health_and_transport(s_, {**mix.BASE, **{k: p[k] for k in ("state",) if k in p}})
    for y in range(20):
        s.px[y * W + 600:y * W + 840] = s_.px[y * W + 600:y * W + 840]
    if p.get("alarm"):
        mix.readout(s, 512, 81, *p["alarm"])


# --- The lower keys: the kit's drums while the page shows one ---
def drum_keys(s, first, selected, hue, count=16, named=None):
    color = track_color(hue)
    for i, name in enumerate(KIT[first:first + 8]):
        name = named if named and first + i == selected else name
        x, word = i * COLUMN + 2, shortened(name, 9).rstrip()
        (s.fill if first + i == selected else s.frame)(x, 140, 116, 20, color)
        s.center(x, 143, 116, word, 2, BLACK if first + i == selected else WHITE)
    if count > 8:  # the key over upper button 8: the next eight
        s.frame(842, 0, 116, 20, DIM)
        s.center(842, 3, 116, f"DRUMS {first // 8 + 1}/{(count + 7) // 8}", 2, WHITE)
    else:
        s.center(842, 3, 116, "DRUMS", 2, DIM)


def column(s, i, c, hue, touched=False, banner=False, dark=False):
    if c is None:
        return
    if dark:
        c = {**c, "idle": True, "why": None}
    device.control(s, i, c, hue, touched and not dark, False, banner)
    if c.get("why"):
        s.text(i * COLUMN + 10, 93, c["why"], 2, DIM)


def page(p):
    s, hue = Screen(), 0
    page_keys(s, p["page"], p.get("changed", ()))
    transport(s, p)
    device.song_key(s, False)
    identity(s, p)
    s.fill(4, 44, 952, 4, mix.dimmed(track_color(hue)) if p.get("off") else track_color(hue))
    for i, c in enumerate(p["params"]):
        column(s, i, c, hue, i == p.get("touched"), bool(p.get("popup")), p.get("held") == "step" and p["page"] != "MAIN")
    if p.get("build") == 1 or p.get("held") in ("mute", "solo", "shift"):
        for i, t in enumerate(device.tracks(0)):
            mix.name_key(s, i, t, False)
    else:
        drum_keys(s, p.get("first", KIT.index(p["drum"]) // 8 * 8), KIT.index(p["drum"]), hue, named=p.get("named"))
        if p.get("held") == "delete" and p.get("changed"):  # Delete and this key: every page of the drum
            x = KIT.index(p["drum"]) % 8 * COLUMN + 2
            s.fill(x, 140, 116, 20, WHITE)
            s.center(x, 143, 116, "RESET ALL", 2, BLACK)
    if p.get("popup"):
        mix.popup(s, p["popup"])
    return s


def case(page_, drum, turned=None, automated=(), saved=False, **over):
    changed = [name for name, ids in PAGES.items() if not saved and any(i in (turned or {}) for i in ids)]
    return page({"engine": "DRUM", "changed": changed, "page": page_, "drum": drum, "params": params(page_, drum, turned, automated, saved), **over})


def sample_drum():
    """A drum of samples in the same kit: no pages, so no keys above; the drums stay below."""
    s, hue = device.case("KIT", 0, gold=(("LPF FREQUENCY", 90), ("LPF RESONANCE", 20)),
                         line="ENCODERS 1 AND 2 TURN THIS DRUM", hint="SHIFT + DEVICE: THE KIT"), 0
    s.fill(0, 139, W, 21, BLACK)
    drum_keys(s, 0, 5, hue)
    return s


def small_kit():
    """A kit of eight drums or fewer: no other eight, so no key, only what the keys below are."""
    s = case("MAIN", "KICK")
    s.fill(840, 0, 120, 20, BLACK)
    s.fill(0, 139, W, 21, BLACK)
    drum_keys(s, 0, 0, 0, count=8)
    return s


SHAPED = {WAVE: 2, VIB_RATE: 60, VIB_DPTH: 24, FLT_TYPE: 40, N_ATTACK: 30, CLAP: 2}


ALARM = (("AUDIO", "LOAD"), "93%", "alarm")


def cases():
    return {
        # The first build: the lower keys are the tracks, as today
        "first-build": case("SHAPE", "KICK", SHAPED, touched=4, build=1),
        "first-build-trim": case("TRIM", "KICK", {FINE: 80}, build=1),
        "trim-click": case("TRIM", "KICK", {CLICK: 80}, touched=1, build=1),
        "trim-peak": case("TRIM", "SNARE", {EQ_FREQ: 90, EQ_GAIN: 96, N_WIDTH: 80, N_SLOPE: 127}, touched=3, build=1),
        "this-clip": case("MAIN", "KICK", {DROP: 90}, whose=True, build=1),
        "all-clips": case("SHAPE", "KICK", SHAPED, whose=True, build=1),
        "delete-held": case("SHAPE", "KICK", SHAPED, held="delete", build=1),
        "alarm-delete-held": case("SHAPE", "KICK", SHAPED, held="delete", alarm=ALARM, build=1),
        "record-on": case("SHAPE", "SNARE", state="recording", build=1),
        # The second: the lower keys are the kit's drums. The pages themselves are the same in both
        "main": case("MAIN", "KICK"),
        "main-shape-changed": case("MAIN", "KICK", {**SHAPED, DROP: 90}),
        "shape": case("SHAPE", "KICK"),
        "cowbell-shape": case("SHAPE", "COWBELL"),
        "mix-noise": case("SHAPE", "CLAP"),
        "mix-tone": case("SHAPE", "BLIP"),
        "main-mix-noise": case("MAIN", "CLOSED HAT"),
                "step-held": case("SHAPE", "SNARE", held="step"),
        "mute-held": case("SHAPE", "KICK", held="mute"),
        "shift-held-tracks": case("SHAPE", "KICK", held="shift"),
        "delete-key": case("SHAPE", "KICK", SHAPED, held="delete"),
        "other-eight": case("SHAPE", "KICK", first=8),
        "small-kit": small_kit(),
        "alarm": case("SHAPE", "CLOSED HAT", alarm=ALARM),
        "sample-drum": sample_drum(),
        # The third: saving and loading a drum from its key
        "trim": case("TRIM", "KICK", {FINE: 80}),
        "saved": case("TRIM", "KICK", {FINE: 80}, saved=True, named="KICK 2", popup="SAVED: SYNTHS/DRUM/KICK 2"),
    }


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        mix.png(OUT / f"{name}.png", W, mix.H, mix.rows_of(s))
    mix.contact_sheet(screens, OUT)
