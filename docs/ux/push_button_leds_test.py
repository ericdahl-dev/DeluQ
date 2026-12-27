#!/usr/bin/env python3
"""Checks push_button_leds.py against the state table in push-button-leds.md."""
import unittest

import push_button_leds as leds

S = leds.Surface


class RestingButtonsAreDim(unittest.TestCase):
    def test_white_deluge_buttons_rest_at_16_and_light_at_127(self):
        for cc in (49, 51, 113, 50, 119, 111, 87, 58, 31, 3, 116, 56, 110):
            self.assertEqual(leds.value(cc, S()), 16, cc)
            self.assertEqual(leds.value(cc, S(lit={cc})), 127, cc)

    def test_play_and_record_dim_in_their_own_color(self):
        self.assertEqual(leds.value(85, S()), 4)    # (0, 40, 0)
        self.assertEqual(leds.value(86, S()), 16)   # (40, 0, 0): on an RGB button 16 is dark red, not gray
        self.assertEqual(leds.value(85, S(lit={85})), 126)
        self.assertEqual(leds.value(86, S(lit={86})), 127)

    def test_play_and_record_dim_gray_until_the_palette_is_set(self):
        self.assertEqual(leds.value(85, S(palette_set=False)), 123)
        self.assertEqual(leds.value(86, S(palette_set=False)), 123)

    def test_gray_rgb_buttons_use_the_stock_light_gray(self):
        for cc in (89, 20, 21, 22, 23, 24, 25, 26, 27):
            self.assertEqual(leds.value(cc, S()), 123, cc)
            self.assertEqual(leds.value(cc, S(palette_set=False)), 123, cc)
        self.assertEqual(leds.value(89, S(lit={89})), 122)
        self.assertEqual(leds.value(22, S(lit={22})), 122)

    def test_buttons_without_a_deluge_led_light_while_held(self):
        for cc, held in ((20, 122), (21, 122), (26, 122), (27, 122), (28, 127), (9, 127)):
            self.assertEqual(leds.value(cc, S()), 123 if 20 <= cc < 28 else 16, cc)
            self.assertEqual(leds.value(cc, S(held={cc})), held, cc)

    def test_unmapped_buttons_stay_off(self):
        # 35, Convert, is FREEZE: off here, since nothing is sent to HAZE (push-haze.md section 5)
        for cc in (60, 61, 29, 35, 117, 88, 90, 118, 59, 52, 53, 46, 47, 57, 55, 54, 48):
            self.assertEqual(leds.value(cc, S()), 0, cc)


class HostButtons(unittest.TestCase):
    def test_mix(self):
        self.assertEqual(leds.value(112, S()), 16)
        self.assertEqual(leds.value(112, S(mix=True)), 127)

    def test_setup_rests_dim_and_lights_while_held(self):
        self.assertEqual(leds.value(30, S()), 16)
        self.assertEqual(leds.value(30, S(held={30})), 127)

    def test_setup_shows_the_wav_take_over_a_hold(self):
        self.assertEqual(leds.value(30, S(held={30}, take="recording", ms=600)), 16)
        self.assertEqual(leds.value(30, S(take="recording", ms=100)), 127)
        self.assertEqual(leds.value(30, S(take="starting")), 127)
        self.assertEqual(leds.value(30, S(take="gap", ms=300)), 0)

    def test_arrows_and_page_are_dim_only_when_they_can_move(self):
        self.assertEqual(leds.value(44, S()), 0)
        self.assertEqual(leds.value(45, S()), 16)
        self.assertEqual(leds.value(62, S(can={62})), 16)
        self.assertEqual(leds.value(63, S()), 0)


class NoteView(unittest.TestCase):
    def test_repeat_is_note_repeat_in_note_view(self):
        self.assertEqual(leds.value(56, S(note_view=True)), 16)
        self.assertEqual(leds.value(56, S(note_view=True, repeat=True)), 127)
        self.assertEqual(leds.value(56, S(note_view=True, lit={56})), 16)  # TRIPLETS hidden in Note view

    def test_rates_on_the_scene_buttons(self):
        rates = S(note_view=True, repeat=True)
        self.assertEqual(leds.value(39, rates), 63)  # 1/16, the default rate: white
        self.assertEqual(leds.value(43, rates), 21)  # 1/4: dim gray, as note_repeat_page.cpp sends today
        self.assertEqual(leds.value(43, S(note_view=True, repeat=True, rate=0)), 63)


class SidebarKeepsTheDelugeColors(unittest.TestCase):
    def test_black_stays_black_in_song_view(self):
        self.assertEqual(leds.value(36, S()), 0)
        self.assertEqual(leds.value(102, S(sidebar={102: 33})), 33)

    def test_a_black_audition_square_is_dim_in_a_clip_view(self):
        clip = S(clip_view=True, sidebar={40: 51})
        self.assertEqual(leds.value(36, clip), 124)  # black there still auditions: stock dark gray
        self.assertEqual(leds.value(40, clip), 51)   # a lit one keeps the Deluge's color

    def test_the_mute_column_keeps_black_in_a_clip_view(self):
        self.assertEqual(leds.value(102, S(clip_view=True)), 0)

    def test_rates_win_over_the_clip_view(self):
        self.assertEqual(leds.value(36, S(clip_view=True, note_view=True, repeat=True)), 21)


if __name__ == "__main__":
    unittest.main()
