#!/usr/bin/env python3
"""Checks master_record.py against the worked examples in master-record.md."""
import datetime
import unittest

import master_record as rec

RATE = 44100
WHEN = datetime.datetime(2026, 12, 21, 21, 34, 5)


class Elapsed(unittest.TestCase):
    def test_minutes_then_hours(self):
        for seconds, text in ((0, "0:00"), (7, "0:07"), (754, "12:34"), (3599, "59:59"), (3600, "1:00:00"),
                              (3754, "1:02:34"), (36000, "10:00:00")):
            self.assertEqual(rec.elapsed(seconds * RATE), text, seconds)

    def test_a_second_shows_only_once_it_is_whole(self):
        self.assertEqual(rec.elapsed(RATE - 1), "0:00")


class FileName(unittest.TestCase):
    """The engine's master_record::recordingName(): DELUQ-YYYYMMDD-HHMMSS, -N when taken."""

    def test_date_and_time(self):
        self.assertEqual(rec.recording_name(WHEN), "DELUQ-20261221-213405")

    def test_a_taken_name_gets_a_number(self):
        self.assertEqual(rec.recording_name(WHEN, {"DELUQ-20261221-213405"}), "DELUQ-20261221-213405-2")
        self.assertEqual(rec.recording_name(WHEN, {"DELUQ-20261221-213405", "DELUQ-20261221-213405-2"}),
                         "DELUQ-20261221-213405-3")

    def test_every_message_fits_the_push_banner_and_the_font(self):
        longest = "DELUQ-20261221-213405-9"
        for text in rec.messages(longest, 10 * 3600 * RATE).values():
            self.assertLessEqual(len(text), 52, text)
            for char in text:
                self.assertIn(char, rec.FONT_CHARS + " ", text)
        self.assertLessEqual(len(rec.messages(longest, 0)["start"]), 40)

    def test_the_banners_word_for_word(self):
        m = rec.messages("DELUQ-20261221-213405", 754 * RATE)
        self.assertEqual(m["start"], "WAV STARTED: DELUQ-20261221-213405.WAV")
        self.assertEqual(m["stop"], "WAV SAVED: DELUQ-20261221-213405.WAV 12:34")
        self.assertEqual(m["gap"], "DISK TOO SLOW: WAV GAP AT 12:34")
        self.assertEqual(m["too-soon"], "WAV JUST STARTED: PRESS AGAIN TO STOP")

    def test_no_colon_right_after_the_time(self):
        for frames in (754 * RATE, 3754 * RATE):
            t = rec.elapsed(frames)
            for text in rec.messages("DELUQ-20261221-213405", frames).values():
                self.assertNotIn(t + ":", text)


class ErrorTags(unittest.TestCase):
    def test_every_error_tag_starts_with_wav(self):
        self.assertEqual(rec.ERROR_TAGS, {"cant_create": ("WAV FAILED", "WAV FAILED"),
                                          "disk_full": ("WAV FULL", "WAV DISK FULL"),
                                          "size_cap": ("WAV LIMIT", "WAV 4 GB LIMIT")})
        for push_tag, hdmi_text in rec.ERROR_TAGS.values():
            self.assertLessEqual(len(push_tag), 11)


class States(unittest.TestCase):
    def test_a_take(self):
        steps = [("idle", "combo", "starting"), ("starting", "opened", "recording"),
                 ("recording", "combo", "stopping"), ("stopping", "saved", "idle")]
        for state, event, after in steps:
            self.assertEqual(rec.next_state(state, event, since_start=5), after, (state, event))

    def test_a_second_press_within_a_second_is_ignored(self):
        self.assertEqual(rec.next_state("recording", "combo", since_start=0.4), "recording")

    def test_presses_while_opening_or_saving_are_ignored(self):
        self.assertEqual(rec.next_state("starting", "combo"), "starting")
        self.assertEqual(rec.next_state("stopping", "combo"), "stopping")

    def test_failures(self):
        self.assertEqual(rec.next_state("starting", "open_failed"), "error")
        self.assertEqual(rec.next_state("recording", "disk_full"), "stopping")
        self.assertEqual(rec.next_state("recording", "size_cap"), "stopping")
        self.assertEqual(rec.next_state("stopping", "saved_after_failure"), "error")
        self.assertEqual(rec.next_state("error", "shown"), "idle")
        self.assertEqual(rec.next_state("error", "combo"), "starting")
        for event, kind in (("open_failed", "cant_create"), ("disk_full", "disk_full"), ("size_cap", "size_cap")):
            self.assertEqual(rec.error_kind(event), kind)

    def test_a_gap_keeps_recording(self):
        self.assertEqual(rec.next_state("recording", "dropped"), "recording")

    def test_engine_stop_saves(self):
        self.assertEqual(rec.next_state("recording", "sigterm"), "stopping")
        self.assertEqual(rec.next_state("starting", "sigterm"), "stopping")


class SetupLed(unittest.TestCase):
    def test_values(self):
        for state, gap, ms, value in (("idle", False, 0, 0), ("recording", False, 0, 127),
                                      ("recording", False, 600, 16), ("recording", True, 0, 127),
                                      ("recording", True, 300, 0), ("stopping", False, 0, 16),
                                      ("error", False, 0, 127), ("error", False, 130, 0), ("starting", False, 0, 16)):
            self.assertEqual(rec.setup_led(state, gap, ms), value, (state, gap, ms))


class PushTag(unittest.TestCase):
    def test_the_tag_stays_in_its_box_and_clear_of_the_oled(self):
        for state, gap in (("starting", False), ("recording", False), ("recording", True), ("stopping", False),
                           ("error", False)):
            s = rec.push_screen("oled", state, 36000 * RATE, gap)
            for i, c in enumerate(s.px):
                x, y = i % rec.push.W, i // rec.push.W
                if c != rec.push.BLACK and not (288 <= x < 672 and 8 <= y < 152):
                    self.assertTrue(x < rec.TAG_W and y < 20, (state, gap, x, y))

    def test_the_word_on_the_pan_key_is_clear_of_the_tag(self):
        word = range(120 + (120 - rec.push.width("PAN", 2)) // 2, 120 + (120 + rec.push.width("PAN", 2)) // 2)
        self.assertGreater(word[0], rec.TAG_W + 8)
        plain, taped = rec.push.case(), rec.push_screen("mix", "recording", 754 * RATE, False)
        for y in range(20):
            row = slice(y * rec.push.W + rec.TAG_W, (y + 1) * rec.push.W)
            self.assertEqual(taped.px[row], plain.px[row], y)


class HdmiBlock(unittest.TestCase):
    def test_text_size_contrast_and_no_magenta(self):
        for name, s in rec.hdmi_cases().items():
            self.assertNotIn(rec.hdmi.MAGENTA, s.px, name)
            for x, y, text, scale, color, on in s.texts:
                self.assertGreaterEqual(scale, rec.hdmi.MIN_SCALE, (name, text))
                self.assertGreaterEqual(rec.push.contrast(color, on), 4.5, (name, text))

    def test_block_stays_left_of_the_transport(self):
        for name, s in rec.hdmi_cases().items():
            for x, y, text, scale, color, on in s.texts:
                if y >= 62 and y < 160 and x < 600:
                    self.assertLessEqual(x + rec.hdmi.width(text, scale), 604, (name, text))


if __name__ == "__main__":
    unittest.main()
