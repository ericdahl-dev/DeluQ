#!/usr/bin/env python3
"""Tests for site/build.py's roadmap: the parser of the manual's "## Coming" list and its HTML.

They read a fixture, not docs/manual.md, so a change to the manual's list never breaks them; the
build itself fails on a Coming list it can't read. Needs markdown-it-py (site/requirements.txt):
    python3 site/build_test.py
"""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build  # noqa: E402

FIXTURE = """# Manual

## Troubleshooting

- **Not this:** a bullet in another section.

## Coming

Planned and not built yet. Nothing here works today.

### Push 2

- **Touch strip:** swipe to scroll the rows, pitch bend in Note view (Dex
  0vla6e1z).
- **Mix page, more:** volumes and pans (the page that shows meters is built: [The Mix page](#the-mix-page)).
- **Popups drawn natively** on the Push display (Dex iw2tgroa).

### Sound and engine

- **Lifting the Deluge's voice and CPU limits,** as a setting, off by default (Dex jgxd6vmf, yl3gthpd).
- **HDMI dashboard:** all tracks with levels (Dex h7kcfnoi; designed, being built).

### Later

- **Ableton Link tempo sync** (Dex 9dfi8ggz).
"""


class ParseComing(unittest.TestCase):
    def setUp(self):
        self.groups = build.parse_coming(FIXTURE)
        self.items = dict(self.groups)

    def test_groups_in_order_with_counts(self):
        self.assertEqual([(n, len(i)) for n, i in self.groups], [("Push 2", 3), ("Sound and engine", 2), ("Later", 1)])

    def test_bold_lead_is_title_without_trailing_colon_or_comma(self):
        titles = [t for _, items in self.groups for t, _ in items]
        self.assertIn("Touch strip", titles)
        self.assertIn("Mix page, more", titles)
        self.assertIn("Lifting the Deluge's voice and CPU limits", titles)

    def test_wrapped_line_joined_and_dex_stripped(self):
        self.assertEqual(self.items["Push 2"][0], ("Touch strip", "swipe to scroll the rows, pitch bend in Note view."))

    def test_title_without_punctuation_keeps_rest_as_description(self):
        self.assertEqual(self.items["Push 2"][2], ("Popups drawn natively", "on the Push display."))

    def test_two_dex_ids_stripped(self):
        self.assertEqual(self.items["Sound and engine"][0][1], "as a setting, off by default.")

    def test_dex_note_after_semicolon_kept(self):
        self.assertEqual(self.items["Sound and engine"][1][1], "all tracks with levels (designed, being built).")

    def test_title_only_item_has_empty_description(self):
        self.assertEqual(self.items["Later"], [("Ableton Link tempo sync", "")])

    def test_other_sections_ignored(self):
        titles = [t for _, items in self.groups for t, _ in items]
        self.assertNotIn("Not this", titles)

    def test_section_ends_at_next_h2(self):
        groups = build.parse_coming(FIXTURE + "\n## Appendix\n\n### Extra\n\n- **Nope:** not coming.\n")
        self.assertEqual([n for n, _ in groups], ["Push 2", "Sound and engine", "Later"])


class ParseComingErrors(unittest.TestCase):
    def test_no_section(self):
        with self.assertRaises(ValueError):
            build.parse_coming("# Manual\n\n## Start-up\n")

    def test_no_groups(self):
        with self.assertRaises(ValueError):
            build.parse_coming("## Coming\n\nIntro.\n")

    def test_item_before_any_group(self):
        with self.assertRaises(ValueError):
            build.parse_coming("## Coming\n\n- **Loose:** item.\n\n### Push 2\n\n- **A:** b.\n")

    def test_empty_group(self):
        with self.assertRaises(ValueError):
            build.parse_coming("## Coming\n\n### Push 2\n\n### Later\n\n- **A:** b.\n")

    def test_item_without_bold_lead(self):
        with self.assertRaises(ValueError):
            build.parse_coming("## Coming\n\n### Push 2\n\n- plain item.\n")


class RoadmapHtml(unittest.TestCase):
    def setUp(self):
        self.page = build.roadmap_html(build.parse_coming(FIXTURE))

    def test_no_dex_ids_on_the_page(self):
        for dex in ("Dex", "0vla6e1z", "iw2tgroa", "jgxd6vmf", "yl3gthpd", "h7kcfnoi", "9dfi8ggz"):
            self.assertNotIn(dex, self.page)

    def test_manual_anchor_links_go_to_the_manual_page(self):
        self.assertIn('href="manual/#the-mix-page"', self.page)

    def test_group_counts_and_later_marked(self):
        self.assertIn('<span class="roadmap__count" aria-label="3 items">3</span>', self.page)
        self.assertIn("roadmap__group--later", self.page)

    def test_description_starts_with_capital(self):
        self.assertIn("<span>On the Push display.</span>", self.page)

    def test_groups_split_into_two_columns_in_order(self):
        left, right = self.page.split('roadmap__col">')[1:3]
        self.assertIn("Push 2", left)
        self.assertNotIn("Later", left)
        self.assertIn("Sound and engine", right)
        self.assertIn("Later", right)

    def test_split_keeps_the_taller_column_short(self):
        groups = lambda *n: [(str(i), [("t", "")] * c) for i, c in enumerate(n)]
        self.assertEqual(build.split_columns(groups(7, 2, 2, 3)), 1)
        self.assertEqual(build.split_columns(groups(2, 2, 2, 2)), 2)
        self.assertEqual(build.split_columns(groups(1, 1, 9)), 2)
        self.assertEqual(build.split_columns(groups(4)), 1)

    def test_text_escaped(self):
        page = build.roadmap_html([("A & B", [("<x>", "")])])
        self.assertIn("A &amp; B", page)
        self.assertIn("&lt;x&gt;", page)


if __name__ == "__main__":
    unittest.main()
