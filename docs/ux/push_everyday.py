#!/usr/bin/env python3
"""Renders the mockups of push-everyday.md: the Master knob, Mute and Solo, the lower keys' names, loading over changes.

    python3 docs/ux/push_everyday.py        writes docs/ux/push-everyday/*.png
    python3 docs/ux/push_everyday_test.py   checks the rules below

Standard library only. The screen, glyphs and colors are the Mix page's (push_mix_page.py), and the Mix and Device pages
under the Master knob's box are drawn by their own renderers. The Deluge's OLED picture is a stand-in.
"""
from pathlib import Path

import push_device_page as device
import push_mix_page as mix
from push_mix_page import AMBER, BLACK, BLUE, DIM, H, RED, TEXT, TROUGH, W, WHITE, Screen, track_color, width

OUT = Path(__file__).resolve().parent / "push-everyday"

# --- The OLED view: the picture between two panels, over the keys' names ---
OLED_X, OLED_Y, OLED_W, OLED_H = 288, 5, 384, 129  # 3x, the OLED's rows 5 to 47: 0 to 4 are behind a Deluge's bezel
LEFT, RIGHT, PANEL_W = 10, 690, 260
KEYS = ("PRESS 1", "PRESS 2", "SYNTH", "KIT", "MIDI", "CV", "PRESS X", "PRESS Y")


def oled(s, lines):
    """The stand-in: up to three lines of the OLED's own 5x7 text at 3x."""
    s.fill(OLED_X, OLED_Y, OLED_W, OLED_H, BLACK)
    for i, line in enumerate(lines):
        s.center(OLED_X, OLED_Y + 22 + i * 36, OLED_W, line[:21], 3, WHITE)


def keys(s, on=()):
    """What the buttons below the display push, in the name keys' places: filled while the button is bright."""
    for i, name in enumerate(KEYS):
        x = i * 120 + 2
        if name in on:
            s.fill(x, 140, 116, 20, WHITE)
        else:
            s.frame(x, 140, 116, 20, DIM)
        s.center(x, 143, 116, name, 2, BLACK if name in on else WHITE)


def track_panel(s, t, any_solo, held=None):
    """Which track is selected, and why it doesn't sound; with Mute or Solo held, what they do now."""
    number = str(t["number"])
    s.text(LEFT, 26, number, 2, DIM)
    x = LEFT + width(number, 2) + 12
    s.text(x, 26, mix.shortened(t["name"].upper(), (LEFT + PANEL_W - x + 2) // 12).rstrip(), 2, TEXT)
    color = track_color(t["hue"])
    s.fill(LEFT, 44, PANEL_W, 4, mix.dimmed(color) if mix.is_quiet(t, any_solo) else color)
    if held:
        s.fill(LEFT - 4, 56, width(held, 2) + 8, 20, AMBER if held == "MUTE" else BLUE)
        s.text(LEFT, 59, held, 2, BLACK)
        s.text(LEFT, 84, "PRESS A TRACK BELOW", 2, WHITE)
        return
    said = device.notice({}, t, any_solo)
    if said:
        s.text(LEFT, 59, said[0], 2, said[1])


def volume_bar(s, x, y, w, position):
    s.fill(x, y, w, 12, TROUGH)
    s.fill(x, y, 1, 12, DIM)
    s.fill(x + w - 1, y, 1, 12, DIM)
    at = round(position * (w - 1) / 128)
    s.fill(x, y, at + 1, 12, TEXT)
    gap = max(at - 3, 0)
    s.fill(x + gap, y, min(at + 4, w) - gap, 12, BLACK)
    s.fill(x + min(max(at - 1, 0), w - 3), y, 3, 16, WHITE)


def master_panel(s, m):
    """What the Master knob does now. m: does, touched, volume, hint; or act (with Shift) and stop."""
    s.text(RIGHT, 26, "SHIFT + MASTER" if "act" in m else "MASTER", 2, DIM)
    if "act" in m:
        if m.get("stop"):
            s.fill(RIGHT - 4, 46, width(m["act"], 3) + 8, 27, RED)
        s.text(RIGHT, 49, m["act"], 3, BLACK if m.get("stop") else WHITE)
        s.text(RIGHT, 84, m.get("how", ""), 2, DIM)
        return
    if m["does"] != "SONG VOLUME":
        s.text(RIGHT, 49, m["does"], 3, WHITE)
        s.text(RIGHT, 84, m.get("how", ""), 2, DIM)
        return
    if m.get("touched"):
        s.fill(RIGHT - 4, 43, width("SONG VOLUME", 2) + 8, 20, WHITE)
    s.text(RIGHT, 46, "SONG VOLUME", 2, BLACK if m.get("touched") else WHITE)
    s.text(RIGHT, 70, mix.volume_text(m["volume"]), 3, WHITE)
    volume_bar(s, RIGHT + 50, 74, PANEL_W - 60, m["volume"])
    s.text(RIGHT, 108, m.get("hint", ""), 2, DIM)


def oled_view(lines, select=2, master=None, held=None, on=(), **change):
    """With Mute or Solo held the keys' names give way to the tracks'."""
    s = Screen()
    ts = device.tracks(select, **change)
    solo = any(t.get("solo") for t in ts)
    oled(s, lines)
    track_panel(s, ts[select], solo, held)
    master_panel(s, master or VOLUME)
    if held:
        for i, t in enumerate(ts):
            mix.name_key(s, i, t, solo)
    else:
        keys(s, on)
    return s


# --- On the Mix and Device pages: a box at the right end of the top strip, over the bank's place ---
BOX_X, BOX_W = 842, 116


def master_box(s, words, look="turned"):
    s.fill(BOX_X - 2, 0, BOX_W + 4, 20, BLACK)
    if look == "shift":
        s.frame(BOX_X, 0, BOX_W, 20, WHITE)
    else:
        s.fill(BOX_X, 0, BOX_W, 20, RED if look == "stop" else WHITE)
    s.center(BOX_X, 3, BOX_W, words, 2, WHITE if look == "shift" else BLACK)
    return s


# --- Loading a song over changes that aren't saved ---
CHOICES = (("SAVE, THEN LOAD", 0), ("LOAD ANYWAY", 3), ("CANCEL", 6))  # each over two buttons


def load_question(song, new_name, loading, at=0, failed=None):
    s = Screen()
    s.center(0, 14, W, failed or f"{mix.shortened(song, 24)} ISN'T SAVED", 3, WHITE)
    s.center(0, 48, W, "IT HAS CHANGED SINCE IT WAS LOADED OR SAVED", 2, TEXT)
    s.center(0, 70, W, f"TO LOAD: {mix.shortened(loading, 24)}", 2, DIM)
    s.center(2, 118, 236, f"AS {mix.shortened(new_name, 16)}", 2, TEXT)
    s.center(362, 118, 236, "THE CHANGES ARE LOST", 2, RED)
    for i, (words, column) in enumerate(CHOICES):
        x = column * 120 + 2
        if i == at:
            s.fill(x, 140, 236, 20, WHITE)
        else:
            s.frame(x, 140, 236, 20, DIM)
        s.center(x, 143, 236, words, 2, BLACK if i == at else WHITE)
    return s


# --- The cases ---
VOLUME = dict(does="SONG VOLUME", volume=64, hint="SHIFT: NEXT SECTION")
SONG_VIEW, CLIP_VIEW = ("NIGHT BUS", "SONG VIEW"), ("SYNTH", "T17 SOUNDTRACK")


def cases():
    return {
        "song-view": oled_view(SONG_VIEW),
        "volume-turned": oled_view(SONG_VIEW, master={**VOLUME, "volume": 80, "touched": True}),
        "shift-section": oled_view(SONG_VIEW, master=dict(act="SECTION 3", how="WHEN THE LOOP ENDS")),
        "shift-stop-all": oled_view(SONG_VIEW, master=dict(act="STOP ALL", how="NO SECTION AFTER 4", stop=True)),
        "shift-armed": oled_view(SONG_VIEW, master=dict(act="2 LOOPS", how="THEN SECTION 3")),
        "clip-view": oled_view(CLIP_VIEW, master={**VOLUME, "hint": "SHIFT: PRESET"}, on=("SYNTH",)),
        "shift-preset": oled_view(CLIP_VIEW, master=dict(act="PRESET", how="CAN'T BE UNDONE"), on=("SYNTH",)),
        "pad-held": oled_view(("VELOCITY", "64"), master=dict(does="SELECT", how="FOR WHAT YOU HOLD"), on=("SYNTH",)),
        "browser": oled_view(("LOAD SONG", "FOUR ENGINES", "NIGHT BUS"), master=dict(does="SELECT", how="PRESS: OPEN")),
        "mute-held": oled_view(SONG_VIEW, held="MUTE"),
        "solo-held": oled_view(SONG_VIEW, held="SOLO"),
        "mute-tapped": oled_view(SONG_VIEW, off=True),
        "mix-volume": master_box(mix.case(), "VOL 31"),
        "mix-shift-section": master_box(mix.case(), "SECTION 3", "shift"),
        "mix-shift-stop-all": master_box(mix.case(), "STOP ALL", "stop"),
        "device-volume": master_box(device.case("FM1-8P", 2, controls=device.fm18p(device.SOUNDTRACK)), "VOL 31"),
        "load-question": load_question("NIGHT BUS", "NIGHT BUS 2", "FOUR ENGINES"),
        "load-save-failed": load_question("NIGHT BUS", "NIGHT BUS 2", "FOUR ENGINES", failed="NOT SAVED: THE CARD IS FULL"),
    }


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        mix.png(OUT / f"{name}.png", W, H, mix.rows_of(s))
    mix.contact_sheet(screens, OUT)
