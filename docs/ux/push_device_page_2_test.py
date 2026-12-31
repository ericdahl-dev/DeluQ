#!/usr/bin/env python3
"""Checks push_device_page_2.py against the rules in push-device-page-2.md."""
import unittest

import push_device_page_2 as two
import push_mix_page as mix

SETTINGS = [i for i in range(23) if i not in two.PAGES["MAIN"]]


class Pages(unittest.TestCase):
    def test_every_param_is_on_one_page_once(self):
        self.assertEqual(sorted(i for ids in two.PAGES.values() for i in ids if i is not None), list(range(23)))

    def test_the_tone_is_left_and_the_noise_right(self):
        shape = two.PAGES["SHAPE"]
        for ids, left in ((shape[:4], True), (shape[4:], False)):
            for id_ in ids:
                noise_only = [64] * 23
                noise_only[two.MIX], noise_only[two.VIB_DPTH] = 127, 10
                self.assertEqual(two.idle_of(id_, noise_only) == "MIX NOISE", left, two.NAMES[id_])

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
                    if ":" in unit:
                        self.assertLessEqual(12 * len(max(first, unit, key=len)), 108, c["text"])
                        self.assertLessEqual(len(c["text"]), 15, "16 bytes with the closing 0")
                        continue
                    self.assertLessEqual(mix.width(first, 3) + (4 + mix.width(unit, 2) if unit else 0), 108, c["text"])
                    continue
                s = mix.Screen()
                two.column(s, 3, c, 0)
                lit = [n % mix.W for n, color in enumerate(s.px) if color != mix.BLACK]
                self.assertTrue(360 <= min(lit) and max(lit) < 479, c["text"])
        for why in ("MIX NOISE", "MIX TONE", "NO DROP", "NO DEPTH", "NO GAIN"):
            self.assertLessEqual(mix.width(why, 2), 108)

    def test_every_character_has_a_glyph(self):
        for id_ in range(23):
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
        for p, words in ((dict(held="delete", params=set_, page="SHAPE"), "TOUCH: RESET"),
                         (dict(held="delete", params=unset, page="SHAPE"), None),
                         (dict(held="step", params=set_, page="MAIN"), "STEP"),
                         (dict(held="step", params=set_, page="SHAPE", state="recording"), "NOT PER STEP"),
                         (dict(params=set_, page="SHAPE", state="recording", off=True), "NO AUTO"),
                         (dict(params=set_, page="MAIN", state="recording"), None),
                         (dict(params=set_, page="SHAPE", whose=True, state="recording"), "ALL CLIPS"),
                         (dict(params=set_, page="MAIN", whose=True, off=True), "THIS CLIP"),
                         (dict(params=set_, page="MAIN", whose=True, held="mute"), "MUTE A TRACK"),
                         (dict(params=set_, page="MAIN", off=True), "CLIP OFF")):
            said = two.said_of(p)
            self.assertEqual(said and said[0], words, p)

    def test_a_name_ends_before_the_transport_or_an_alarm_and_a_notice_before_both(self):
        track = dict(engine="FM1-8P", drum="A VERY LONG DRUM NAME 12", page="SHAPE", params=[dict(set=True)])
        for over, end in (({}, 600), (dict(alarm=True), 512), (dict(held="mute"), 512), (dict(held="solo"), 512),
                          (dict(held="shift"), 512), (dict(held="delete"), 512), (dict(held="step"), 512),
                          (dict(whose=True), 512), (dict(state="recording"), 600), (dict(off=True), 600),
                          (dict(other_solo=True), 600), (dict(state="recording", alarm=True), 512),
                          (dict(mute=True, alarm=True), 512), (dict(other_solo=True, alarm=True), 512)):
            s = mix.Screen()
            two.identity(s, {**track, **over})
            lit = [n % mix.W for n, color in enumerate(s.px) if color != mix.BLACK]
            self.assertTrue(360 <= min(lit) and max(lit) < end, (over, max(lit)))

    def test_a_lasting_notice_keeps_the_drums_name(self):
        for over, words in ((dict(state="recording"), "NO AUTO"), (dict(mute=True), "MUTED"), (dict(off=True), "CLIP OFF"),
                            (dict(other_solo=True), "OTHER SOLO")):
            s, plain = mix.Screen(), mix.Screen()
            two.identity(s, dict(engine="DRUM", drum="KICK", page="SHAPE", params=[], **over))
            plain.text(two.KEYS_END + mix.width(words, 2) + 14, 3, "KICK", 2, mix.TEXT)
            for n, color in enumerate(plain.px):
                if color != mix.BLACK:
                    self.assertEqual(s.px[n], color, words)

    def test_after_a_save_nothing_is_set(self):
        self.assertFalse(any(c and c["set"] for c in two.params("TRIM", "KICK", {two.FINE: 80}, saved=True)))
        self.assertEqual(two.params("TRIM", "KICK", {two.FINE: 80}, saved=True)[0]["text"], "+12 CT")

    def test_the_filters_type_says_its_two_parts(self):
        for pot, text in ((0, "LOW"), (32, "LOW:50 BAND:50"), (64, "BAND"), (102, "BAND:39 HIGH:61"), (127, "HIGH")):
            self.assertEqual(two.text_of(two.FLT_TYPE, pot), text)

    def test_the_drums_own_key_resets_all_of_it_only_with_delete_held_and_something_changed(self):
        white = lambda s: s.px[141 * mix.W + 4] == mix.WHITE
        self.assertTrue(white(two.case("MAIN", "KICK", {two.CLAP: 2}, held="delete")), "changed on another page")
        self.assertFalse(white(two.case("MAIN", "KICK", held="delete")))
        self.assertFalse(white(two.case("MAIN", "KICK", {two.CLAP: 2})))

    def test_the_drum_keys_have_one_filled_or_none(self):
        for first, filled in ((0, [0]), (8, [])):
            s = mix.Screen()
            two.drum_keys(s, first, 0, 0)
            self.assertEqual([i for i in range(8) if s.px[141 * mix.W + i * 120 + 4] != mix.BLACK], filled)

    def test_a_key_shows_the_mark_only_when_its_page_has_a_change(self):
        for turned, marked in (({}, []), ({two.DROP: 90}, [0]), ({two.CLAP: 2, two.LEVEL: 3}, [1, 2])):
            s = two.case("MAIN", "KICK", turned)
            ground = [mix.WHITE, mix.BLACK, mix.BLACK]
            self.assertEqual([i for i in range(3) if s.px[8 * mix.W + i * 120 + 106] != ground[i]], marked)


if __name__ == "__main__":
    unittest.main()
