#!/usr/bin/env python3
"""Renders the master record (WAV) mockups: docs/ux/master-record.md is the design, this is its picture.

    python3 docs/ux/master_record.py          writes docs/ux/master-record/*.png and contact-sheet-2x.png
    python3 docs/ux/master_record_test.py     checks the rules below against the design's worked examples

Standard library only. It draws on top of the Push Mix page's and the HDMI screen's own renderers (push_mix_page.py,
hdmi_mix_page.py) and only imports them: it never runs their __main__, so their pictures are left alone.
"""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import push_mix_page as push  # noqa: E402
import hdmi_mix_page as hdmi  # noqa: E402

OUT = HERE / "master-record"
RATE = 44100
FONT_CHARS = "".join(sorted(push.FONT))
BLACK, WHITE, TEXT, DIM, AMBER, RED = push.BLACK, push.WHITE, push.TEXT, push.DIM, push.AMBER, push.RED

# --- Rules (sections 3 and 6) ---


def elapsed(frames):
    """M:SS under an hour, then H:MM:SS. Whole seconds, rounded down."""
    seconds = frames // RATE
    h, m, s = seconds // 3600, seconds // 60 % 60, seconds % 60
    return f"{h}:{m:02}:{s:02}" if h else f"{m}:{s:02}"


def recording_name(when, existing=frozenset()):
    """As the engine's master_record::recordingName(): DELUQ-YYYYMMDD-HHMMSS, then -2, -3 while taken."""
    stem = base = f"DELUQ-{when:%Y%m%d-%H%M%S}"
    n = 1
    while stem in existing:
        n += 1
        stem = f"{base}-{n}"
    return stem


def messages(stem, frames):
    """Every banner the recorder shows on the Push (section 3.3), for one file and length."""
    t = elapsed(frames)
    return {
        "start": f"WAV STARTED: {stem}.WAV",
        "stop": f"WAV SAVED: {stem}.WAV {t}",
        "cant-create": "WAV FAILED: CAN'T MAKE THE FILE",
        "full": f"DISK FULL OR WRITE ERROR: WAV SAVED {t}",
        "size-cap": f"4 GB WAV LIMIT: WAV SAVED {t}",
        "gap": f"DISK TOO SLOW: WAV GAP AT {t}",
        "too-soon": "WAV JUST STARTED: PRESS AGAIN TO STOP",
    }


ERROR_TAGS = {  # why a take failed: (the Push tag, 11 characters at most; the HDMI block's line 1)
    "cant_create": ("WAV FAILED", "WAV FAILED"),
    "disk_full": ("WAV FULL", "WAV DISK FULL"),
    "size_cap": ("WAV LIMIT", "WAV 4 GB LIMIT"),
}


def error_kind(event):
    """The state machine's failing event to its ERROR_TAGS key."""
    return {"open_failed": "cant_create", "disk_full": "disk_full", "size_cap": "size_cap"}[event]


TRANSITIONS = {  # (state, event): next state (section 2)
    ("idle", "combo"): "starting",
    ("error", "combo"): "starting",
    ("starting", "opened"): "recording",
    ("starting", "open_failed"): "error",
    ("starting", "sigterm"): "stopping",
    ("recording", "combo"): "stopping",
    ("recording", "disk_full"): "stopping",
    ("recording", "size_cap"): "stopping",
    ("recording", "sigterm"): "stopping",
    ("stopping", "saved"): "idle",
    ("stopping", "saved_after_failure"): "error",
    ("error", "shown"): "idle",
}


def next_state(state, event, since_start=99.0):
    if state == "recording" and event == "combo" and since_start < 1.0:
        return state
    return TRANSITIONS.get((state, event), state)


def setup_led(state, gap, ms):
    """The Setup button's LED (CC 30), a white LED: 127 full, 16 dim, 0 off, blinked by the host's own timer."""
    if state == "recording" and gap:
        return 127 if ms % 500 < 250 else 0
    if state == "recording":
        return 127 if ms % 1000 < 500 else 16
    if state == "error":
        return 127 if ms % 250 < 125 else 0
    if state in ("starting", "stopping"):
        return 16
    return 0


# --- The Push tag (section 4) ---
TAG_W, SONG_X = 152, 160


def push_tag(s, state, frames, gap, error=None):
    if state == "idle":
        return
    if state == "error":
        s.fill(0, 0, TAG_W, 20, RED)
        s.text(8, 3, ERROR_TAGS[error or "cant_create"][0], 2, BLACK)
        return
    if state == "recording" and gap:
        s.fill(0, 0, TAG_W, 20, AMBER)
        s.text(8, 3, "GAP", 2, BLACK)
        s.text(50, 3, elapsed(frames), 2, BLACK)
        return
    edge = RED if state == "recording" else DIM
    for x, y, w, h in ((0, 0, TAG_W, 2), (0, 18, TAG_W, 2), (0, 0, 2, 20), (TAG_W - 2, 0, 2, 20)):
        s.fill(x, y, w, h, edge)
    if state == "stopping":
        s.text(8, 3, "WAV SAVING", 2, DIM)
        return
    s.text(8, 3, "WAV", 2, RED if state == "recording" else DIM)
    s.text(50, 3, elapsed(frames) if state == "recording" else "0:00", 2, WHITE if state == "recording" else DIM)


def oled_stand_in(s):
    """The Deluge's OLED at 3x (x 288-671, y 8-151): a stand-in, the mockup has no engine to draw one."""
    s.center(288, 30, 384, "SYNTH 12", 4, WHITE)
    s.center(288, 90, 384, "LEAD", 4, WHITE)


def push_screen(view, state, frames, gap, error=None, banner=None, song="NIGHT BUS"):
    if view == "mix":
        s = push.case(song=song)
        if state != "idle":
            s.fill(0, 0, 340, 20, BLACK)
            s.text(SONG_X, 3, push.shortened(song.upper(), 15).rstrip(), 2, WHITE)
    else:
        s = push.Screen()
        oled_stand_in(s)
    push_tag(s, state, frames, gap, error)
    if banner:
        push.popup(s, banner)
    return s


# --- The HDMI block (section 5) ---


def hdmi_block(s, state, frames, gap, stem, error=None, detail=None):
    if state == "idle":
        return
    s.fill(16, 62, 596, 97, BLACK)  # the mode and SELECTED lines give way (section 5)
    if state in ("recording", "starting"):
        s.fill(0, 160, hdmi.W, 2, AMBER if gap else RED if state == "recording" else hdmi.LINE)
    if state == "error":
        s.fill(16, 64, 588, 50, RED)
        s.text(24, 67, ERROR_TAGS[error][1], 6, BLACK, RED)
        s.text(24, 122, detail, 4, TEXT)
        return
    if state == "stopping":
        s.text(24, 67, "WAV SAVING", 6, DIM)
    elif gap:
        s.fill(16, 64, 588, 50, AMBER)
        s.text(24, 67, "WAV", 6, BLACK, AMBER)
        s.text(162, 67, elapsed(frames), 6, BLACK, AMBER)
        s.text(468, 67, "GAP", 6, BLACK, AMBER)
    else:
        live = state == "recording"
        s.text(24, 67, "WAV", 6, RED if live else DIM)
        s.text(162, 67, elapsed(frames) if live else "0:00", 6, WHITE if live else DIM)
    s.text(24, 122, stem[:23], 4, TEXT)


def hdmi_screen(state, frames, gap=False, stem="DELUQ-20261221-213405", error=None, detail=None, **page):
    s = hdmi.case(8, **page)
    hdmi_block(s, state, frames, gap, stem, error, detail)
    return s


# --- The cases (section 7) ---
STEM = "DELUQ-20261221-213405"


def push_cases():
    m = messages(STEM, 754 * RATE)
    return {
        "push-oled-start": push_screen("oled", "recording", 0, False, banner=m["start"]),
        "push-oled-recording": push_screen("oled", "recording", 754 * RATE, False),
        "push-oled-gap": push_screen("oled", "recording", 252 * RATE, True, banner=messages(STEM, 252 * RATE)["gap"]),
        "push-oled-saving": push_screen("oled", "stopping", 754 * RATE, False),
        "push-oled-saved": push_screen("oled", "idle", 754 * RATE, False, banner=m["stop"]),
        "push-oled-disk-full": push_screen("oled", "error", 2467 * RATE, False, error="disk_full",
                                           banner=messages(STEM, 2467 * RATE)["full"]),
        "push-oled-cant-create": push_screen("oled", "error", 0, False, error="cant_create", banner=m["cant-create"]),
        "push-mix-recording": push_screen("mix", "recording", 754 * RATE, False),
        "push-mix-long": push_screen("mix", "recording", 37954 * RATE, False, song="THE VERY LONG NAME OF A SONG 1"),
        "push-mix-gap": push_screen("mix", "recording", 252 * RATE, True),
    }


def hdmi_cases():
    return {
        "hdmi-recording": hdmi_screen("recording", 754 * RATE),
        "hdmi-long": hdmi_screen("recording", 37954 * RATE, stem="DELUQ-20261221-213405-2",
                                 song="THE VERY LONG NAME OF A SONG 1"),
        "hdmi-gap": hdmi_screen("recording", 252 * RATE, gap=True),
        "hdmi-saving": hdmi_screen("stopping", 754 * RATE),
        "hdmi-disk-full": hdmi_screen("error", 0, error="disk_full", detail="WAV SAVED 41:07"),
        "hdmi-cant-create": hdmi_screen("error", 0, error="cant_create", detail="CAN'T MAKE THE FILE"),
    }


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    pushes = push_cases()
    for name, s in pushes.items():
        push.png(OUT / f"{name}.png", push.W, push.H, push.rows_of(s))
    push.OUT = OUT
    push.contact_sheet(pushes)  # writes OUT / contact-sheet-2x.png
    for name, s in hdmi_cases().items():
        push.png(OUT / f"{name}.png", hdmi.W, hdmi.H, hdmi.palette_rows(s))
