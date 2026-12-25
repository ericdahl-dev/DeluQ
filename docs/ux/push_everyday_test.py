#!/usr/bin/env python3
"""Checks push_everyday.py against the rules in push-everyday.md."""
import re
import unittest
from pathlib import Path

import push_everyday as day
import push_mix_page as mix


def lit(s, x, y, w, h):
    return any(s.px[row * mix.W + column] != mix.BLACK for row in range(y, y + h) for column in range(x, x + w))


class Everyday(unittest.TestCase):
    def test_every_character_has_a_glyph(self):
        source = Path(day.__file__).read_text()
        for words in re.findall(r'"([A-Z][A-Z0-9 +:,.\']+)"', source):
            for char in words.replace(" ", ""):
                self.assertIn(char, mix.FONT, words)

    def test_the_oled_picture_shows_whole_between_the_panels_and_over_the_keys(self):
        self.assertEqual((day.OLED_W, day.OLED_H), (128 * 3, 44 * 3))
        self.assertLess(day.LEFT + day.PANEL_W, day.OLED_X)
        self.assertGreater(day.RIGHT - 4, day.OLED_X + day.OLED_W)
        self.assertLess(day.OLED_Y + day.OLED_H, 140)
        for name in ("song-view", "volume-turned", "shift-stop-all", "mute-held", "pad-held", "shift-preset",
                     "browser-not-saved", "mute-held-clip-off", "note-pads-held", "shift-parameter"):
            s = day.cases()[name]
            self.assertFalse(lit(s, day.LEFT + day.PANEL_W, 0, day.OLED_X - day.LEFT - day.PANEL_W, 140), name)
            self.assertFalse(lit(s, day.OLED_X + day.OLED_W, 0, day.RIGHT - 4 - day.OLED_X - day.OLED_W, 140), name)

    def test_the_wav_tags_place_stays_free(self):
        for name in ("song-view", "mute-held"):
            self.assertFalse(lit(day.cases()[name], 0, 0, 152, 20))

    def test_a_key_is_filled_only_while_its_button_is_bright(self):
        s = day.cases()["clip-view"]
        for i, name in enumerate(day.KEYS):
            self.assertEqual(s.px[141 * mix.W + i * 120 + 4] == mix.WHITE, name == "SYNTH", name)

    def test_names_fit_their_keys(self):
        for name in day.KEYS:
            self.assertLessEqual(mix.width(name, 2), 112)
        for words, _ in day.CHOICES:
            self.assertLessEqual(mix.width(words, 2), 232)

    def test_every_word_of_the_masters_boxes_fits(self):
        self.assertLessEqual(mix.width("SONG 50", 2), day.BOX_W - 4)
        for act in ("SECTION 24", "STOP ALL", "9999 LOOPS", "PRESET", "CHANNEL", "PARAMETER", "MODE"):
            self.assertLessEqual(mix.width("MASTER: " + act, 2), day.SHIFT_W - 4, act)
            self.assertLessEqual(mix.width(act, 3), day.PANEL_W, act)

    def test_the_boxes_change_nothing_else_on_the_page(self):
        plain = mix.case()
        for name, left in (("mix-volume", 840), ("mix-shift-section", 720), ("mix-shift-stop-all-touched", 720)):
            boxed = day.cases()[name]
            for y in range(mix.H):
                end = left if y < 20 else mix.W
                self.assertEqual(plain.px[y * mix.W:y * mix.W + end], boxed.px[y * mix.W:y * mix.W + end], name)

    def test_stop_all_is_filled_only_once_master_is_touched(self):
        for name, x, y in (("shift-stop-all", day.RIGHT - 2, 48), ("mix-shift-stop-all", day.SHIFT_X + 2, 2)):
            self.assertEqual(day.cases()[name].px[y * mix.W + x], mix.BLACK)
            self.assertEqual(day.cases()[name + "-touched"].px[y * mix.W + x], mix.RED)

    def test_what_letting_go_does(self):
        on, off, soloed = dict(name="303 E"), dict(name="303 E", off=True), dict(name="303 E", off=True, solo=True)
        for t, held, late, line in ((on, "MUTE", False, "TAP: 303 E"), (off, "MUTE", False, "TAP: STARTS NOW"),
                                    (off, "SOLO", False, "TAP: 303 E"), (soloed, "MUTE", False, "TAP: 303 E"),
                                    (off, "MUTE", True, "LET GO: NOTHING")):
            self.assertEqual(day.tap_line(t, held, late), line)

    def test_a_press_by_habit_saves_or_after_a_failed_save_cancels(self):
        for name, chosen in (("load-question", 0), ("load-save-failed", 2)):
            s = day.cases()[name]
            for i, (_, column) in enumerate(day.CHOICES):
                self.assertEqual(s.px[141 * mix.W + column * 120 + 4] == mix.WHITE, i == chosen, name)

    def test_nothing_of_a_real_frame_is_cut(self):
        for name, whole in (("horizontal-menu", False), ("context-menu", False), ("popup-4-lines", True)):
            frame = day.frame_of(name)
            self.assertEqual(day.needs_all_rows(frame), whole, name)
            s = mix.Screen()
            day.oled(s, name)
            self.assertEqual(sum(c == mix.WHITE for c in s.px), 9 * sum(map(sum, frame)), name)
        self.assertTrue(any(day.frame_of("context-menu")[4]), "the border on row 4")

    def test_the_volume_bars_ends(self):
        for position in (0, 64, 128):
            s = mix.Screen()
            day.volume_bar(s, 740, 74, 200, position)
            white = [x for x in range(960) if s.px[88 * mix.W + x] == mix.WHITE]
            self.assertEqual(len(white), 3)
            self.assertTrue(740 <= white[0] and white[-1] <= 939)


if __name__ == "__main__":
    unittest.main()
