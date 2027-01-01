#!/usr/bin/env python3
"""Tests for site/build.py's roadmap: the parser of the manual's "## Coming" list and its HTML.

They read a fixture, not docs/manual.md, so a change to the manual's list never breaks them; the
build itself fails on a Coming list it can't read. Needs markdown-it-py (site/requirements.txt):
    python3 site/build_test.py
"""

import html
import re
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

    def test_a_link_in_the_bold_lead_is_its_words_in_the_title(self):
        groups = build.parse_coming("## Coming\n\n### Sound\n\n- **[Export](#export), on the board:** its cost.\n")
        self.assertEqual(groups, [("Sound", [("Export, on the board", "its cost.")])])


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


class StripDex(unittest.TestCase):
    def test_a_dex_reference_after_a_note_goes(self):
        self.assertEqual(build.strip_dex("tried there ([Bounce](#bounce) is built; Dex liw2iywv)."),
                         "tried there ([Bounce](#bounce) is built).")

    def test_a_dex_reference_with_two_ids_after_a_note_goes(self):
        self.assertEqual(build.strip_dex("a setting (off by default; Dex jgxd6vmf, yl3gthpd)"),
                         "a setting (off by default)")


class FirstPoint(unittest.TestCase):
    """The home page has room for each item's first point; the manual, linked above the list, has all of it."""

    def test_stops_after_the_first_sentence(self):
        self.assertEqual("one is tried; another is not.", build.first_point("one is tried; another is not. More."))
        self.assertEqual("One thing.", build.first_point("One thing. Until then, another."))
        self.assertEqual("one thing.", build.first_point("one thing."))
        self.assertEqual("", build.first_point(""))

    def test_nothing_is_left_of_a_description_that_is_only_an_aside(self):
        self.assertEqual("", build.first_point("(the third build)."))

    def test_a_dot_in_a_name_ends_nothing(self):
        self.assertEqual("`.syx` and `a.b` files, 1.5 ms.", build.first_point("`.syx` and `a.b` files, 1.5 ms. More."))

    def test_drops_asides_but_keeps_links(self):
        self.assertEqual("Pans on [the page](#p), as there.",
                         build.first_point("Pans on [the page](#p), as there (the page is built: [The page](#the-page)). More."))
        self.assertEqual("a value (as it is", build.first_point("a value (as it is"))

    def test_a_shortened_one_gets_no_full_stop(self):
        out = build.roadmap_html([("Push", [("Knobs", "cutoff " * 30)])])
        self.assertIn("cutoff…</span>", out)

    def test_the_page_shows_only_that(self):
        out = build.roadmap_html([("Push", [("Knobs", "on the encoders. And more (see [here](#x)).")])])
        self.assertIn("<strong>Knobs</strong><span>On the encoders.</span>", out)
        self.assertIn('aria-label="1 item"', out)

    def test_a_long_one_ends_after_a_whole_word(self):
        got = build.first_point("cutoff, resonance, envelope amount, attack, decay, release, oscillator mix and chorus on the encoders.")
        self.assertEqual("cutoff, resonance, envelope amount, attack, decay, release…", got)

    def test_a_long_one_is_not_cut_inside_code_or_a_link(self):
        got = build.first_point("a bounce that leaves the song that plays quite alone, and `deluq-bounce with spaces` beside it.")
        self.assertEqual("a bounce that leaves the song that plays quite alone, and…", got)
        got = build.first_point("a bounce that leaves the song that plays quite alone, see [the long link text](#x) for it.")
        self.assertEqual("a bounce that leaves the song that plays quite alone, see…", got)


class RoadmapHtml(unittest.TestCase):
    def setUp(self):
        self.page = build.roadmap_html(build.parse_coming(FIXTURE))

    def test_no_dex_ids_on_the_page(self):
        for dex in ("Dex", "0vla6e1z", "iw2tgroa", "jgxd6vmf", "yl3gthpd", "h7kcfnoi", "9dfi8ggz"):
            self.assertNotIn(dex, self.page)

    def test_manual_anchor_links_go_to_the_manual_page(self):
        page = build.roadmap_html([("Push", [("Mix", "pans on [The Mix page](#the-mix-page).")])])
        self.assertIn('href="manual/#the-mix-page"', page)

    def test_group_counts_and_later_marked(self):
        self.assertIn('<span class="roadmap__count" aria-label="3 items">3</span>', self.page)
        self.assertIn("roadmap__group--later", self.page)

    def test_description_starts_with_capital(self):
        self.assertIn("<span>On the Push display.</span>", self.page)

    def test_groups_split_into_columns_in_order(self):
        cols = self.page.split('roadmap__col">')[1:]
        self.assertEqual(len(cols), 3)
        self.assertIn("Push 2", cols[0])
        self.assertIn("Sound and engine", cols[1])
        self.assertIn("Later", cols[2])

    def test_split_keeps_the_tallest_column_short(self):
        groups = lambda *n: [(str(i), [("t", "")] * c) for i, c in enumerate(n)]
        # weights 8 | 3 | 3 | 4: after the first and the third (8 | 6 | 4), more even than 8 | 3 | 7
        self.assertEqual(build.split_columns(groups(7, 2, 2, 3), 3), [1, 3])
        self.assertEqual(build.split_columns(groups(2, 2, 2, 2), 3), [1, 2])
        self.assertEqual(build.split_columns(groups(1, 1, 9), 3), [1, 2])
        self.assertEqual(build.split_columns(groups(4, 4), 3), [1])
        self.assertEqual(build.split_columns(groups(4), 3), [])

    def test_split_weighs_long_descriptions(self):
        # By count (6 | 3 | 3 | 4 lines) the split would come after the first and third groups (6 | 6 | 4), but the
        # second group's items run seven lines each, so it takes a column of its own
        item = lambda n: ("t", "x" * n)
        groups = [("a", [item(120)] * 5), ("b", [item(300)] * 2), ("c", [item(60)] * 2), ("d", [item(60)] * 3)]
        self.assertEqual(build.split_columns(groups, 3), [1, 2])

    def test_text_escaped(self):
        page = build.roadmap_html([("A & B", [("<x>", "")])])
        self.assertIn("A &amp; B", page)
        self.assertIn("&lt;x&gt;", page)


MANUAL = """# DeluQ user manual

DeluQ is the Synthstrom Deluge's firmware on an [Arduino UNO Q](https://example.org/q), played from a Push 2.

> A note for contributors.

## Contents

1. [Start-up](#start-up)

## Start-up

See [No sound](#no-sound), the [script](../scripts/manual-check.sh) and the [notes](../README.md#development).

## No sound

Check the card.
"""


class MarkdownCopy(unittest.TestCase):
    def setUp(self):
        self.md = build.manual_markdown(MANUAL)

    def test_title_kept(self):
        self.assertTrue(self.md.startswith("# DeluQ user manual\n"))

    def test_every_link_is_absolute(self):
        import re
        for href in re.findall(r"\]\(([^)]+)\)", self.md):
            self.assertRegex(href, r"^https://", href)

    def test_anchors_go_to_the_manual_page(self):
        self.assertIn(f"]({build.SITE_URL}manual/#no-sound)", self.md)

    def test_site_pages_and_repo_files(self):
        self.assertIn(f"]({build.SITE_URL}develop/#development)", self.md)
        self.assertIn(f"]({build.REPO_URL}/blob/master/scripts/manual-check.sh)", self.md)


class LlmsTxt(unittest.TestCase):
    def setUp(self):
        _, toc, _ = build.render(MANUAL, "docs/manual.md", "manual")
        self.txt = build.llms_txt(MANUAL, toc)

    def test_title_and_summary_from_the_manual(self):
        lines = self.txt.splitlines()
        self.assertEqual(lines[0], "# DeluQ")
        self.assertIn("> DeluQ is the Synthstrom Deluge's firmware on an Arduino UNO Q, played from a Push 2.", lines)

    def test_unofficial_note(self):
        self.assertIn("not affiliated with or endorsed by Synthstrom Audible", self.txt)

    def test_links_to_the_markdown_copy_and_each_section(self):
        self.assertIn(f"({build.SITE_URL}manual.md)", self.txt)
        self.assertIn(f"[Start-up]({build.SITE_URL}manual/#start-up)", self.txt)
        self.assertIn(f"[No sound]({build.SITE_URL}manual/#no-sound)", self.txt)
        self.assertNotIn("Contents", self.txt)


class Sitemap(unittest.TestCase):
    def test_every_page_listed_and_well_formed(self):
        import xml.etree.ElementTree as ET
        xml = build.sitemap_xml(["", "manual/", "develop/"])
        root = ET.fromstring(xml)
        ns = "{http://www.sitemaps.org/schemas/sitemap/0.9}"
        locs = [e.text for e in root.iter(ns + "loc")]
        self.assertEqual(locs, [build.SITE_URL, build.SITE_URL + "manual/", build.SITE_URL + "develop/"])


class Head(unittest.TestCase):
    def test_template_page_has_its_canonical(self):
        page = build.fill_template("manual", "T", "D", "", "", "docs/manual.md", "manual", "")
        self.assertIn(f'<link rel="canonical" href="{build.SITE_URL}manual/">', page)
        self.assertIn(f'<meta property="og:url" content="{build.SITE_URL}manual/">', page)
        self.assertNotIn("{{", page)

    def test_home_json_ld_parses(self):
        import json, re
        index = (build.SITE / "index.html").read_text()
        blocks = re.findall(r'<script type="application/ld\+json">(.*?)</script>', index, re.S)
        self.assertEqual(len(blocks), 1)
        data = json.loads(blocks[0])
        self.assertEqual(data["codeRepository"], build.REPO_URL)


class GoogleVerification(unittest.TestCase):
    def test_verification_file_lands_at_the_site_root(self):
        import subprocess, tempfile
        with tempfile.TemporaryDirectory() as d:
            subprocess.run([sys.executable, str(Path(__file__).parent / "build.py"), d], check=True,
                           capture_output=True)
            f = Path(d) / "googlee236977f9e6a5a2b.html"
            self.assertEqual(f.read_text(), "google-site-verification: googlee236977f9e6a5a2b.html")



class NotFoundPage(unittest.TestCase):
    """GitHub Pages serves _site/404.html for any missing path, at any depth, so its links must not be relative."""

    @classmethod
    def setUpClass(cls):
        import subprocess, tempfile
        with tempfile.TemporaryDirectory() as d:
            subprocess.run([sys.executable, str(Path(__file__).parent / "build.py"), d], check=True,
                           capture_output=True)
            cls.page = (Path(d) / "404.html").read_text()

    def test_says_no_song_as_the_hdmi_screen_does(self):
        self.assertIn("NO SONG", self.page)

    def test_links_home_and_manual_from_any_depth(self):
        self.assertIn('href="/DeluQ/"', self.page)
        self.assertIn('href="/DeluQ/manual/"', self.page)
        self.assertIn('href="/DeluQ/style.css"', self.page)
        self.assertNotIn('href="../', self.page)

    def test_keeps_the_unofficial_note(self):
        self.assertIn("DeluQ is an unofficial project.", self.page)



class PatchCount(unittest.TestCase):
    def test_counts_the_series_skipping_blanks_and_comments(self):
        self.assertEqual(build.patch_count("0001-a.patch\n# a note\n\n0002-b.patch\n"), 2)

    def test_says_small_counts_in_words(self):
        self.assertEqual(build.count_words(8), "eight")
        self.assertEqual(build.count_words(12), "12")

    def test_home_page_takes_the_count_from_the_series(self):
        import subprocess, tempfile
        n = build.patch_count((build.ROOT / "deluge/patches/series").read_text())
        with tempfile.TemporaryDirectory() as d:
            subprocess.run([sys.executable, str(Path(__file__).parent / "build.py"), d], check=True,
                           capture_output=True)
            home = (Path(d) / "index.html").read_text()
        self.assertNotIn(build.PATCH_COUNT_MARKER, home)
        self.assertIn(f"plus {build.count_words(n)} small engine patches", home)


class PrivateAddresses(unittest.TestCase):
    """The public site never shows a home-network, carrier-NAT or tailnet address (a board's, a share's)."""

    def test_finds_each_private_range(self):
        for addr in ("192.168.50.20", "10.0.0.12", "172.16.0.1", "172.31.255.2", "100.64.0.1", "100.127.9.9"):
            with self.subTest(addr=addr):
                self.assertEqual(build.private_addresses(f"ssh arduino@{addr} now"), [addr])

    def test_finds_them_inside_share_paths(self):
        text = "`smb://192.168.50.20/deluq-share` or `\\\\192.168.50.20\\deluq-share`."
        self.assertEqual(build.private_addresses(text), ["192.168.50.20", "192.168.50.20"])

    def test_leaves_public_addresses_and_version_numbers(self):
        for text in ("8.8.8.8", "172.15.0.1", "172.32.0.1", "100.63.0.1", "100.128.0.1", "macOS 10.15.7",
                     "v1.10.0.1.2", "192.169.1.1"):
            with self.subTest(text=text):
                self.assertEqual(build.private_addresses(text), [])

    def test_the_site_check_names_file_and_address(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            site = Path(d)
            (site / "manual").mkdir()
            (site / "manual" / "index.html").write_text("<p>smb://192.168.50.20/deluq-share</p>")
            (site / "llms.txt").write_text("nothing private here")
            (site / "logo.png").write_bytes(b"\x89PNG 10.0.0.1.")
            self.assertEqual(build.site_private_addresses(site), ["manual/index.html: 192.168.50.20"])


class HomeSearchText(unittest.TestCase):
    """The home page's title and description fit a search result, and name what people search for."""

    def setUp(self):
        self.home = (build.SITE / "index.html").read_text()

    def find(self, pattern):
        found = re.findall(pattern, self.home, re.S)
        self.assertEqual(len(found), 1, pattern)
        return html.unescape(found[0]).replace("\xa0", " ")

    def test_title_fits_and_names_the_hardware(self):
        title = self.find(r"<title>(.*?)</title>")
        self.assertLessEqual(len(title), 60)
        for name in ("DeluQ", "Synthstrom Deluge", "Arduino UNO Q", "Push 2"):
            self.assertIn(name, title)
        self.assertEqual(self.find(r'<meta property="og:title" content="(.*?)">'), title)

    def test_description_fits(self):
        description = self.find(r'<meta name="description" content="(.*?)">')
        self.assertLessEqual(len(description), 160)
        self.assertIn("Unofficial", description)

    def test_heading_names_the_deluge_and_the_board(self):
        heading = self.find(r"<h1[^>]*>(.*?)</h1>")
        for name in ("Synthstrom Deluge", "Arduino UNO Q"):
            self.assertIn(name, heading)


if __name__ == "__main__":
    unittest.main()
