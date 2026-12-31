#!/usr/bin/env python3
"""The checks of disk-low.md: the text fits, its contrast, the places, the rules."""
import unittest
import disk_low as d

BOX = 151
ALL_LEFT = range(0, 721)


class Words(unittest.TestCase):
    def test_every_tag_fits_its_box_and_is_in_the_font(self):
        tags = [(8, t) for t in ("DISK LOW", "DISK FULL", "WAV FULL")]
        tags += [(8, d.saved(t)) for t in range(0, 16300)]
        tags += [(62, d.clock(t)) for t in ALL_LEFT] + [(8, "LEFT")]
        for x, text in tags:
            self.assertLessEqual(x + d.push.width(text, 2), BOX - 2, text)
            self.assertTrue(set(text) <= set(d.rec.FONT_CHARS + " "), text)
        self.assertLess(8 + d.push.width("LEFT", 2), 62)

    def test_banners_fit(self):
        for text in [d.REFUSED] + [d.start_banner(t) for t in ALL_LEFT if t >= d.FULL]:
            self.assertLessEqual(d.push.width(text, 3), d.push.W - 12, text)
            self.assertTrue(set(text) <= set(d.rec.FONT_CHARS + " "), text)

    def test_hdmi_text_fits_left_of_the_transport(self):
        lines = [(24, 4, d.idle_line(t)) for t in ALL_LEFT]
        lines += [(24, 6, "DISK LOW"), (24, 6, "WAV DISK FULL"), (24, 4, "WAV SAVED 4:30:00"), (24, 4, "NO WAV STARTED")]
        lines += [(198, 6, d.clock(t)) for t in ALL_LEFT]
        for x, scale, text in lines:
            self.assertLessEqual(x + d.hdmi.width(text, scale), 604, text)
        self.assertLess(24 + d.hdmi.width("LEFT", 6), 198)
        self.assertLess(198 + d.hdmi.width("12:00", 6), 468)

    def test_no_trademark_or_unknown_glyph_on_hdmi(self):
        for s in d.hdmi_cases().values():
            for x, y, text, scale, color, ground in s.texts:
                self.assertGreaterEqual(d.push.contrast(color, ground), 4.5, text)
                self.assertGreaterEqual(scale, d.hdmi.MIN_SCALE, text)


class Places(unittest.TestCase):
    def test_push_tags_change_nothing_outside_their_box(self):
        for view in ("mix", "oled", "device"):
            plain = d.on(view).px
            for state in (dict(kind="word", left=590), dict(kind="setup", left=600), dict(kind="setup", left=0),
                          dict(kind="recording", left=720), dict(kind="recording", left=5), dict(kind="full"),
                          dict(kind="recording", left=300, gap=True), dict(kind="saved", taken=16200)):
                px = d.on(view, **state).px
                for i, (a, b) in enumerate(zip(px, plain)):
                    if a != b:
                        self.assertTrue(i % d.push.W < 152 and i // d.push.W < 20, (view, state))

    def test_hdmi_changes_only_the_header_block_and_its_rule(self):
        plain = d.hdmi.case(8).px
        for name, s in d.hdmi_cases().items():
            for i, (a, b) in enumerate(zip(s.px, plain)):
                if a != b:
                    x, y = i % d.hdmi.W, i // d.hdmi.W
                    self.assertTrue((16 <= x < 612 and 62 <= y < 159) or 160 <= y < 162, (name, x, y))

    def test_push_contrast(self):
        for a, b in ((d.AMBER, d.BLACK), (d.WHITE, d.BLACK), (d.RED, d.BLACK), (d.DIM, d.BLACK)):
            self.assertGreaterEqual(d.push.contrast(a, b), 4.5)


class Rules(unittest.TestCase):
    def test_ten_minutes(self):
        self.assertEqual(d.left_seconds(190_760_000), 600)
        self.assertEqual(d.left_seconds(31_000_000), 0)

    def test_an_export_that_leaves_its_200_mb_never_makes_the_disk_low(self):
        self.assertEqual(d.level("room", d.left_seconds(200_000_000)), "room")

    def test_levels(self):
        for was, left, now in (("room", 601, "room"), ("room", 600, "low"), ("low", 601, "low"), ("low", 719, "low"),
                               ("low", 720, "room"), ("low", 9, "full"), ("full", 10, "low"), ("full", 720, "room")):
            self.assertEqual(d.level(was, left), now, (was, left))


if __name__ == "__main__":
    unittest.main()
