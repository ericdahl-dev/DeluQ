#!/usr/bin/env python3
"""Checks push_export.py's pictures: glyphs, places, overlaps, contrast, and the rules of push-export-page.md."""
import re
import tempfile
import unittest
from pathlib import Path

import push_export as ex
import push_mix_page as mix
from push_export import hdmi

OLD = r"TO SPARE|POWER CUT|HALF-MADE|^ABOUT \d+ MIN$"  # words of the first draft
MAKERS = r"808|909|303|\bRHODES\b|\bMOOG\b|\bJUNO\b|\bDX7\b|\bWURL|\bHAMMOND\b"
BORROWED = ("01-way-in-song-page", "28-power-cut-banner")  # other pages under it, checked by their own tests


class Drawn(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        """Draws every case again and notes where each text went, and in which color."""
        current, cls.borrowed = [], []
        screens = {mix.Screen: mix.Screen.text, hdmi.Screen: hdmi.Screen.text}

        def noting(plain):
            def noted(s, x, y, words, scale, color, *more):
                if words:
                    current.append((x, y, mix.width(words, scale), 7 * scale, words, color))
                plain(s, x, y, words, scale, color, *more)
            return noted

        def apart(draw):
            """A page that is another design's: its texts go to cls.borrowed."""
            def drawn():
                before = len(current)
                s = draw()
                cls.borrowed += current[before:]
                del current[before:]
                return s
            return drawn
        under = ex.song_page, ex.after_power_cut
        for screen, plain in screens.items():
            screen.text = noting(plain)
        ex.song_page, ex.after_power_cut = map(apart, under)
        try:
            cls.screens = ex.cases()
            cls.all = current + cls.borrowed
            own = list(current)
            current.clear()
            ex.hdmi_cases()
            cls.hdmi = list(current)
        finally:
            for screen, plain in screens.items():
                screen.text = plain
            ex.song_page, ex.after_power_cut = under
        # one screen after another: a new one begins with its title, y 0 to 4 at 3x and centered
        pages, page = [], []
        for t in own:
            if t[1] == ex.TITLE_Y and t[3] == 21 and not t[4].endswith("%") and page:
                pages.append(page)
                page = []
            page.append(t)
        pages.append(page)
        cls.pages = pages

    def test_every_page_of_its_own_was_looked_at(self):
        self.assertEqual(len(self.pages), len(self.screens) - len(BORROWED))
        self.assertTrue(self.borrowed)

    def test_texts_stay_on_the_display_and_off_each_other(self):
        for page in self.pages:
            for i, (x, y, w, h, words, _) in enumerate(page):
                self.assertTrue(x >= 4 and x + w <= mix.W - 4 and y >= 0 and y + h <= mix.H, (page[0][4], words))
                for x2, y2, w2, h2, other, _ in page[i + 1:]:
                    apart = x + w + 8 <= x2 or x2 + w2 + 8 <= x or y + h + 3 <= y2 or y2 + h2 + 3 <= y
                    self.assertTrue(apart, (page[0][4], words, other))

    def test_every_text_fits_its_place(self):
        """Closer than the display's edge: a cell, a key's frame, the place over a key, the notice's place."""
        seen = set()
        for page in self.pages:
            for x, y, w, h, words, _ in page:
                where = (page[0][4], words)
                if y in (ex.NAME_Y, ex.VALUE_Y, ex.SUB_Y) and x in ex.CELLS and page[0][4].startswith("EXPORT "):
                    self.assertLessEqual(w, ex.CELL_W, where)
                    seen.add("cell")
                elif y in (62, 84) and x in ex.CELLS:
                    self.assertLessEqual(w, ex.CELL_W, where)
                    seen.add("step")
                elif y == ex.KEY_Y + 3 and x != 10:
                    self.assertTrue(any(k + 4 <= x and x + w <= k + ex.KEY_W - 4 for k in ex.KEYS), where)
                    seen.add("key")
                elif y == ex.SAY_Y and x != 10:
                    places = [(k, ex.KEY_W) for k in ex.KEYS] + [(ex.NOTICE_X, ex.NOTICE_W)]
                    self.assertTrue(any(k <= x and x + w <= k + room for k, room in places), where)
                    seen.add("said")
        self.assertEqual(seen, {"cell", "step", "key", "said"})
        self.assertLessEqual(len(ex.CUT_OFF_BANNER), 52)
        self.assertLessEqual(mix.width(ex.CUT_OFF_BANNER, 3), mix.W - 16)

    def test_no_old_wording_is_left(self):
        self.assertTrue(self.hdmi)
        for *_, words, _ in self.all + self.hdmi:
            self.assertIsNone(re.search(OLD, words), words)
        source = (Path(__file__).parent / "push_export.py").read_text()
        for old in ("TO SPARE", "POWER CUT", "HALF-MADE"):
            self.assertNotIn(old, source)

    def test_no_sample_or_track_has_a_makers_name(self):
        for *_, words, _ in self.all + self.hdmi:
            self.assertIsNone(re.search(MAKERS, words.upper()), words)

    def test_every_character_has_a_glyph(self):
        for *_, words, _ in self.all:
            for char in words.upper().replace(" ", ""):
                self.assertIn(char, mix.FONT, words)

    def test_contrast(self):
        for ink, ground in ((mix.WHITE, mix.BLACK), (mix.TEXT, mix.BLACK), (mix.DIM, mix.BLACK), (mix.AMBER, mix.BLACK),
                            (mix.RED, mix.BLACK), (mix.BLACK, mix.WHITE), (mix.BLACK, mix.RED), (mix.BLACK, mix.AMBER)):
            self.assertGreaterEqual(mix.contrast(ink, ground), 4.5)
        known = {mix.WHITE, mix.TEXT, mix.DIM, mix.AMBER, mix.RED, mix.BLACK}
        for page in self.pages:
            for *_, words, color in page:
                self.assertIn(color, known, words)

    def test_no_other_makers_name(self):
        for *_, words, _ in self.all + self.hdmi:
            self.assertIsNone(re.search(r"\b(LIVE|ABLETON|PUSH|SYNTHSTROM|ROLAND|YAMAHA)\b", words.upper()), words)


class Rules(unittest.TestCase):
    def chosen(self, name):
        s = ex.cases()[name]
        return [i for i, x in enumerate(ex.KEYS) if s.px[(ex.KEY_Y + 1) * mix.W + x + 4] == mix.WHITE]

    def test_a_press_of_master_starts_only_what_disturbs_nothing(self):
        for name in ("02-ready", "05-loops-only", "08-may-not-fit"):
            self.assertEqual(self.chosen(name), [0], name)
        for name in ("06-stops-the-song", "07-working-out-the-room", "09-no-room", "11-in-the-way-recording", "19-canceled",
                     "20-done", "21-done-check", "23-failed-full", "29-power-cut-notice"):
            self.assertEqual(self.chosen(name), [2], name)
        self.assertEqual(self.chosen("15-working-tracks"), [])

    def test_there_is_no_export_key_when_it_would_be_refused(self):
        for name in ("07-working-out-the-room", "09-no-room", "10-no-room-at-all", "11-in-the-way-recording",
                     "12-in-the-way-other-export", "13-nothing-to-export", "13b-no-song", "38-in-the-way-wav-take",
                     "39-in-the-way-shared-folder", "40-in-the-way-loading"):
            self.assertTrue(self.no_export_key(ex.cases()[name]), name)
            self.assertEqual(self.chosen(name), [2], name)
        self.assertFalse(self.no_export_key(ex.cases()["02-ready"]))

    @staticmethod
    def no_export_key(s):
        """Nothing at all in the first key's place."""
        x = ex.KEYS[0]
        return all(s.px[y * mix.W + i] == mix.BLACK for y in range(ex.KEY_Y, mix.H) for i in range(x, x + ex.KEY_W))

    def test_every_refusal_of_the_design_takes_the_export_key_away(self):
        design = (Path(__file__).parent / "push-export-page.md").read_text()
        words = re.findall(r"^\| `([^`]+)` \| refuses", design, re.M)
        self.assertGreaterEqual(len(words), 6)
        for line in words:
            for playing in (False, True):
                self.assertTrue(self.no_export_key(ex.ready({**ex.NIGHT, "blocked": line, "playing": playing})), line)

    def test_only_the_arrangement_has_clips(self):
        self.assertTrue(self.no_export_key(ex.ready({**ex.ONLY_ARRANGED, "free": 12, "loops_only": (0, 0)})))
        s = ex.ready({**ex.ONLY_ARRANGED, "free": 12, "loops_only": (0, 0)})
        self.assertEqual(s.px[ex.KEY_Y * mix.W + ex.KEYS[1] + 10], mix.BLACK, "no LOOPS ONLY key")
        self.assertNotIn(ex.NONE, ex.ONLY_ARRANGED["choices"])

    def test_the_done_page_names_the_set_only_if_there_is_one(self):
        self.assertEqual(ex.made(dict(song="NIGHT BUS", tracks=16, loops=0, size=166)), "16 TRACK FILES, 166 MB")
        self.assertEqual(ex.made(dict(song="NIGHT BUS", tracks=1, loops=30, size=214)),
                         "1 TRACK FILE, 30 LOOPS, 214 MB, AND THE SET NIGHT BUS.ALS")

    def test_a_failure_gives_no_advice_that_was_followed(self):
        self.assertNotIn("NONE", ex.FAILED["full-none"][1])

    def test_the_pictures_are_the_scripts(self):
        here = Path(__file__).parent / "push-export-page"
        with tempfile.TemporaryDirectory() as folder:
            ex.write(Path(folder))
            new = {p.relative_to(folder): p.read_bytes() for p in Path(folder).rglob("*.png")}
        old = {p.relative_to(here): p.read_bytes() for p in here.rglob("*.png")}
        self.assertEqual(sorted(old), sorted(new))
        # Those with another page under them change with that page, whose own tests look after it.
        own = [p for p in new if p.parent.name == "2x" and p.stem not in BORROWED]
        self.assertGreaterEqual(len(own), 40)
        self.assertEqual([p for p in own if new[p] != old[p]], [])

    def test_a_choice_stands_over_its_encoder(self):
        for i, x in enumerate(ex.CELLS):
            self.assertEqual(x // 120, 2 * i)

    def test_numbers(self):
        self.assertEqual(ex.megabytes(44.1, 88.2), "45-89 MB")
        self.assertEqual(ex.megabytes(900, 1800), "0.9-1.8 GB")
        self.assertEqual(ex.megabytes(999.5, 999.5), "1000 MB")
        self.assertEqual(ex.free(-3), "OF 0 MB FREE")
        self.assertEqual(ex.free(1999), "OF 1.9 GB FREE")
        self.assertEqual(ex.free(512.9), "OF 512 MB FREE")
        self.assertEqual([ex.takes(n) for n in (1, 60, 61)], ["TAKES 1 MIN", "TAKES 1 MIN", "TAKES 2 MIN"])
        self.assertEqual([ex.left(n) for n in (None, 0, 59, 60, 61)],
                         ["", "UNDER 1 MIN LEFT", "UNDER 1 MIN LEFT", "ABOUT 1 MIN LEFT", "ABOUT 2 MIN LEFT"])
        self.assertEqual([ex.percent(n) for n in (0, 0.319, 0.999, 1)], ["0 %", "31 %", "99 %", "99 %"])
        self.assertEqual(ex.arranged(32, 64), "32 BARS, 1:04")
        self.assertEqual(ex.arranged(9999.5, 35999), "9999.5 BARS")
        self.assertEqual(ex.arranged(1, 2), "1 BAR, 0:02")

    def test_every_refusal_fits_between_the_keys(self):
        design = (Path(__file__).parent / "push-export-page.md").read_text()
        words = re.findall(r"^\| `([^`]+)` \| (?:ready|refuses)", design, re.M)
        self.assertGreaterEqual(len(words), 6)
        for line in words:
            self.assertLessEqual(mix.width(line, 2), ex.NOTICE_W, line)

    def test_the_failures_are_the_designs(self):
        design = (Path(__file__).parent / "push-export-page.md").read_text()
        for what, todo in ex.FAILED.values():
            self.assertIn(f"`{what}`", design)
            self.assertIn(f"`{todo}`", design)
            self.assertLessEqual(mix.width(what, 3), 940)
            self.assertLessEqual(mix.width(todo, 2), 940)
        for why in ex.WHY.values():
            self.assertIn(why.strip(": ").strip(), design)

    def test_the_hdmi_block_stays_in_its_place(self):
        plain = hdmi.case(8, {i: dict(db=None, hold=None) for i in range(8)}, state="stopped", position="STOP", out="-INF")
        for name, s in {**ex.hdmi_cases(), "most": ex.hdmi_screen("check", 0, 120)}.items():
            changed = [i for i, (a, b) in enumerate(zip(plain.px, s.px)) if a != b]
            xs, ys = [i % hdmi.W for i in changed], [i // hdmi.W for i in changed]
            self.assertTrue(16 <= min(xs) and max(xs) < 612 and 62 <= min(ys) and max(ys) < 159, name)
        for words in ("EXPORT: CHECK 99", "EXPORT FAILED"):
            self.assertLessEqual(24 + mix.width(words, 6), 604)

    def test_the_new_key_changes_nothing_else_on_the_songs_page(self):
        before = ex.song.case(loaded=ex.song.LOADED, db=2.6, hold=3.4)
        after = ex.song_page()
        changed = [i for i, (a, b) in enumerate(zip(before.px, after.px)) if a != b]
        self.assertTrue(all(i // mix.W < 20 and i % mix.W >= 840 for i in changed))


if __name__ == "__main__":
    unittest.main()
