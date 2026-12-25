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

    def test_volume_numbers_are_the_deluges_0_to_50(self):
        # View::calculateKnobPosForDisplay(): round(position / 128 x 50), halves away from zero (std::round)
        for position, text in ((0, "0"), (1, "0"), (32, "13"), (64, "25"), (96, "38"), (102, "40"), (128, "50")):
            self.assertEqual(mix.volume_text(position), text, position)

    def test_fader_mark_heights_follow_the_volume_curve(self):
        # Section 13: gain goes as the position squared, so 40 x log10(position / 102) dB, on the meter's scale.
        for position, pixels in ((0, 0), (1, 0), (6, 0), (7, 2), (16, 24), (32, 42), (48, 52), (64, 60), (96, 70),
                                 (100, 71), (101, 72), (102, 72), (104, 73), (115, 75), (126, 78), (127, 78),
                                 (128, 78)):
            self.assertEqual(mix.mark_height(position), pixels, position)

    def test_the_default_volume_points_at_the_0_tick(self):
        screen = mix.Screen()
        mix.column(screen, 0, dict(number=1, name="PAD", kind="SYNTH", hue=64, volume=102), False)
        at = lambda x, y: screen.px[y * mix.W + x]
        self.assertEqual(at(70, 63), mix.DIM, "the 0 tick")
        self.assertEqual(at(109, 63), mix.WHITE, "the tip, on the tick's row")
        self.assertEqual(at(108, 63), mix.BLACK, "a gap between the meter and the tip")
        for y, first in ((59, 113), (60, 112), (61, 111), (62, 110), (63, 109), (64, 110), (65, 111), (66, 112),
                         (67, 113)):
            self.assertEqual([at(x, y) for x in range(108, 116)],
                             [mix.BLACK] * (first - 108) + [mix.WHITE] * (114 - first) + [mix.BLACK] * 2, y)
        for y in (58, 68):
            self.assertTrue(all(at(x, y) == mix.BLACK for x in range(108, 120)), y)

    def test_fader_mark_at_the_extremes_stays_clear_of_the_color_bar_and_the_name_key(self):
        # Height 0 (positions 0 to 6) has its middle at y 134, not 135, so y 139 stays black above the name key.
        for position, middle in ((0, 134), (1, 134), (6, 134), (7, 133), (128, 57)):
            screen = mix.Screen()
            mix.column(screen, 0, dict(number=1, name="PAD", kind="SYNTH", hue=64, volume=position), False)
            lit = [y for y in range(160) if screen.px[y * mix.W + 113] == mix.WHITE and y < 140]
            self.assertEqual(lit, list(range(middle - 4, middle + 5)), position)
            self.assertEqual(screen.px[middle * mix.W + 109], mix.WHITE, position)

    def test_a_silent_fader_mark_leaves_a_black_row_above_a_selected_name_key(self):
        screen = mix.Screen()
        mix.column(screen, 0, dict(number=1, name="PAD", kind="SYNTH", hue=64, volume=0, selected=True), False)
        at = lambda x, y: screen.px[y * mix.W + x]
        self.assertEqual([at(x, 138) for x in range(109, 114)], [mix.BLACK] * 4 + [mix.WHITE], "the bottom row")
        self.assertEqual([at(x, 139) for x in range(108, 120)], [mix.BLACK] * 12, "the gap")
        self.assertNotEqual(at(113, 140), mix.BLACK, "the filled name key")

    def test_fader_mark_dims_with_its_track(self):
        for changes, ink in (({}, mix.WHITE), ({"off": True}, mix.DIM), ({"mute": True}, mix.DIM)):
            screen = mix.Screen()
            mix.column(screen, 0, dict(number=1, name="PAD", kind="SYNTH", hue=64, volume=64, **changes), False)
            self.assertEqual(screen.px[75 * mix.W + 109], ink, changes)

    def test_no_volume_draws_no_mark_and_keeps_the_type(self):
        for kind in ("MIDI", "CV"):
            screen = mix.Screen()
            mix.column(screen, 0, dict(number=6, name="MIDI 3", kind=kind, hue=128, volume=None), False)
            self.assertTrue(all(screen.px[y * mix.W + x] == mix.BLACK for y in range(44 + 4, 140)
                                for x in range(108, 120)))
            self.assertTrue(any(screen.px[y * mix.W + x] != mix.BLACK for y in range(25, 39) for x in range(46, 116)),
                            "the type still shows")

    def test_the_header_has_no_volume_bar(self):
        for position in (0, 64, 128):
            screen = mix.Screen()
            mix.column(screen, 0, dict(number=1, name="PAD", kind="SYNTH", hue=64, volume=position), False)
            self.assertTrue(all(screen.px[y * mix.W + x] == mix.BLACK for y in range(20, 44) for x in range(80, 120)),
                            position)

    def test_a_three_digit_number_and_full_volume_keep_apart(self):
        screen = mix.Screen()
        mix.column(screen, 0, dict(number=128, name="PAD", kind="SYNTH", hue=64, volume=128), False)
        self.assertTrue(all(screen.px[y * mix.W + x] == mix.BLACK for y in range(25, 39) for x in range(44, 53)))
        self.assertTrue(all(screen.px[y * mix.W + x] == mix.BLACK for y in range(25, 39) for x in range(75, 80)))

    def test_each_column_draws_only_under_its_encoder(self):
        track = dict(number=128, name="ORCHESTRAL STR", kind="SYNTH", hue=0, db=6, hold=6, over=True, solo=True,
                     mute=True, volume=128)
        screen = mix.Screen()
        mix.column(screen, 3, track, True)
        for i, color in enumerate(screen.px):
            if color != mix.BLACK:
                self.assertIn(i % mix.W, range(360, 480))


class Pans(unittest.TestCase):
    def test_the_number_is_the_deluges(self):
        for position, text in ((0, "L25"), (32, "L13"), (62, "L1"), (63, "C"), (64, "C"), (65, "C"), (96, "R13"), (128, "R25")):
            self.assertEqual(mix.pan_text(position), text, position)

    def test_the_bar_goes_from_the_center(self):
        for position, first, last in ((0, 80, 96), (32, 88, 96), (64, 96, 96), (128, 96, 112)):
            s = mix.Screen()
            mix.pan_bar(s, 0, position, mix.WHITE)
            lit = [x for x in range(120) if s.px[29 * mix.W + x] == mix.WHITE]
            self.assertEqual((lit[0], lit[-1]), (first, last), position)


if __name__ == "__main__":
    unittest.main()
