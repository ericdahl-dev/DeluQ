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
OLED_X, OLED_Y, OLED_W, OLED_H = 288, 3, 384, 132  # 3x, the OLED's rows 4 to 47
LEFT, RIGHT, PANEL_W = 10, 690, 260
KEYS = ("KNOB 1", "KNOB 2", "SYNTH", "KIT", "MIDI", "CV", "KNOB X", "KNOB Y")


FRAMES = Path(__file__).resolve().parent / "push-everyday/oled"


def frame_of(name):
    """An OLED image the firmware drew in the engine's tests: 6 pages of 128 bytes in hex, a byte 8 rows, the lowest bit
    on top. As the rows of the image, 48 of 128."""
    pages = [bytes.fromhex(line) for line in (FRAMES / f"{name}.txt").read_text().split()]
    return [[pages[y // 8][x] >> (y % 8) & 1 for x in range(128)] for y in range(48)]


def needs_all_rows(frame):
    return any(any(row) for row in frame[:4])


def oled(s, shown):
    """A frame of the firmware's, or a stand-in: up to three lines of 5x7 text at 3x. True if it takes the strip's place:
    with anything in rows 0 to 3 it shows whole, y 0 to 143."""
    if isinstance(shown, str):
        frame = frame_of(shown)
        whole = needs_all_rows(frame)
        for y, row in enumerate(frame[0 if whole else 4:]):
            for x, on in enumerate(row):
                if on:
                    s.fill(OLED_X + x * 3, (0 if whole else OLED_Y) + y * 3, 3, 3, WHITE)
        return whole
    for i, line in enumerate(shown):
        s.center(OLED_X, OLED_Y + 24 + i * 36, OLED_W, line[:21], 3, WHITE)
    return False


def keys(s, on=()):
    """What the buttons below the display push, in the name keys' places: filled while the button is bright."""
    for i, name in enumerate(KEYS):
        x = i * 120 + 2
        if name in on:
            s.fill(x, 140, 116, 20, WHITE)
        else:
            s.frame(x, 140, 116, 20, DIM)
        s.center(x, 143, 116, name, 2, BLACK if name in on else WHITE)


def starts(t, held):
    """A tap of Mute on a track whose clip is off switches it on, at once."""
    return held == "MUTE" and t.get("off") and not t.get("solo")


def tap_line(t, held, late):
    """What letting go now does: a tap for 0.4 s, then nothing."""
    if late:
        return "LET GO: NOTHING"
    return "TAP: START NOW" if starts(t, held) else "TAP: " + mix.shortened(t["name"].upper(), 16).rstrip()


def tap_key(s, i, t, held):
    """On the Mix and Device pages the tap's target is its name key, white for as long as a tap would count."""
    x = i * 120 + 2
    s.fill(x, 140, 116, 20, WHITE)
    s.center(x, 143, 116, "START NOW" if starts(t, held) else mix.shortened(t["name"].upper(), 9).rstrip(), 2, BLACK)
    return s


def track_panel(s, t, any_solo, held=None, late=False, unsaved=None):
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
        s.text(LEFT, 104, tap_line(t, held, late), 2, DIM)
        return
    said = device.notice({}, t, any_solo)
    if said:
        s.text(LEFT, 59, said[0], 2, said[1])
    if unsaved:
        s.text(LEFT, 84, "NOT SAVED:", 2, TEXT)
        s.text(LEFT, 104, ", ".join(unsaved), 2, TEXT)


def volume_bar(s, x, y, w, position):
    s.fill(x, y, w, 12, TROUGH)
    s.fill(x, y, 1, 12, DIM)
    s.fill(x + w - 1, y, 1, 12, DIM)
    at = round(position * (w - 1) / 128)
    s.fill(x, y, at + 1, 12, TEXT)
    gap = max(at - 3, 0)
    s.fill(x + gap, y, min(at + 4, w) - gap, 12, BLACK)
    s.fill(x + min(max(at - 1, 0), w - 3), y, 3, 16, WHITE)


LASTING = "CAN'T BE UNDONE"


def master_panel(s, m):
    """What the Master knob does now. m: does, touched, volume, hint; or act (with Shift) and stop."""
    s.text(RIGHT, 26, "SHIFT + MASTER" if "act" in m else "MASTER", 2, DIM)
    if "act" in m:
        stop, touched = m.get("stop"), m.get("touched")
        if stop:
            (s.fill if touched else s.frame)(RIGHT - 4, 46, width(m["act"], 3) + 8, 27, RED)
        s.text(RIGHT, 49, m["act"], 3, WHITE if not stop else BLACK if touched else RED)
        s.text(RIGHT, 84, m.get("how", ""), 2, AMBER if m.get("how") == LASTING else DIM)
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


def oled_view(lines, select=2, master=None, held=None, on=(), late=False, unsaved=None, **change):
    """With Mute or Solo held the keys' names give way to the tracks'."""
    s = Screen()
    ts = device.tracks(select, **change)
    solo = any(t.get("solo") for t in ts)
    whole = oled(s, lines)
    track_panel(s, ts[select], solo, held, late, unsaved)
    master_panel(s, master or VOLUME)
    if held:
        for i, t in enumerate(ts):
            mix.name_key(s, i, t, solo)
    elif not whole:
        keys(s, on)
    return s


# --- On the Mix and Device pages: a box at the right end of the top strip, over the bank's place ---
BOX_X, BOX_W = 842, 116
SHIFT_X, SHIFT_W = 722, 236  # with Shift, over the BPM too


def volume_box(s, position):
    s.fill(BOX_X - 2, 0, BOX_W + 4, 20, BLACK)
    s.fill(BOX_X, 0, BOX_W, 20, WHITE)
    s.center(BOX_X, 3, BOX_W, "SONG " + mix.volume_text(position), 2, BLACK)
    return s


def shift_box(s, act, stop=False, touched=False):
    ink = RED if stop else WHITE
    s.fill(SHIFT_X - 2, 0, SHIFT_W + 4, 20, BLACK)
    (s.fill if touched else s.frame)(SHIFT_X, 0, SHIFT_W, 20, ink)
    s.center(SHIFT_X, 3, SHIFT_W, "MASTER: " + act, 2, BLACK if touched else ink)
    return s


# --- Loading a song over changes that aren't saved ---
CHOICES = (("SAVE, THEN LOAD", 0), ("LOAD ANYWAY", 3), ("CANCEL", 6))  # each over two buttons


def load_question(song, new_name, loading, failed=None):
    s = Screen()
    at = 2 if failed else 0  # after a save that failed, a press by habit changes nothing
    s.center(0, 14, W, failed or f"{mix.shortened(song, 24)} ISN'T SAVED", 3, WHITE)
    s.center(0, 48, W, "IT HAS CHANGED SINCE IT WAS LOADED OR SAVED", 2, TEXT)
    s.center(0, 70, W, f"TO LOAD: {mix.shortened(loading, 24)}", 2, DIM)
    s.center(2, 118, 236, f"AS {mix.shortened(new_name, 16)}", 2, TEXT)
    s.center(362, 118, 236, "LOSES THE CHANGES", 2, RED)
    for i, (words, column) in enumerate(CHOICES):
        x = column * 120 + 2
        if i == at:
            s.fill(x, 140, 236, 20, WHITE)
        else:
            s.frame(x, 140, 236, 20, DIM)
        s.center(x, 143, 236, words, 2, BLACK if i == at else WHITE)
    return s


def load_wait(title, line, warning=None, hint=""):
    """While the engine saves or loads, or waits for the loop's end."""
    s = Screen()
    s.center(0, 34, W, title, 3, WHITE)
    s.center(0, 74, W, line, 2, TEXT)
    s.center(0, 98, W, hint, 2, DIM)
    if warning:
        s.center(0, 122, W, warning, 2, AMBER)
    return s


def start_screen(build):
    """From the engine's start until its song is up, 3 s at least, or until a press."""
    s = Screen()
    s.center(0, 10, W, "DELUQ", 6, WHITE)
    s.center(0, 62, W, f"BUILD {build}", 2, DIM)
    s.center(0, 88, W, "THE DELUGE FIRMWARE, MODIFIED", 3, WHITE)
    s.center(0, 126, W, "RXL: MODIFIED DRUM VOICES, SEE THE MANUAL", 2, TEXT)
    return s


# --- The cases ---
BUILD = "1A2B3C4D"
VOLUME = dict(does="SONG VOLUME", volume=64, hint="SHIFT: NEXT SECTION")
BROWSER = ("LOAD SONG", "FOUR ENGINES", "NIGHT BUS")
SONG_VIEW, CLIP_VIEW = ("NIGHT BUS", "SONG VIEW"), ("SYNTH", "T17 SOUNDTRACK")


def device_page(**over):
    return device.case("FM1-8P", 2, controls=device.fm18p(device.SOUNDTRACK), **over)


def cases():
    return {
        "song-view": oled_view(SONG_VIEW),
        "volume-turned": oled_view(SONG_VIEW, master={**VOLUME, "volume": 80, "touched": True}),
        "shift-section": oled_view(SONG_VIEW, master=dict(act="SECTION 3", how="WHEN THE LOOP ENDS")),
        "shift-stop-all": oled_view(SONG_VIEW, master=dict(act="STOP ALL", how="NO SECTION AFTER 4", stop=True)),
        "shift-stop-all-touched": oled_view(SONG_VIEW, master=dict(act="STOP ALL", how="NO SECTION AFTER 4", stop=True,
                                                                   touched=True)),
        "shift-armed": oled_view(SONG_VIEW, master=dict(act="2 LOOPS", how="THEN SECTION 3")),
        "clip-view": oled_view(CLIP_VIEW, master={**VOLUME, "hint": "SHIFT: PRESET"}, on=("SYNTH",)),
        "shift-preset": oled_view(CLIP_VIEW, master=dict(act="PRESET", how=LASTING), on=("SYNTH",)),
        "pad-held": oled_view(("VELOCITY", "64"), master=dict(does="SELECT", how="FOR WHAT YOU HOLD"), on=("SYNTH",)),
        "note-pads-held": oled_view(CLIP_VIEW, master=dict(act="NOTHING NOW", how="LET GO OF THE PADS"), on=("SYNTH",)),
        "shift-parameter": oled_view(("AUTOMATION", "CUTOFF"), master=dict(act="PARAMETER")),
        "browser": oled_view(BROWSER, master=dict(does="SELECT", how="PRESS: LOAD")),
        "browser-folder": oled_view(("SYNTHS", "FM1-8P", "303"), master=dict(does="SELECT", how="PRESS: OPEN")),
        "browser-not-saved": oled_view(BROWSER, master=dict(does="SELECT", how="PRESS: LOAD"),
                                       unsaved=("MUTES", "VOLUME", "TEMPO")),
        "mute-held": oled_view(SONG_VIEW, held="MUTE"),
        "mute-held-late": oled_view(SONG_VIEW, held="MUTE", late=True),
        "mute-held-clip-off": oled_view(SONG_VIEW, held="MUTE", off=True),
        "solo-held": oled_view(SONG_VIEW, held="SOLO"),
        "mute-tapped": oled_view(SONG_VIEW, off=True),
        "oled-horizontal-menu": oled_view("horizontal-menu", master=dict(does="SELECT", how="PRESS: OPEN")),
        "oled-context-menu": oled_view("context-menu", master=dict(does="SELECT", how="PRESS: CHOOSE")),
        "oled-popup": oled_view("popup-4-lines"),
        "mix-volume": volume_box(mix.case(), 80),
        "mix-shift-section": shift_box(mix.case(), "SECTION 3"),
        "mix-shift-stop-all": shift_box(mix.case(), "STOP ALL", stop=True),
        "mix-shift-stop-all-touched": shift_box(mix.case(), "STOP ALL", stop=True, touched=True),
        "mix-mute-held": tap_key(mix.case(), 2, mix.tracks()[2], "MUTE"),
        "device-volume": volume_box(device_page(), 80),
        "device-mute-clip-off": tap_key(device_page(change=dict(off=True), held="mute"), 2, device.tracks(2, off=True)[2],
                                        "MUTE"),
        "start": start_screen(BUILD),
        "load-question": load_question("NIGHT BUS", "NIGHT BUS 2", "FOUR ENGINES"),
        "load-save-failed": load_question("NIGHT BUS", "NIGHT BUS 2", "FOUR ENGINES", failed="NOT SAVED: CHECK THE CARD"),
        "load-saving": load_wait("SAVING NIGHT BUS 2", "THEN LOADING FOUR ENGINES"),
        "load-loading": load_wait("LOADING FOUR ENGINES", "NIGHT BUS PLAYS ON"),
        "load-armed": load_wait("FOUR ENGINES", "STARTS IN 2 LOOPS", "CHANGES FROM HERE ARE LOST",
                                "TURN MASTER: MORE OR FEWER"),
    }


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    screens = cases()
    for name, s in screens.items():
        mix.png(OUT / f"{name}.png", W, H, mix.rows_of(s))
    mix.contact_sheet(screens, OUT)
