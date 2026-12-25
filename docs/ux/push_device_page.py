#!/usr/bin/env python3
"""Renders the Push 2 Device page mockups: docs/ux/push-device-page.md is the design, this is its picture.

    python3 docs/ux/push_device_page.py        writes docs/ux/push-device-page/*.png
    python3 docs/ux/push_device_page_test.py   checks the rules below against the design's worked examples

Standard library only. The screen, the glyphs, the colors, the readouts and the name keys are the Mix page's
(push_mix_page.py). The controls' positions come from the presets on the card, and their values from the hosted
engines' own curves (deluge/hosted/control_curves.h, whose tables are read from the source), so a value in a picture
is what the engine would say.
"""
import re
from pathlib import Path

import push_mix_page as mix
from push_mix_page import (AMBER, BLACK, BLUE, COLUMN, DIM, TEXT, TROUGH, W, WHITE, Screen, dimmed, is_quiet, name_key,
                           shortened, track_color, width)

HERE = Path(__file__).resolve().parent
OUT = HERE / "push-device-page"
DELUGE = HERE.parents[1] / "deluge"
CARD = DELUGE / "tests/unit/headless/card/SYNTHS"
TOP = 0xFFFFFFFF  # a position here is hosted::curve::up(): 0 at the bottom, this at the top

# --- The curves, as control_curves.h and control_text.h have them ---
CURVES = (DELUGE / "hosted/control_curves.h").read_text()


def table_of(name):
    return [int(v) for v in re.search(name + r"\[129\] = \{([^}]*)\}", CURVES).group(1).split(",")]


ATTACK_MS, DECAY_MS = table_of("kAttackMs"), table_of("kDecayMs")
SEMITONES = [int(v) for v in re.search(r"kSemitone\[13\] = \{([^}]*)\}", CURVES).group(1).split(",")]


def knob(step):
    """The position of one of a knob's steps, 0 to 128."""
    return min(step << 25, TOP)


def linear(x, low, high):
    return low + (x * (high - low) + 0x7FFFFFFF) // TOP


def linear_position(value, low, high):
    return ((value - low) * TOP + (high - low) // 2) // (high - low)


def choice(x, choices):
    return (x * choices) >> 32


def choice_position(value, choices):
    return ((2 * value + 1) << 32) // (2 * choices)


def table(x, points):
    step, part = x >> 25, x & 0x1FFFFFF
    return points[step] + (((points[step + 1] - points[step]) * part + (1 << 24)) >> 25)


def table_position(value, points):
    if value <= points[0]:
        return 0
    if value >= points[128]:
        return TOP
    step = max(i for i in range(128) if points[i] <= value)
    x = (step << 25) + ((value - points[step]) << 25) // (points[step + 1] - points[step])
    while table(x, points) < value:
        x += 1
    return x


HALF = 0x80000000


def balance(x, loud):
    if x <= HALF:
        return loud, (loud * x + HALF // 2) // HALF
    return (loud * (2 * HALF - x) + HALF // 2) // HALF, loud


def balance_position(first, second):
    loud = max(first, second)
    if loud <= 0 or first == second:
        return HALF
    if first == loud:
        return (second * HALF + loud // 2) // loud
    return min(2 * HALF - (first * HALF + loud // 2) // loud, TOP)


def milli_hz(cents):
    octave, semitone, part = cents // 1200, cents % 1200 // 100, cents % 100
    return (SEMITONES[semitone] + (SEMITONES[semitone + 1] - SEMITONES[semitone]) * part // 100) << octave


def hz_text(hz):
    if hz < 1000:
        return f"{hz} Hz"
    return f"{hz // 1000}.{hz % 1000 // 10:02} kHz" if hz < 10000 else f"{hz // 1000}.{hz % 1000 // 100} kHz"


def ms_text(ms):
    if ms < 1000:
        return f"{ms} ms"
    return f"{ms // 1000}.{ms % 1000 // 10:02} s" if ms < 10000 else f"{ms // 1000}.{ms % 1000 // 100} s"


# --- The two engines: name, bipolar, choices (controlInfo), and text at a position (controlText) ---
FM18P = (("CUTOFF", False, 0), ("RES", False, 0), ("ENV AMT", True, 0), ("ATTACK", False, 0), ("DECAY", False, 0),
         ("RELEASE", False, 0), ("OSC MIX", True, 0), ("CHORUS", False, 4))
BASS303 = (("CUTOFF", False, 0), ("RES", False, 0), ("ENV MOD", False, 0), ("DECAY", False, 0), ("ACCENT", False, 0),
           ("DRIVE", False, 0), ("SLIDE", False, 0), ("WAVE", False, 2))


def fm18p_text(i, x, loud=1000, gate=False):
    if i == 0:
        cents = linear(x, 0, 14400)
        return "OPEN" if cents >= 14400 else hz_text((milli_hz(cents) + 500) // 1000)
    if i == 1:
        return f"{(linear(x, 0, 1000) + 5) // 10} %"
    if i == 2:
        cents = linear(x, -16400, 16400)
        percent = (abs(cents) * 100 + 8200) // 16400
        return f"{'' if percent == 0 else '-' if cents < 0 else '+'}{percent} %"
    if i in (3, 4, 5):
        return "GATE" if gate else ms_text(table(x, ATTACK_MS if i == 3 else DECAY_MS))
    if i == 6:
        first, second = balance(x, loud)
        return "--" if loud <= 0 else f"1:{(first + 5) // 10} 2:{(second + 5) // 10}"
    return ("OFF", "I", "II", "FAST")[choice(x, 4)]


def bass303_text(i, x):
    if i == 7:
        return ("SAW", "SQUARE")[choice(x, 2)]
    pot = linear(x, 0, 127)
    if i == 0:
        return hz_text((milli_hz(6317 + pot * 3517 // 127) + 500) // 1000)
    if i == 3:
        return ms_text(200 * milli_hz(pot * 3986 // 127) // milli_hz(0))
    if i == 6:
        return ms_text(2 + (358 * pot + 63) // 127)
    if i == 5 and pot == 0:
        return "OFF"
    return f"{(pot * 100 + 63) // 127} %"


def record_of(preset):
    return bytes.fromhex(re.search(r'hostedRecord="([0-9a-f]+)"', (CARD / preset).read_text()).group(1))


def fm18p_params(preset):
    """The record's params by their name in fm1_8p_params.h: after the name, a list of (id, value)."""
    names = re.findall(r"^\s*FM_PARAM_(\w+)(?: = 0)?,",
                       (DELUGE / "hosted/fm1-8p/engine/fm1_8p_params.h").read_text(), re.M)
    data = record_of(preset)
    first = data.index(bytes((0, len(names), 0)), 2) + 2  # "0, how many", then the first id, 0
    return {name: int.from_bytes(data[first + 3 * i + 1:first + 3 * i + 3], "little", signed=True)
            for i, name in enumerate(names)}


def fm18p(preset, turned=None, automated=()):
    """The eight controls as a preset has them; turned: control to a knob step."""
    p = fm18p_params(preset)
    at = [linear_position(p["FILTER_CUTOFF_CENTS"], 0, 14400), linear_position(p["FILTER_RESONANCE"], 0, 1000),
          linear_position(p["FILTER_ENV_AMOUNT_CENTS"], -16400, 16400), table_position(p["AMP_ATTACK_MS"], ATTACK_MS),
          table_position(p["AMP_DECAY_MS"], DECAY_MS), table_position(p["AMP_RELEASE_MS"], DECAY_MS),
          balance_position(p["OSC1_LEVEL"], p["OSC2_LEVEL"]), choice_position(p["CHORUS_MODE"], 4)]
    loud, gate = max(p["OSC1_LEVEL"], p["OSC2_LEVEL"]), p["AMP_GATE"] != 0
    return controls(FM18P, at, lambda i, x: fm18p_text(i, x, loud, gate), turned, automated)


def bass303(preset, turned=None, automated=()):
    pots = record_of(preset)[5:]
    at = [linear_position(pots[id_], 0, 127) for id_ in (0, 1, 2, 3, 4, 8, 10)] + [choice_position(pots[5], 2)]
    return controls(BASS303, at, bass303_text, turned, automated)


def overridden(controls_, *which):
    for i in which:
        controls_[i]["overridden"] = True
    return controls_


def controls(info, preset, text, turned, automated):
    out = []
    for i, (name, bipolar, choices) in enumerate(info):
        set_ = turned is not None and i in turned
        x = knob(turned[i]) if set_ else preset[i]
        shown = text(i, x)
        out.append(dict(name=name, bipolar=bipolar, choices=choices, position=x, preset=preset[i], set=set_,
                        automated=i in automated, text=shown, idle=shown in ("GATE", "--")))
    return out


# --- One control (section "Each control's column") ---
BAR_X, BAR_Y, BAR_W, BAR_H = 10, 90, 100, 20
SHORT = 10  # an outline shorter than this has no inside to see: it would read as solid


def bar_x(position):
    """Where a position is on the bar: 0 to 99, halves up."""
    return (position * (BAR_W - 1) + HALF) >> 32


def value_text(s, x, y, text, ink):
    """The number at 3x and its unit at 2x on the same baseline; two values ("1:100 2:86") at 2x, one above the other."""
    first, _, rest = text.partition(" ")
    if ":" in rest:
        for line, part in ((y - 5, first), (y + 12, rest)):
            label, _, number = part.partition(":")
            words = max(len(first.partition(":")[0]), len(rest.partition(":")[0]))  # "LOW:60 BAND:40", or "1:86 2:86"
            s.text(x, line, label if words > 1 else label + ":", 2, DIM)
            s.text(x + (24 if words == 1 else 12 * words + 12), line, number, 2, ink)
        return
    s.text(x, y, first, 3, ink)
    s.text(x + width(first, 3) + 4, y + 7, rest, 2, ink)


def hollow(s, x, y, w, h, ink):
    """A 2 px outline, or filled where it is too narrow to have an inside."""
    s.fill(x, y, w, h, ink)
    if w > 4:
        s.fill(x + 2, y + 2, w - 4, h - 4, BLACK)


def mark(s, middle, y=BAR_Y):
    """The preset's own value, once the control is set: a triangle over the bar, pointing down at it."""
    for row in range(5):
        s.fill(middle - 4 + row, y - 7 + row, 9 - 2 * row, 1, TEXT)


def bar(s, x, c, color, y=BAR_Y):
    left = x + BAR_X
    if c["choices"]:
        n = c["choices"]
        cell = (BAR_W + 4) // n - 4
        at, own = choice(c["position"], n), choice(c["preset"], n)
        for i in range(n):
            place = left + i * (cell + 4)
            if i != at:
                s.fill(place, y, cell, BAR_H, TROUGH)
                s.frame(place, y, cell, BAR_H, DIM)
            elif c["set"]:
                s.fill(place, y, cell, BAR_H, color)
            else:
                hollow(s, place, y, cell, BAR_H, color)
        if c["set"]:
            mark(s, left + own * (cell + 4) + cell // 2, y)
        s.fill(left + at * (cell + 4), y + BAR_H + 2, cell, 3, WHITE)
        return
    s.fill(left, y, BAR_W, BAR_H, TROUGH)
    s.fill(left, y, 1, BAR_H, DIM)
    s.fill(left + BAR_W - 1, y, 1, BAR_H, DIM)
    at = bar_x(c["position"])
    start = bar_x(HALF) if c["bipolar"] else 0
    low, high = min(at, start), max(at, start)
    if high > low and (c["set"] or high - low >= SHORT):
        (s.fill if c["set"] else lambda *a: hollow(s, *a))(left + low, y, high - low + 1, BAR_H, color)
    if c["bipolar"]:
        s.fill(left + start, y - 2, 1, BAR_H + 4, WHITE)
    if c["set"] and c.get("preset") is not None:
        mark(s, left + bar_x(c["preset"]), y)
    gap = max(at - 3, 0)
    s.fill(left + gap, y, min(at + 4, BAR_W) - gap, BAR_H, BLACK)
    s.fill(left + at - 1, y, 3, BAR_H + 5, WHITE)


def control(s, i, c, hue, touched=False, covered=False, banner=False):
    x = i * COLUMN
    if touched:
        s.fill(x + 2, 21, 116, 21, WHITE)
        s.text(x + 10, 25, (c["text"].replace(" ", "") if covered else c["name"]), 2, BLACK)
    else:
        s.text(x + 10, 25, c["name"], 2, DIM if c["idle"] else WHITE)
    if not banner:
        value_text(s, x + 10, 55, c["text"], DIM if c["idle"] else WHITE)
    if c["idle"]:
        return
    bar(s, x, c, track_color(hue))
    if c["automated"]:
        overridden = c.get("overridden")
        (Screen.frame if overridden else Screen.fill)(s, x + 6, 116, 54, 18, track_color(hue))
        s.text(x + 10, 118, "AUTO", 2, track_color(hue) if overridden else BLACK)


# --- The Deluge's gold knobs, where there is no hosted engine (section "A track without its own page") ---
def gold_knob(s, i, name, step, color, bipolar=False, banner=False):
    """The name's last word in the header and what comes before it under the color bar, the Deluge's own number, and the
    bar 6 px lower than a control's, solid: no preset's value. A MIDI CC with no name of its own ("CC 74") stays whole
    in the header: its number alone, over the value, would read as a second value."""
    x = i * COLUMN
    before, _, telling = name.rpartition(" ")
    if re.fullmatch(r"CC \d+", name):
        before, telling = "", name
    s.text(x + 10, 25, telling[:9], 2, WHITE)
    if not banner:
        s.text(x + 10, 50, before[:9], 2, DIM)
        s.text(x + 10, 70, mix.pan_text(step) if bipolar else mix.volume_text(step), 3, WHITE)
    bar(s, x, dict(position=knob(step), choices=0, bipolar=bipolar, set=True), color, BAR_Y + 6)


RESET = "TOUCH A CONTROL TO RESET"


def notice(p, t, any_solo):
    """What takes the preset's place: (words, color, in a box), or None. The order is the design's; a box is for what is
    held in the hand, plain words for how the track is."""
    held = p.get("held")
    if held == "delete" and any(c["set"] for c in p.get("controls", ())):
        return RESET, WHITE, True
    if held in ("mute", "solo"):
        return held.upper(), AMBER if held == "mute" else BLUE, True
    if held == "step":
        return "STEP", WHITE, True
    if t.get("solo"):
        return None
    if t.get("mute") or t.get("off"):
        return "MUTED" if t.get("mute") else "CLIP OFF", AMBER, False
    return ("OTHER SOLO", BLUE, False) if any_solo else None


def identity(s, p, t, any_solo=False):
    """The top strip's left: the track's number, what plays it, and its whole name or a notice in the name's place."""
    said = notice(p, t, any_solo)
    if said and said[0] == RESET:  # the one that needs the whole room
        s.fill(6, 0, width(RESET, 2) + 8, 20, WHITE)
        s.text(10, 3, RESET, 2, BLACK)
        return
    number = str(t["number"])
    s.text(10, 3, number, 2, DIM)
    x = 10 + width(number, 2) + 12
    s.text(x, 3, p["engine"], 2, WHITE)
    x += width(p["engine"], 2) + 14
    end = 342
    if p.get("drum"):
        end = 264
        s.text(270, 2, "SHIFT+DEVICE", 1, DIM)
        s.text(270, 11, "THE KIT", 1, DIM)
    if said:
        words, color, box = said
        if box:
            s.fill(x - 4, 0, width(words, 2) + 8, 20, color)
        s.text(x, 3, words, 2, BLACK if box else color)
        return
    s.text(x, 3, shortened((p.get("drum") or t["name"]).upper(), (end - x + 2) // 12).rstrip(), 2, TEXT)


def page(p):
    s = Screen()
    mix.health_and_transport(s, p)
    if p.get("message"):
        s.center(0, 81, W, p["message"], 3, TEXT)
    chosen = next((t for t in p["tracks"] if t.get("selected")), None)
    solo = any(t.get("solo") for t in p["tracks"])
    if chosen:
        identity(s, p, chosen, solo)
        color = track_color(chosen["hue"])
        if p.get("song_knobs"):
            color = TEXT
        elif is_quiet(chosen, solo):
            color = dimmed(color)
        s.fill(4, 44, 952, 4, color)
    for i, c in enumerate(p.get("controls", ())):
        control(s, i, c, chosen["hue"], i == p.get("touched"), bool(p.get("dock")) and i in (3, 4),
                bool(p.get("popup")))
    for i, knob_ in enumerate(p.get("gold", ())):
        gold_knob(s, i, *knob_[:2], TEXT if p.get("song_knobs") else track_color(chosen["hue"]), *knob_[2:],
                  banner=bool(p.get("popup")))
    if p.get("line"):
        s.center(240, 84, 480, p["line"], 2, WHITE)
        s.center(240, 104, 480, p.get("hint", ""), 2, DIM)
        s.text(730, 25, "SCROLL X", 2, WHITE)
        s.text(850, 25, "SCROLL Y", 2, WHITE)
    for i, t in enumerate(p["tracks"]):
        name_key(s, i, t, solo)
    if p.get("popup"):
        mix.popup(s, p["popup"])
    if p.get("dock"):
        mix.dock(s)
    return s


# --- The cases ---
def tracks(select, **change):
    rows = [("TR-808", "KIT", 0), ("A02 ACID", "SYNTH", 14), ("T17 SOUNDTRACK", "SYNTH", 128), ("RHODES", "SYNTH", 64),
            ("T10 ORGAN 2", "SYNTH", 92), ("MIDI 3", "MIDI", 110), ("VOX", "AUDIO", 150), ("CV 1", "CV", 172)]
    out = [dict(number=i + 1, name=n, kind=k, hue=h) for i, (n, k, h) in enumerate(rows)]
    out[select].update(selected=True, **change)
    return out


def case(engine, select, **over):
    change = over.pop("change", {})
    ts = tracks(select, **change)
    if "solo" in over:
        ts[over["solo"]]["solo"] = True
    return page({**mix.BASE, "engine": engine, "tracks": ts, **over})


NOTHING_NOW = "ENCODERS 1 AND 2 TURN NOTHING NOW"
SOUNDTRACK, ORGAN = "FM1-8P/T17 SOUNDTRACK.XML", "FM1-8P/T10 ORGAN 2.XML"
TURNED = {0: 92, 1: 58, 2: 40, 5: 96, 7: 112}


def cases():
    return {
        "fm18p": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK)),
        "fm18p-turned": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, TURNED)),
        "303": case("303", 1, controls=bass303("303/A02 ACID.XML", {0: 74, 7: 96})),
        "gate-tone": case("FM1-8P", 4, controls=fm18p(ORGAN)),
        "automated": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, TURNED, automated=(0, 2, 7))),
        "overridden": case("FM1-8P", 2, controls=overridden(fm18p(SOUNDTRACK, TURNED, automated=(0, 2, 7)), 0)),
        "held-step": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, {**TURNED, 0: 118}, automated=(0,)), held="step"),
        "delete-held": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, TURNED), held="delete"),
        "mute-held": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK), held="mute"),
        "ends": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, {0: 128, 1: 0, 2: 0, 3: 0, 4: 128, 5: 1, 6: 64, 7: 0})),
        "touched": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, TURNED), touched=0),
        "muted-track": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK), change=dict(off=True)),
        "other-solo": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK), solo=3),
        "yellow-track": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, TURNED, automated=(0,)), change=dict(hue=32)),
        "no-hosted-engine": case("SYNTH", 3, gold=(("LPF FREQUENCY", 80), ("LPF RESONANCE", 32)),
                                 line="ENCODERS 1 AND 2 TURN THIS TRACK"),
        "song-view": case("SYNTH", 3, gold=(("MASTER LEVEL", 102), ("PAN", 64, True)),
                          line="ENCODERS 1 AND 2 TURN THE SONG", song_knobs=True),
        "kit": case("KIT", 0, gold=(("LPF FREQUENCY", 90), ("LPF RESONANCE", 20)),
                    line="ENCODERS 1 AND 2 TURN THIS DRUM", hint="SHIFT + DEVICE: THE KIT"),
        "hosted-drum": case("FM1-8P", 0, controls=fm18p("FM1-8P/T21 T O M S.XML"), drum="T21 T O M S"),
        "cv-track": case("CV", 7, line="NOTHING TO TURN ON A CV TRACK"),
        "song-view-off": case("SYNTH", 3, line=NOTHING_NOW, hint="SHIFT + DEVICE: THE SONG", song_knobs=True),
        "nothing-to-turn": case("AUDIO", 6, line=NOTHING_NOW),
        "midi-cc": case("MIDI", 5, gold=(("CC 74", 80), ("CC 71", 32)), line="ENCODERS 1 AND 2 SEND CCS"),
        "no-track": page({**mix.BASE, "tracks": [{**t, "selected": False} for t in tracks(0)],
                          "message": "SELECT A TRACK BELOW"}),
        "no-song": page({**mix.BASE, "song": "", "state": "nosong", "out": "-INF", "tracks": [],
                         "message": "NO SONG"}),
        "popup": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, TURNED), popup="SONG SAVED"),
        "menu-dock": case("FM1-8P", 2, controls=fm18p(SOUNDTRACK, TURNED), dock=True, touched=3),
    }


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        mix.png(OUT / f"{name}.png", W, mix.H, mix.rows_of(s))
    mix.contact_sheet(screens, OUT)
