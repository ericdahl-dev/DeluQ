#!/usr/bin/env python3
"""Checks push_song_compressor.py against the firmware's formulas and the rules in push-song-compressor.md."""
import unittest
from pathlib import Path

import hdmi_mix_page as hdmi
import push_mix_page as mix
import push_song_compressor as song

SOURCE = (Path(__file__).resolve().parents[2] / "deluge/src/deluge/dsp/compressor/rms_feedback.h").read_text()


class Values(unittest.TestCase):
    def test_the_formulas_are_still_the_firmwares(self):
        for line in ("attackMS = 0.5 + (std::exp(2 * float(attack) / ONE_Q31f) - 1) * 10;",
                     "releaseMS = 50 + (std::exp(2 * float(release) / ONE_Q31f) - 1) * 50;",
                     "fc_hz = (std::exp(1.5 * float(f) / ONE_Q31f) - 1) * 30;",
                     "fraction = 0.5f + (float(ratioKnobPos) / ONE_Q31f) / 2;", "ratio = 1 / (1 - fraction);",
                     "threshold = 1 - 0.8f * (float(thresholdKnobPos) / ONE_Q31f);"):
            self.assertIn(line, SOURCE)

    def test_the_ends_and_a_new_songs_values(self):
        for i, n, text in ((song.THRESH, 0, "OFF"), (song.THRESH, 1, "1"), (song.THRESH, 64, "25"),
                           (song.THRESH, 128, "50"), (song.RATIO, 0, "2.0:1"), (song.RATIO, 64, "4.0:1"),
                           (song.RATIO, 127, "256:1"), (song.ATTACK, 0, "0.5 MS"), (song.ATTACK, 5, "1.3 MS"),
                           (song.ATTACK, 128, "64.4 MS"), (song.RELEASE, 0, "50 MS"), (song.RELEASE, 5, "54 MS"),
                           (song.RELEASE, 128, "369 MS"), (song.HPF, 0, "OFF"), (song.HPF, 128, "104 HZ"),
                           (song.BLEND, 0, "0 %"), (song.BLEND, 64, "50 %"), (song.BLEND, 128, "100 %")):
            self.assertEqual(song.text_of(i, n), text, (song.NAMES[i], n))

    def test_every_value_fits_its_column_and_has_its_glyphs(self):
        for i in range(6):
            for n in range(song.MOST[i] + 1):
                first, _, unit = song.text_of(i, n).partition(" ")
                self.assertLessEqual(mix.width(first, 3) + (4 + mix.width(unit, 2) if unit else 0), 108)
                for char in first + unit:
                    self.assertIn(char, mix.FONT)

    def test_the_firmwares_reduction_in_decibels(self):
        # gainReduction = nepers x 16: 1 neper is 8.69 dB
        for byte, db in ((0, 0), (16, 8.69), (37, 20.09), (127, 68.94)):
            self.assertAlmostEqual(song.decibels(byte), db, 1)


class Off(unittest.TestCase):
    def test_off_says_so_and_why(self):
        for turned, why in (({}, "NO THRESH"), ({song.THRESH: 38}, None), ({song.THRESH: 38, song.BLEND: 0}, "NO BLEND"),
                            ({song.BLEND: 0}, "NO BLEND")):
            cells, off = song.columns(turned=turned)
            self.assertEqual(off, why)
            self.assertEqual([c["why"] for c in cells], [None] + [why] * 4 + [None])

    def test_the_two_knobs_that_switch_it_on_are_never_idle(self):
        for turned in ({}, {song.BLEND: 0}):
            cells, _ = song.columns(turned=turned)
            self.assertFalse(cells[song.THRESH]["idle"] or cells[song.BLEND]["idle"])


class Meter(unittest.TestCase):
    def lit(self, db, hold=0, **over):
        s = mix.Screen()
        song.reduction(s, db, hold, **over)
        row = 100 * mix.W + song.METER_X
        return s, sum(c == mix.AMBER for c in s.px[row:row + song.METER_W])

    def test_twenty_pixels_a_decibel_to_eight_then_five_to_twenty(self):
        for db, pixels, cuts in ((0, 0, 0), (1, 20, 0), (3, 60, 1), (8, 160, 3), (10, 170, 4), (20, 220, 6), (30, 220, 6)):
            self.assertEqual(self.lit(db)[1], pixels - cuts, db)

    def test_it_stays_in_columns_7_and_8(self):
        for how in (dict(db=30, hold=68.9, glue=True), dict(db=0, off="NO THRESH", glue=True)):
            s, _ = self.lit(how.pop("db"), how.pop("hold", 0), **how)
            on = [n % mix.W for n, c in enumerate(s.px) if c != mix.BLACK]
            self.assertTrue(720 <= min(on) and max(on) < 958)

    def test_no_value_is_cut_by_a_popup(self):
        for name in ("popup",):
            s = song.cases()[name]
            self.assertEqual(set(s.px[72 * mix.W:80 * mix.W]), {mix.BLACK})


class Strip(unittest.TestCase):
    def test_the_song_key_is_in_one_place_on_every_state(self):
        for name, ground in (("comp", mix.WHITE), ("knobs", mix.WHITE), ("clip-view", mix.WHITE),
                             ("sound-with-song-key", mix.BLACK), ("drum-with-song-key", mix.BLACK)):
            s = song.cases()[name]
            self.assertEqual(s.px[2 * mix.W + 724], ground, name)
            self.assertNotEqual(s.px[722], mix.BLACK, name)

    def test_names_and_notices_end_before_an_alarm_or_the_transport(self):
        cells, off = song.columns(turned={song.THRESH: 9})
        for over, end in (({}, 600), (dict(alarm=True), 512), (dict(held="delete", alarm=True), 512),
                          (dict(held="mute", alarm=True), 512), (dict(held="step", alarm=True), 512),
                          (dict(state="recording", alarm=True), 512)):
            s = mix.Screen()
            song.identity(s, dict(page="COMP", song="THE VERY LONG NAME OF A SONG 12", columns=cells, **over))
            on = [n % mix.W for n, c in enumerate(s.px) if c != mix.BLACK]
            self.assertTrue(240 <= min(on) and max(on) < end, over)


class Hdmi(unittest.TestCase):
    def test_the_cells_place_is_free_in_every_picture_of_the_mix(self):
        for name, s in hdmi.cases().items():
            rows = list(hdmi.palette_rows(s))
            for y in range(song.CELL_Y, song.CELL_Y + 64):
                self.assertFalse(any(rows[y][song.CELL_X * 3:(song.CELL_X + 92) * 3]), (name, y))


if __name__ == "__main__":
    unittest.main()
