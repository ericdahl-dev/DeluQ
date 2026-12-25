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
        self.assertEqual((day.OLED_W, day.OLED_H), (128 * 3, 43 * 3))
        self.assertLess(day.LEFT + day.PANEL_W, day.OLED_X)
        self.assertGreater(day.RIGHT - 4, day.OLED_X + day.OLED_W)
        self.assertLess(day.OLED_Y + day.OLED_H, 140)
        for name in ("song-view", "volume-turned", "shift-stop-all", "mute-held", "pad-held", "shift-preset"):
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

    def test_every_word_of_the_masters_box_fits(self):
        for words in ("VOL 50", "SECTION 9", "SECT 24", "STOP ALL", "99 LOOPS", "PRESET", "CHANNEL", "PARAM", "MODE"):
            self.assertLessEqual(mix.width(words, 2), day.BOX_W - 4, words)

    def test_the_box_changes_nothing_else_on_the_page(self):
        plain, boxed = mix.case(), day.cases()["mix-volume"]
        for y in range(mix.H):
            end = 840 if y < 20 else mix.W
            self.assertEqual(plain.px[y * mix.W:y * mix.W + end], boxed.px[y * mix.W:y * mix.W + end])

    def test_the_volume_bars_ends(self):
        for position in (0, 64, 128):
            s = mix.Screen()
            day.volume_bar(s, 740, 74, 200, position)
            white = [x for x in range(960) if s.px[88 * mix.W + x] == mix.WHITE]
            self.assertEqual(len(white), 3)
            self.assertTrue(740 <= white[0] and white[-1] <= 939)


if __name__ == "__main__":
    unittest.main()
