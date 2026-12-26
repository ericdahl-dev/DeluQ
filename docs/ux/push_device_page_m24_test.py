#!/usr/bin/env python3
"""Checks push_device_page_m24.py, and the engine's table of models, against the rules in push-device-page-m24.md."""
import unittest

import push_device_page_m24 as m24
import push_mix_page as mix


class Table(unittest.TestCase):
    def test_the_map_has_room_for_every_model(self):
        self.assertLessEqual(len(m24.GROUPS), 8)
        for group in m24.GROUPS:
            places = [i for i, m in enumerate(m24.M) if m["group"] == group]
            self.assertLessEqual(len(places), 4)
            self.assertEqual(places, list(range(places[0], places[-1] + 1)), "a group's models stand together")
        self.assertEqual(len(m24.BY), len(m24.M), "no name twice")

    def test_every_word_fits_and_has_its_glyphs(self):
        for m in m24.M:
            for word in (m["group"], m["name"], *m["knobs"]):
                self.assertLessEqual(len(word), 8, word)
            self.assertLessEqual(130 + mix.width(m["line"], 2), 956, m["line"])
            for char in "".join((m["group"], m["name"], m["line"], *m["knobs"])).replace(" ", ""):
                self.assertIn(char, mix.FONT)

    def test_no_name_of_the_source_is_on_a_screen(self):
        words = " ".join(" ".join((m["group"], m["name"], m["line"], *m["knobs"])) for m in m24.M)
        for name in ("MUTABLE", "PLAITS", "ELEMENTS", "CLOUDS", "BRAIDS", "HARMONICS", "TIMBRE", "MORPH"):
            self.assertNotIn(name, words)
        # RINGS is what FOLD's wave does, a verb in its line; as a name it would stand in a cell
        for m in m24.M:
            self.assertNotIn("RINGS", (m["group"], m["name"], *m["knobs"]))


class Strip(unittest.TestCase):
    def test_what_undo_brings_back_ends_before_an_alarm(self):
        for name in m24.BY:
            self.assertLessEqual(246 + mix.width(m24.undo(name, True), 2), 510, name)


class Map(unittest.TestCase):
    def test_one_box_is_filled_and_the_one_before_is_outlined(self):
        s = m24.cases()["model-turned"]
        hue = m24.track_color(45)
        for name, inside, edge in (("BELL", hue, hue), ("FILTER", mix.BLACK, mix.WHITE), ("DUO", mix.BLACK, mix.BLACK)):
            group = m24.BY[name]["group"]
            x = m24.GROUPS.index(group) * 120
            y = 65 + 18 * [m["name"] for m in m24.M if m["group"] == group].index(name)
            self.assertEqual(s.px[y * mix.W + x + 4], edge, name)
            self.assertEqual(s.px[(y + 1) * mix.W + x + 110], inside, name)


if __name__ == "__main__":
    unittest.main()
