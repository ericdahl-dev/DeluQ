#!/usr/bin/env python3
"""Checks hdmi_mix_page.py against the rules in hdmi-mix-page.md."""
import unittest

import hdmi_mix_page as hdmi
import push_mix_page as push

CASES = hdmi.cases()


class HdmiMixPage(unittest.TestCase):
    def test_every_case_draws_inside_its_places(self):
        # Screen asserts on every fill and string: on the screen, and inside its strip while a strip draws.
        self.assertEqual(len(CASES), 18)

    def test_no_text_is_smaller_than_the_minimum(self):
        for name, screen in CASES.items():
            for x, y, text, scale, color, on in screen.texts:
                self.assertGreaterEqual(scale, hdmi.MIN_SCALE, (name, text))

    def test_every_glyph_used_exists(self):
        for name, screen in CASES.items():
            for x, y, text, scale, color, on in screen.texts:
                for char in text.replace(" ", ""):
                    self.assertIn(char, hdmi.FONT, (name, text))

    def test_text_reads_on_what_it_is_drawn_on(self):
        for name, screen in CASES.items():
            for x, y, text, scale, color, on in screen.texts:
                if color != hdmi.MAGENTA:
                    self.assertGreaterEqual(push.contrast(color, on), 4.5, (name, text, hex(color), hex(on)))

    def test_magenta_only_in_the_needs_data_picture(self):
        for name, screen in CASES.items():
            if name != "needs-data":
                self.assertNotIn(hdmi.MAGENTA, screen.px, name)

    def test_plans(self):
        for tracks, expected in ((1, (8, 1, "full")), (8, (8, 1, "full")), (9, (8, 2, "half")), (16, (8, 2, "half")),
                                 (17, (8, 4, "quarter")), (32, (8, 4, "quarter")), (33, (16, 4, "mini")),
                                 (64, (16, 4, "mini")), (200, (16, 4, "mini"))):
            self.assertEqual(hdmi.plan(tracks), expected, tracks)

    def test_64_strips_fit_without_overlapping(self):
        columns, rows, _ = hdmi.plan(64)
        rects = [hdmi.strip_rect(i, columns, rows) for i in range(64)]
        for x, y, w, h in rects:
            self.assertGreaterEqual(x, hdmi.STRIP_X)
            self.assertLessEqual(x + w, hdmi.W - 24)
            self.assertGreaterEqual(y, hdmi.MIX_Y)
            self.assertLessEqual(y + h, hdmi.MIX_Y + hdmi.MIX_H)
        for i, a in enumerate(rects):
            for b in rects[i + 1:]:
                apart = a[0] + a[2] <= b[0] or b[0] + b[2] <= a[0] or a[1] + a[3] <= b[1] or b[1] + b[3] <= a[1]
                self.assertTrue(apart, (a, b))

    def test_64_tracks_draw(self):
        hdmi.case(64, select=63, track_count=70)

    def test_meter_heights(self):
        for db, pixels, height in ((None, 702, 0), (-60, 702, 0), (-48, 702, 0), (0, 702, 624), (6, 702, 702),
                                   (-12, 324, 216), (0, 162, 144), (-24, 126, 56)):
            self.assertEqual(hdmi.meter_height(db, pixels), height, (db, pixels))

    def test_load_warnings(self):
        for percent, was, alert in ((69, "quiet", "quiet"), (70, "quiet", "warn"), (66, "warn", "warn"),
                                    (64, "warn", "quiet"), (90, "warn", "alarm"), (86, "alarm", "alarm"),
                                    (84, "alarm", "warn")):
            self.assertEqual(hdmi.load_alert(percent, was), alert, (percent, was))

    def test_underrun_holds(self):
        for seconds, alert in ((None, "quiet"), (0, "alarm"), (29.9, "alarm"), (30, "past"), (59.9, "past"),
                               (60, "quiet")):
            self.assertEqual(hdmi.underrun_alert(seconds), alert, seconds)

    def test_long_names_wrap_in_full_strips_and_keep_their_number(self):
        self.assertEqual(hdmi.name_lines("RHODES MK2 STAGE", 2, 9), ["RHODES", "MK2 STAGE"])
        self.assertEqual(hdmi.name_lines("FIELD RECORDING 128", 2, 9), ["FIELD", "RECORD128"])
        self.assertEqual(hdmi.name_lines("SUB BASS", 2, 9), ["SUB BASS"])
        self.assertEqual(hdmi.name_lines("FIELD REC 128", 1, 9), ["FIELD 128"])


if __name__ == "__main__":
    unittest.main()
