#!/usr/bin/env python3
"""Draws disk-low.md's pictures and holds its words, numbers and rules. Standard library only.

    python3 docs/ux/disk_low.py       writes docs/ux/disk-low/: 1x/, 2x/, hdmi/ and contact-sheet-2x.png
    python3 docs/ux/disk_low_test.py  the checks
    python3 docs/ux/disk_low_reference.py  the same pictures as numbers, for the C++ tests
"""
import sys
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
OUT = HERE / "disk-low"
sys.path.insert(0, str(HERE))
import master_record as rec  # noqa: E402
import push_device_page as device  # noqa: E402

push, hdmi = rec.push, rec.hdmi
BLACK, WHITE, TEXT, DIM, AMBER, RED = rec.BLACK, rec.WHITE, rec.TEXT, rec.DIM, rec.AMBER, rec.RED
RATE, TAG_W = rec.RATE, rec.TAG_W

BYTES_PER_SECOND = 44100 * 6
RESERVE = 32_000_000      # never recorded into
LOW, ROOM_AGAIN = 600, 720  # seconds left
FULL, LAST = 10, 60


def left_seconds(free_bytes):
    return max(0, free_bytes - RESERVE) // BYTES_PER_SECOND


def level(was, left):
    """room, low or full. Low ends only at 12 minutes."""
    if left < FULL:
        return "full"
    if left <= LOW or (was != "room" and left < ROOM_AGAIN):
        return "low"
    return "room"


def clock(seconds):
    return rec.elapsed(seconds * RATE)


def amount(seconds):
    return f"{seconds // 60} MIN" if seconds >= 60 else f"{seconds} S"


def saved(seconds):
    """The second tag after a take that filled the disk: 11 characters at most."""
    return f"SAVED {clock(seconds)}" if seconds < 3600 else f"SAVED {seconds // 3600}H{seconds // 60 % 60:02}"


def start_banner(left):
    return f"WAV STARTED. DISK LOW: {amount(left)} LEFT"


REFUSED = "DISK FULL: DELETE OLD WAV TAKES ON A COMPUTER"


def idle_line(left):
    return f"DISK LOW: {amount(left)} OF WAV" if left >= FULL else "DISK FULL: NO WAV"


# --- The Push's tag: x 0-151, y 0-19 ---


def filled(s, text, color):
    s.fill(0, 0, TAG_W, 20, color)
    s.text(8, 3, text, 2, BLACK)


def left_tag(s, left, edge, warn):
    s.fill(0, 0, TAG_W, 20, AMBER if warn else BLACK)
    if not warn:
        for x, y, w, h in ((0, 0, TAG_W, 2), (0, 18, TAG_W, 2), (0, 0, 2, 20), (TAG_W - 2, 0, 2, 20)):
            s.fill(x, y, w, h, edge)
    s.text(8, 3, "LEFT", 2, BLACK if warn else AMBER)
    s.text(62, 3, clock(left), 2, BLACK if warn else WHITE)


def tag(s, kind, left=0, taken=0, gap=False):
    if kind == "word":
        filled(s, "DISK LOW" if left >= FULL else "DISK FULL", AMBER)
    elif kind == "setup":
        if left < FULL:
            filled(s, "DISK FULL", AMBER)
        else:
            left_tag(s, left, DIM, False)
    elif kind == "recording":
        left_tag(s, left, RED, gap or left < LAST)
    elif kind == "full":
        filled(s, "DISK FULL", RED)
    elif kind == "saved":
        filled(s, saved(taken), RED)


def on(view, kind=None, banner=None, **state):
    if view == "mix":
        s = push.case()
    elif view == "device":
        s = device_page()
    else:
        s = push.Screen()
        rec.oled_stand_in(s)
    if kind == "wav":
        s.fill(0, 0, TAG_W, 20, BLACK)
        rec.push_tag(s, "recording", state["taken"] * RATE, False)
    elif kind:
        tag(s, kind, **state)
    if banner:
        push.popup(s, banner)
    return s


def device_page():
    return next(iter(device.cases().values()))


# --- The HDMI header's block ---


def hdmi_idle(left, word):
    s = hdmi.case(8)
    s.fill(16, 70, 588, 40, AMBER if word else BLACK)
    s.text(24, 76, idle_line(left), 4, BLACK if word else AMBER, AMBER if word else BLACK)
    return s


def hdmi_frozen(s):
    s.fill(16, 110, 341, 45, WHITE)
    s.text(24, 115, "HAZE FROZEN", 5, BLACK, WHITE)


def hdmi_take(kind, left=0, taken=0, gap=False, frozen=False):
    s = hdmi.case(8)
    s.fill(16, 62, 596, 97, BLACK)
    warn = gap or left < LAST
    high = 46 if frozen else 50
    under, color = f"WAV {clock(taken)}", TEXT
    if kind == "word":
        s.fill(16, 64, 588, high, AMBER)
        s.text(24, 67, "DISK LOW", 6, BLACK, AMBER)
    elif kind == "recording":
        ground = AMBER if warn else BLACK
        if warn:
            s.fill(16, 64, 588, high, AMBER)
        s.text(24, 67, "LEFT", 6, BLACK if warn else AMBER, ground)
        s.text(198, 67, clock(left), 6, BLACK if warn else WHITE, ground)
        if gap:
            s.text(468, 67, "GAP", 6, BLACK, AMBER)
    else:
        s.fill(16, 64, 588, high, RED)
        s.text(24, 67, "WAV DISK FULL", 6, BLACK, RED)
        under = f"WAV SAVED {clock(taken)}" if kind == "full" else "NO WAV STARTED"
    if kind in ("word", "recording"):
        s.fill(0, 160, hdmi.W, 2, AMBER if gap else RED)
    if frozen:
        hdmi_frozen(s)
    else:
        s.text(24, 122, under, 4, color)
    return s


def push_cases():
    return {
        "01-idle-word-oled": on("oled", "word", left=590),
        "02-idle-word-mix": on("mix", "word", left=590),
        "03-idle-after-mix": on("mix"),
        "04-setup-held-low": on("mix", "setup", left=552),
        "05-setup-held-full": on("mix", "setup", left=0),
        "06-start-when-low": on("mix", "recording", left=492, banner=start_banner(492)),
        "07-low-during-word": on("mix", "word", left=600),
        "08-low-during": on("mix", "recording", left=581),
        "09-low-during-oled": on("oled", "recording", left=581),
        "10-low-during-device": on("device", "recording", left=581),
        "11-last-minute": on("mix", "recording", left=42),
        "12-low-with-gap": on("mix", "recording", left=252, gap=True),
        "13-full-during": on("mix", "full"),
        "14-full-during-saved": on("mix", "saved", taken=1354),
        "15-full-saved-over-an-hour": on("mix", "saved", taken=16200),
        "16-full-before": on("mix", "full", banner=REFUSED),
        "17-room-again": on("mix", "wav", taken=1354),
    }


def hdmi_cases():
    return {
        "01-idle-word": hdmi_idle(599, True),
        "02-idle-after": hdmi_idle(552, False),
        "03-idle-full": hdmi_idle(0, False),
        "04-low-during-word": hdmi_take("word", 600, 754),
        "05-low-during": hdmi_take("recording", 581, 773),
        "06-last-minute": hdmi_take("recording", 42, 1312),
        "07-low-with-gap": hdmi_take("recording", 252, 1102, gap=True),
        "08-low-haze-frozen": hdmi_take("recording", 581, 773, frozen=True),
        "09-full-during": hdmi_take("full", 0, 1354),
        "10-full-before": hdmi_take("refused"),
        "11-room-again": rec.hdmi_screen("recording", 1354 * RATE),
    }


if __name__ == "__main__":
    pushes = push_cases()
    for name, s in pushes.items():
        push.png(OUT / "1x" / f"{name}.png", push.W, push.H, push.rows_of(s))
        push.png(OUT / "2x" / f"{name}.png", 2 * push.W, 2 * push.H, push.rows_of(s, 2))
    push.contact_sheet(pushes, OUT)
    heads = {}
    for name, s in hdmi_cases().items():
        push.png(OUT / "hdmi" / f"{name}.png", hdmi.W, hdmi.H, hdmi.palette_rows(s))
        heads[name] = s
    # The header's left part of every HDMI state under one another, at real size
    rows = []
    for s in heads.values():
        for y in range(170):
            rows.append(b"".join(bytes(push.rgb(c)) for c in s.px[y * hdmi.W:y * hdmi.W + 960]))
        rows += [bytes((70, 70, 70)) * 960] * 12
    push.png(OUT / "hdmi-headers.png", 960, len(rows), rows)
