#!/usr/bin/env python3
"""Ties the HDMI screen's help page to docs/manual.md, and checks its layout (hdmi-help-page.md)."""
import unittest

import hdmi_help as help_page
import hdmi_mix_page as hdmi

MANUAL = help_page.MANUAL.read_text()


def table(view="any", title="**ANYWHERE**", rows=("| Play | Starts |",)):
    return "\n".join([f"<!-- hdmi-help: {view} -->", title, "| Control | What it does |", "|---|---|", *rows,
                      "<!-- hdmi-help: end -->"])


class HdmiHelp(unittest.TestCase):
    def test_the_screens_words_are_the_manuals(self):
        built = (help_page.SURFACE / "hdmi_help_text.inc").read_text()
        self.assertEqual(built, help_page.text_inc(help_page.pages(MANUAL)),
                         "a help table in docs/manual.md changed: run python3 docs/ux/hdmi_help.py and commit what it made")

    def test_the_pictures_checksums_are_the_manuals(self):
        built = (help_page.SURFACE / "hdmi_help_reference.inc").read_text()
        self.assertEqual(built, help_page.reference_inc(help_page.pictures()), "run python3 docs/ux/hdmi_help.py")

    def test_the_views_are_the_kiosks(self):
        header = (help_page.SURFACE / "hdmi_help.h").read_text()
        names = header.split("enum class View : uint8_t {")[1].split("}")[0]
        self.assertEqual([name.strip().lower() for name in names.split(",")], ["none", *help_page.VIEWS])

    def test_a_table_the_screen_cannot_show_is_refused(self):
        for text, why in ((table(rows=["| Play | Starts |"] * 14), "14 rows"),
                          (table(rows=["| A control with a long name | Starts |"]), "room for 22"),
                          (table(rows=["| Play | " + "x" * 40 + " |"]), "room for 39"),
                          (table(rows=["| Play |"]), "not a control"),
                          (table(rows=["| Play | é |"]), "no É"),
                          (table(title=""), "0 titles"),
                          (table(), "the views are")):
            with self.assertRaisesRegex(ValueError, why):
                help_page.pages(text)

    def test_text_is_large_apart_and_on_the_screen(self):
        # Read from two meters: the rows are 35 px tall, one size over the strips' names.
        for name, s in help_page.pictures().items():
            under_header = [t for t in s.texts if t[1] > hdmi.HEADER_H]
            for x, y, text, scale, color, on in under_header:
                self.assertGreaterEqual(scale, hdmi.MIN_SCALE, (name, text))
                self.assertLessEqual(x + hdmi.width(text, scale), hdmi.W - 24, (name, text))
                self.assertGreaterEqual(help_page.push.contrast(color, on), 4.5)
            for i, (x, y, text, scale, *_) in enumerate(under_header):
                for ox, oy, other, oscale, *_ in under_header[i + 1:]:
                    apart = (x + hdmi.width(text, scale) + 24 <= ox or ox + hdmi.width(other, oscale) + 24 <= x
                             or y + 7 * scale + 8 <= oy or oy + 7 * oscale + 8 <= y)
                    self.assertTrue(apart, (name, text, other))


if __name__ == "__main__":
    unittest.main()
