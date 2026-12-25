#!/usr/bin/env python3
"""Checks push_device_page.py against the engines' own tests and the worked examples in push-device-page.md."""
import re
import unittest

import push_device_page as device
import push_mix_page as mix

HUE = 128


def drawn(c, i=0, **how):
    screen = mix.Screen()
    device.control(screen, i, c, HUE, **how)
    return lambda x, y: screen.px[y * mix.W + x], screen


def a_control(position, preset=0, set_=False, **over):
    return dict(dict(name="CUTOFF", bipolar=False, choices=0, position=position, preset=preset, set=set_,
                     automated=False, text="442 Hz", idle=False), **over)


class Values(unittest.TestCase):
    """The texts deluge/tests/unit/parameters/hosted_controls_tests.cpp expects of the engines themselves."""

    def test_fm18p(self):
        quarter, half, three = 1 << 30, 1 << 31, 3 << 30
        for i, x, text in ((0, 0, "8 Hz"), (0, half, "523 Hz"), (0, three, "4.18 kHz"), (0, device.TOP, "OPEN"),
                           (1, half, "50 %"), (2, 0, "-100 %"), (2, half, "0 %"), (2, three, "+50 %"),
                           (3, 0, "0 ms"), (3, half, "704 ms"), (3, three, "5.02 s"), (3, device.TOP, "40.0 s"),
                           (4, half, "502 ms"), (5, device.TOP, "32.0 s"), (6, 0, "1:100 2:0"),
                           (6, device.TOP, "1:0 2:100"), (7, 0, "OFF"), (7, quarter, "I"), (7, half, "II"),
                           (7, device.TOP, "FAST")):
            self.assertEqual(device.fm18p_text(i, x), text, (i, x))
        self.assertEqual(device.fm18p_text(3, half, gate=True), "GATE")
        self.assertEqual(device.fm18p_text(6, half, loud=0), "--")

    def test_303(self):
        for i, x, text in ((0, 0, "314 Hz"), (0, device.TOP, "2.39 kHz"), (1, 0, "0 %"), (2, device.TOP, "100 %"),
                           (3, 0, "200 ms"), (3, device.TOP, "2.00 s"), (5, 0, "OFF"), (5, device.TOP, "100 %"),
                           (6, 0, "2 ms"), (6, device.TOP, "360 ms"), (7, 0, "SAW"), (7, device.TOP, "SQUARE")):
            self.assertEqual(device.bass303_text(i, x), text, (i, x))

    def test_names_are_the_engines(self):
        fm18p = (device.DELUGE / "hosted/fm18p_hosted.cpp").read_text()
        for name, bipolar, _ in device.FM18P:
            self.assertIn(f'{{"{name}", {str(bipolar).lower()}, ', fm18p)
        bass = (device.DELUGE / "hosted/bass303/open303_hosted.cpp").read_text()
        names = re.search(r"kControlNames\[Engine::kControls\] = \{([^}]*)\}", bass).group(1)
        self.assertEqual(re.findall(r'"([^"]+)"', names), [name for name, _, _ in device.BASS303])

    def test_the_presets_values(self):
        shown = [c["text"] for c in device.fm18p(device.SOUNDTRACK)]
        self.assertEqual(shown, ["442 Hz", "0 %", "+42 %", "2.10 s", "8.41 s", "1.16 s", "1:86 2:86", "I"])
        self.assertEqual([c["text"] for c in device.fm18p(device.ORGAN)][3:6], ["GATE"] * 3)


class Column(unittest.TestCase):
    def test_bar_places(self):
        for position, x in ((0, 0), (device.HALF, 50), (device.TOP, 99)):
            self.assertEqual(device.bar_x(position), x)

    def test_every_value_and_name_stays_in_its_column_whatever_the_position(self):
        engines = ((device.FM18P, device.fm18p_text), (device.BASS303, device.bass303_text))
        for info, text in engines:
            for i, (name, bipolar, choices) in enumerate(info):
                for step in (0, 1, 13, 40, 64, 65, 90, 101, 116, 127, 128):
                    x = device.knob(step)
                    c = a_control(x, preset=device.TOP, set_=True, name=name, bipolar=bipolar, choices=choices,
                                  automated=True, text=text(i, x))
                    _, screen = drawn(c, 3, touched=step % 2 == 0)
                    lit = {n % mix.W for n, color in enumerate(screen.px) if color != mix.BLACK}
                    self.assertTrue(360 <= min(lit) and max(lit) < 479, (name, step, min(lit), max(lit)))

    def test_a_control_never_set_is_an_outline_and_a_set_one_is_solid(self):
        color = mix.track_color(HUE)
        for set_, inside in ((False, mix.BLACK), (True, color)):
            at, _ = drawn(a_control(device.HALF, preset=device.HALF, set_=set_))
            self.assertEqual(at(30, 90), color)
            self.assertEqual(at(30, 100), inside)

    def test_the_presets_mark_shows_only_once_set_even_where_the_bar_has_no_width(self):
        for position in (0, device.HALF, device.TOP):
            for set_, ink in ((False, mix.BLACK), (True, mix.TEXT)):
                at, _ = drawn(a_control(position, preset=position, set_=set_))
                tip = 10 + device.bar_x(position)
                self.assertEqual(at(tip, 87), ink, (position, set_))
                self.assertEqual(at(tip, 100), mix.WHITE, "the pointer")

    def test_a_bipolar_bar_goes_from_the_center(self):
        color = mix.track_color(HUE)
        for position, filled, empty in ((1 << 30, 50, 80), (3 << 30, 75, 40)):
            at, _ = drawn(a_control(position, set_=True, bipolar=True))
            self.assertEqual(at(filled, 100), color)
            self.assertEqual(at(empty, 100), mix.TROUGH)

    def test_the_pointer_stands_in_a_black_gap_inside_the_bar(self):
        at, _ = drawn(a_control(device.HALF, set_=True))
        for y in (90, 109):
            self.assertEqual([at(x, y) for x in range(56, 65)], [mix.track_color(HUE)] + [mix.BLACK] * 2
                             + [mix.WHITE] * 3 + [mix.BLACK] * 2 + [mix.TROUGH])
        for position, outside in ((0, 8), (device.TOP, 111)):
            at, _ = drawn(a_control(position, set_=True))
            self.assertEqual(at(outside, 95), mix.BLACK)

    def test_a_short_outline_is_not_drawn_but_a_short_solid_is(self):
        color = mix.track_color(HUE)
        for bipolar, start in ((False, 0), (True, 50)):
            for length in (9, 10):
                position = next(p for p in range(0, device.TOP, 1 << 20) if device.bar_x(p) == start + length)
                for set_ in (False, True):
                    at, _ = drawn(a_control(position, set_=set_, bipolar=bipolar))
                    self.assertEqual(at(10 + start + 3, 90) == color, set_ or length == 10, (bipolar, length, set_))

    def test_choices_are_steps_and_the_chosen_one_is_underlined(self):
        for n, cell in ((4, 22), (2, 48)):
            for chosen in range(n):
                at, _ = drawn(a_control(device.choice_position(chosen, n), choices=n))
                for i in range(n):
                    self.assertEqual(at(10 + i * (cell + 4) + 5, 113), mix.WHITE if i == chosen else mix.BLACK)

    def test_auto_is_a_word_and_only_when_automated(self):
        for automated, ink in ((False, mix.BLACK), (True, mix.track_color(HUE))):
            at, _ = drawn(a_control(0, automated=automated))
            self.assertEqual([at(6, 115), at(6, 116), at(6, 133), at(6, 134)], [mix.BLACK, ink, ink, mix.BLACK])

    def test_an_overridden_auto_is_an_outline(self):
        color = mix.track_color(HUE)
        for overridden in (False, True):
            at, _ = drawn(a_control(0, automated=True, overridden=overridden))
            self.assertEqual((at(6, 116), at(59, 133)), (color, color))
            self.assertEqual(at(8, 119), mix.BLACK if overridden else color)

    def test_a_control_that_does_nothing_is_dim_and_has_no_bar(self):
        for text in ("GATE", "--"):
            _, screen = drawn(a_control(device.HALF, text=text, idle=True, automated=True))
            self.assertEqual({c for c in screen.px}, {mix.BLACK, mix.DIM})

    def test_the_dock_covers_columns_4_and_5_and_no_other_bar_or_value(self):
        plain = device.case("FM1-8P", 2, controls=device.fm18p(device.SOUNDTRACK))
        docked = device.case("FM1-8P", 2, controls=device.fm18p(device.SOUNDTRACK), dock=True)
        for y in range(48, 140):
            for x in list(range(0, 351)) + list(range(609, 960)):
                self.assertEqual(plain.px[y * mix.W + x], docked.px[y * mix.W + x])
            for x in list(range(351, 360)) + list(range(600, 609)):
                self.assertEqual(plain.px[y * mix.W + x], mix.BLACK, "nothing of columns 3 and 6 under it")


class Page(unittest.TestCase):
    def test_no_values_beside_a_popup(self):
        for how in (dict(controls=device.fm18p(device.SOUNDTRACK, device.TURNED)),
                    dict(gold=(("LPF FREQUENCY", 80), ("PAN", 0, True)))):
            s = device.case("FM1-8P", 2, popup="SONG SAVED", **how)
            self.assertEqual(set(s.px[72 * mix.W:83 * mix.W]), {mix.BLACK})

    def test_a_gold_knobs_telling_word_is_in_the_header(self):
        s, plain = mix.Screen(), mix.Screen()
        device.gold_knob(s, 0, "LPF FREQUENCY", 80, mix.TEXT)
        plain.text(10, 25, "FREQUENCY", 2, mix.WHITE)
        plain.text(10, 50, "LPF", 2, mix.DIM)
        self.assertEqual(s.px[:70 * mix.W], plain.px[:70 * mix.W])

    def test_the_top_strip_is_the_mix_pages_from_the_readouts_on(self):
        a = device.cases()["fm18p"]
        b = mix.case()
        for y in range(20):
            for left, right in ((346, 720), (840, 960)):  # but for the BPM, whose place is SONG's here
                self.assertEqual(a.px[y * mix.W + left:y * mix.W + right], b.px[y * mix.W + left:y * mix.W + right])

    def test_who_gets_the_presets_place(self):
        set_, unset = dict(controls=[a_control(0, set_=True)]), dict(controls=[a_control(0)])
        for p, track, any_solo, words in (
                (dict(held="delete", **set_), dict(mute=True), True, device.RESET),
                (dict(held="delete", **unset), dict(), False, None),
                (dict(held="delete", **unset), dict(off=True), False, "CLIP OFF"),
                (dict(held="mute"), dict(mute=True), True, "MUTE"), (dict(held="solo"), dict(), False, "SOLO"),
                (dict(held="step"), dict(off=True), False, "STEP"), ({}, dict(mute=True), True, "MUTED"),
                ({}, dict(off=True), True, "CLIP OFF"), ({}, dict(), True, "OTHER SOLO"),
                ({}, dict(solo=True, mute=True), True, None), ({}, dict(), False, None)):
            said = device.notice(p, track, any_solo)
            self.assertEqual(said and said[0], words, (p, track, any_solo))

    def test_every_notice_stays_clear_of_the_readouts(self):
        track = dict(number=128, name="A VERY LONG DRUM NAME", hue=0)
        for p in (dict(held="delete", controls=[a_control(0, set_=True)]), dict(held="step"), dict(held="mute"), {}):
            for drum in (None, "A VERY LONG DRUM NAME"):
                s = mix.Screen()
                device.identity(s, dict(engine="FM1-8P", drum=drum, **p), track, True)
                self.assertTrue(all(s.px[y * mix.W + x] == mix.BLACK for y in range(20) for x in range(344, 960)))
                if drum:
                    self.assertTrue(all(s.px[y * mix.W + x] == mix.BLACK for y in range(20) for x in range(265, 270))
                                    or p.get("held") == "delete")

    def test_a_long_name_and_a_big_number_stay_clear_of_the_readouts(self):
        s = mix.Screen()
        device.identity(s, dict(engine="FM1-8P"), dict(number=128, name="A VERY LONG PRESET NAME 12"))
        self.assertTrue(all(s.px[y * mix.W + x] == mix.BLACK for y in range(20) for x in range(342, 960)))


if __name__ == "__main__":
    unittest.main()
