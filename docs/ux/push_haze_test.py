#!/usr/bin/env python3
"""Checks push_haze.py against the worked examples in push-haze.md, section 10, and its layout."""
import unittest

import push_haze as haze
import push_mix_page as mix


class Values(unittest.TestCase):
    def test_grains(self):
        self.assertEqual([round(haze.grain_ms(x)) for x in (0, .71, 1)], [32, 171, 338])
        self.assertEqual(round(haze.grain_ms(1, 12)), 128)
        self.assertEqual(round(haze.position_ms(1, 1)), 346)
        self.assertEqual(round(haze.position_ms(1, 0, -24)), 982)
        self.assertEqual(haze.position_ms(0, .5), 0)

    def test_the_longest_note_that_fits(self):
        for bpm, longest in ((126, "1/2"), (119, "1/2"), (100, "1/4."), (89, "1/4."), (60, "1/4")):
            self.assertEqual(haze.notes_that_fit(bpm)[-1], longest, bpm)

    def test_a_note_too_long_sounds_at_half_its_length(self):
        for note, bpm, heard in (("1/2", 126, "1/2"), ("1/2", 100, "1/4"), ("1/4.", 60, "1/8."), ("1/4", 58, "1/8"),
                                 ("1/16.", 20, "1/16T"), ("1/16T", 9, "1/32"), ("1/8", 7, "MAX")):
            self.assertEqual(haze.sounding(note, bpm), heard, (note, bpm))

    def test_how_far_back_a_frozen_loop_can_begin(self):
        self.assertEqual([haze.steps_back(loop, 126) for loop in ("1/8", "1/4", "1/2")], [6, 4, 0])

    def test_tone(self):
        self.assertEqual([haze.tone_text(v) for v in (0, .36, .5, 1)], ["LP 31", "LP 2.8K", "OPEN", "HP 8.0K"])

    def test_a_send_is_numbered_as_a_volume_and_never_says_0(self):
        self.assertEqual([mix.send_text(v) for v in (0, 1, 2, 31, 64, 128)], ["OFF", "1", "1", "12", "25", "50"])


class Layout(unittest.TestCase):
    def lit(self, s, x0, x1, y0, y1):
        return any(s.px[y * mix.W + x] != mix.BLACK for y in range(y0, y1) for x in range(x0, x1))

    def test_column_3_is_free_and_nothing_reaches_into_a_readout(self):
        for name, s in haze.cases().items():
            if name in ("28-later-stretch",) or not isinstance(s, mix.Screen):
                continue
            if name[:2] in ("01", "03", "05", "08", "10", "15", "31", "32", "39"):
                self.assertFalse(self.lit(s, 240, 360, 0, 20), name)
        alarmed = haze.cases()["32-no-track-sends-alarm"]
        self.assertFalse(self.lit(alarmed, 480, 512, 0, 20))

    def test_the_line_under_the_bars_has_its_row_alone(self):
        s = haze.cases()["31-delay-no-track-sends"]
        self.assertFalse(self.lit(s, 0, 160, 118, 134))


if __name__ == "__main__":
    unittest.main()
