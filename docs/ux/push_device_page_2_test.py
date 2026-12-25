#!/usr/bin/env python3
"""Checks push_device_page_2.py against the rules in push-device-page-2.md."""
import unittest

import push_device_page_2 as two
import push_mix_page as mix

SETTINGS = [i for i in range(18) if i not in two.PAGES["LIVE"]]


class Pages(unittest.TestCase):
    def test_every_param_is_on_one_page_once(self):
        self.assertEqual(sorted(i for ids in two.PAGES.values() for i in ids if i is not None), list(range(18)))

    def test_the_tone_is_left_and_the_noise_right(self):
        shape = two.PAGES["SHAPE"]
        for ids, left in ((shape[:4], True), (shape[4:], False)):
            for id_ in ids:
                noise_only = [64] * 18
                noise_only[two.MIX], noise_only[two.VIB_DPTH] = 127, 10
                self.assertEqual(two.idle_of(id_, noise_only) == "ALL NOISE", left, two.NAMES[id_])

    def test_names_fit(self):
        for name in two.NAMES.values():
            self.assertLessEqual(len(name), 8)

    def test_every_value_and_reason_stays_in_its_column(self):
        for id_ in SETTINGS:
            for pot in range(two.CHOICES.get(id_, 128)):
                c = dict(name=two.NAMES[id_], bipolar=id_ in two.BIPOLAR, choices=two.CHOICES.get(id_, 0),
                         position=two.position(id_, pot), preset=two.position(id_, 0), set=True, automated=False,
                         text=two.text_of(id_, pot), idle=False)
                if pot % 9 and not c["choices"]:
                    first, _, unit = c["text"].partition(" ")
                    self.assertLessEqual(mix.width(first, 3) + (4 + mix.width(unit, 2) if unit else 0), 108, c["text"])
                    continue
                s = mix.Screen()
                two.column(s, 3, c, 0)
                lit = [n % mix.W for n, color in enumerate(s.px) if color != mix.BLACK]
                self.assertTrue(360 <= min(lit) and max(lit) < 479, c["text"])
        for why in ("ALL NOISE", "ALL TONE", "NO DROP", "NO DEPTH"):
            self.assertLessEqual(mix.width(why, 2), 108)

    def test_every_character_has_a_glyph(self):
        for id_ in range(18):
            for pot in range(two.CHOICES.get(id_, 128)):
                for char in two.text_of(id_, pot).upper().replace(" ", ""):
                    self.assertIn(char, mix.FONT, two.text_of(id_, pot))

    def test_band_and_no_fine_tuning_are_the_center(self):
        for id_, text in ((two.FLT_TYPE, "BAND"), (two.FINE, "0 CT")):
            self.assertEqual(two.position(id_, 64), two.HALF)
            self.assertEqual(two.text_of(id_, 64), text)
        self.assertEqual((two.text_of(two.FINE, 0), two.text_of(two.FINE, 127)), ("-50 CT", "+49 CT"))


class Strip(unittest.TestCase):
    def test_the_notices_order(self):
        set_, unset = [dict(set=True)], [dict(set=False), None]
        for p, words in ((dict(held="delete", params=set_, page="SHAPE"), "TOUCH TO RESET"),
                         (dict(held="delete", params=unset, page="SHAPE"), None),
                         (dict(held="step", params=set_, page="LIVE"), "STEP"),
                         (dict(held="step", params=set_, page="SHAPE", state="recording"), "NOT PER STEP"),
                         (dict(params=set_, page="SHAPE", state="recording", off=True), "NOT RECORDED"),
                         (dict(params=set_, page="LIVE", state="recording"), None),
                         (dict(params=set_, page="LIVE", off=True), "CLIP OFF")):
            said = two.said_of(p)
            self.assertEqual(said and said[0], words, p)

    def test_names_and_notices_stay_between_the_keys_and_the_transport(self):
        for over in ({}, dict(held="shift"), dict(held="delete"), dict(held="step"), dict(state="recording")):
            s = mix.Screen()
            two.identity(s, dict(engine="FM1-8P" if not over else "DRUM", drum="A VERY LONG DRUM NAME 12", page="SHAPE",
                                 params=[dict(set=True)], **over))
            lit = [n % mix.W for n, color in enumerate(s.px) if color != mix.BLACK]
            self.assertTrue(360 <= min(lit) and max(lit) < 606, over)

    def test_an_alarm_has_room(self):
        s = mix.Screen()
        two.identity(s, dict(engine="DRUM", drum="A VERY LONG DRUM NAME 12", page="LIVE", params=[], alarm=True))
        self.assertLess(max(n % mix.W for n, color in enumerate(s.px) if color != mix.BLACK), 512)

    def test_the_drum_keys_have_one_filled_or_none(self):
        for first, filled in ((0, [0]), (8, [])):
            s = mix.Screen()
            two.drum_keys(s, first, 0, 0)
            self.assertEqual([i for i in range(8) if s.px[141 * mix.W + i * 120 + 4] != mix.BLACK], filled)

    def test_a_key_shows_the_mark_only_when_its_page_has_a_change(self):
        for turned, marked in (({}, []), ({two.DROP: 90}, [0]), ({two.CLAP: 2, two.LEVEL: 3}, [1, 2])):
            s = two.case("LIVE", "KICK", turned)
            ground = [mix.WHITE, mix.BLACK, mix.BLACK]
            self.assertEqual([i for i in range(3) if s.px[8 * mix.W + i * 120 + 14] != ground[i]], marked)


if __name__ == "__main__":
    unittest.main()
