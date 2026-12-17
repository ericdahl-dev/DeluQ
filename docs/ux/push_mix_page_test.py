#!/usr/bin/env python3
"""Checks push_mix_page.py against the worked examples in push-mix-page.md."""
import unittest

import push_mix_page as mix


class MixPage(unittest.TestCase):
    def test_meter_heights_are_the_designs(self):
        for db, pixels in ((None, 0), (-60, 0), (-48, 0), (-36, 18), (-12, 54), (-6, 63), (0, 72), (6, 81), (12, 81)):
            self.assertEqual(mix.meter_height(db), pixels, db)

    def test_peak_numbers(self):
        for db, text in ((None, ""), (-60, ""), (-12.4, "-12"), (0, "0"), (0.3, "+0"), (2.6, "+3")):
            self.assertEqual(mix.peak_text(db), text, db)

    def test_a_cut_name_keeps_its_number(self):
        self.assertEqual(mix.shortened("SYNTH 12", 9), "SYNTH 12")
        self.assertEqual(mix.shortened("ORCHESTRAL STR", 9), "ORCHESTRA")
        self.assertEqual(mix.shortened("FIELD REC 128", 9), "FIELD 128")

    def test_every_track_color_reads_on_black_and_under_black_text(self):
        for hue in range(192):
            self.assertGreaterEqual(mix.contrast(mix.track_color(hue), mix.BLACK), 7, hue)

    def test_track_colors_are_the_documents(self):
        for hue, color in ((0, 0xFB0C), (32, 0xFFE0), (45, 0x47E0), (64, 0x07E0), (150, 0xAC1F)):
            self.assertEqual(hex(mix.track_color(hue)), hex(color), hue)

    def test_every_glyph_used_exists(self):
        for char in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.%-+:/":
            self.assertIn(char, mix.FONT)

    def test_solo_beats_mute_and_clip_off(self):
        for changes, bright in (({}, True), ({"mute": True}, False), ({"off": True}, False),
                                ({"mute": True, "solo": True}, True), ({"off": True, "solo": True}, True)):
            screen = mix.Screen()
            mix.column(screen, 0, dict(number=1, name="PAD", kind="SYNTH", hue=64, **changes), "solo" in changes)
            color = mix.track_color(64)
            self.assertEqual(screen.px[44 * mix.W + 4], color if bright else mix.dimmed(color), changes)

    def test_each_column_draws_only_under_its_encoder(self):
        track = dict(number=64, name="ORCHESTRAL STR", kind="SYNTH", hue=0, db=6, hold=6, over=True, solo=True, mute=True)
        screen = mix.Screen()
        mix.column(screen, 3, track, True)
        for i, color in enumerate(screen.px):
            if color != mix.BLACK:
                self.assertIn(i % mix.W, range(360, 480))


if __name__ == "__main__":
    unittest.main()
