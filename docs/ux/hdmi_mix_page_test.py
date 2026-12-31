#!/usr/bin/env python3
"""Checks hdmi_mix_page.py against the rules in hdmi-mix-page.md."""
import unittest

import hdmi_mix_page as hdmi
import push_mix_page as push

CASES = hdmi.cases()


class HdmiMixPage(unittest.TestCase):
    def test_every_case_draws_inside_its_places(self):
        # Screen asserts on every fill and string: on the screen, and inside its strip while a strip draws.
        self.assertEqual(len(CASES), 23)

    def test_no_text_is_smaller_than_the_minimum(self):
        # Every string the screen draws. The menu panel is the one exception (section 2): it copies the Push's own
        # picture as pixels, whose smallest text is 14 px, and is not drawn as text here.
        for name, screen in CASES.items():
            for x, y, text, scale, color, on in screen.texts:
                self.assertGreaterEqual(scale, hdmi.MIN_SCALE, (name, text))

    def test_every_glyph_used_exists(self):
        for name, screen in CASES.items():
            for x, y, text, scale, color, on in screen.texts:
                for char in text.replace(" ", ""):
                    self.assertIn(char, hdmi.FONT, (name, text))

    def test_text_reads_on_what_it_is_drawn_on(self):
        for name, screen in CASES.items():
            for x, y, text, scale, color, on in screen.texts:
                if color != hdmi.MAGENTA:
                    self.assertGreaterEqual(push.contrast(color, on), 4.5, (name, text, hex(color), hex(on)))

    def test_magenta_only_where_something_needs_data(self):
        for name, screen in CASES.items():
            if name != "needs-data":
                self.assertNotIn(hdmi.MAGENTA, screen.px, name)

    def test_no_strip_text_runs_into_a_meter(self):
        # CLIP OFF at scale 4 is 188 px: on one line it would run over a full or half strip's meter (x 140).
        for name, screen in CASES.items():
            for x, y, text, scale, color, on in screen.strip_texts:
                w, h = hdmi.width(text, scale), 7 * scale
                for mx, my, mw, mh in screen.meters:
                    apart = x + w <= mx or mx + mw <= x or y + h <= my or my + mh <= y
                    self.assertTrue(apart, (name, text, x, y, (mx, my, mw, mh)))

    def test_clip_off_reads_beside_a_meter(self):
        screen = CASES["clips-off-session"]
        words = [(text, y) for x, y, text, scale, color, on in screen.strip_texts if text in ("CLIP", "OFF", "CLIP OFF")]
        self.assertIn(("CLIP", hdmi.MIX_Y + 320), words)
        self.assertIn(("OFF", hdmi.MIX_Y + 356), words)

    def test_plans(self):
        for tracks, expected in ((0, (4, 1, "wide")), (1, (4, 1, "wide")), (2, (4, 1, "wide")), (4, (4, 1, "wide")),
                                 (5, (8, 1, "full")), (8, (8, 1, "full")), (9, (8, 2, "half")), (16, (8, 2, "half")),
                                 (17, (8, 4, "quarter")), (32, (8, 4, "quarter")), (33, (16, 4, "mini")),
                                 (64, (16, 4, "mini")), (200, (16, 4, "mini"))):
            self.assertEqual(hdmi.plan(tracks), expected, tracks)

    def test_one_row_is_centered(self):
        # Strip boxes x, y, w, h (section 5): a row that isn't full is centered, wide strips 448 px, full 224.
        for places, expected in ((1, [(776, 176, 448, 896)]),
                                 (2, [(552, 176, 448, 896), (1000, 176, 448, 896)]),
                                 (3, [(328, 176, 448, 896), (776, 176, 448, 896), (1224, 176, 448, 896)]),
                                 (4, [(104, 176, 448, 896), (552, 176, 448, 896), (1000, 176, 448, 896),
                                      (1448, 176, 448, 896)]),
                                 (5, [(440, 176, 224, 896), (664, 176, 224, 896)]),
                                 (8, [(104, 176, 224, 896), (328, 176, 224, 896)]),
                                 (9, [(104, 176, 224, 444), (328, 176, 224, 444)])):
            columns, rows, _ = hdmi.plan(places)
            rects = [hdmi.strip_rect(i, columns, rows, places) for i in range(len(expected))]
            self.assertEqual(rects, expected, places)

    def test_db_labels_follow_the_first_strip(self):
        # Right-aligned 12 px left of the first strip's box, on the full strips' tick rows (the wide meter's are the same).
        # Wide rows leave out -12: it would sit in the wide level number's row (y 412-475) and read as "-12 -16".
        for n, right, rows in ((1, 764, (612, 768)), (2, 540, (612, 768)), (3, 316, (612, 768)), (4, 92, (612, 768)),
                               (6, 316, (456, 612, 768)), (8, 92, (456, 612, 768))):
            screen = hdmi.case(n, select=0)
            labels = sorted((y, x + hdmi.width(text, scale)) for x, y, text, scale, color, on in screen.texts
                            if text in ("-12", "-24", "-36") and x + hdmi.width(text, scale) == right)
            self.assertEqual(labels, [(y, right) for y in rows], n)

    def test_no_db_label_sits_in_a_strip_strings_row(self):
        for name, screen in CASES.items():
            labels = [t for t in screen.texts if t[2] in ("-12", "-24", "-36") and t not in screen.strip_texts]
            for lx, ly, ltext, lscale, *_ in labels:
                lright = lx + hdmi.width(ltext, lscale)
                for x, y, text, scale, *_ in screen.strip_texts:
                    near = x - lright < 40 and lx - (x + hdmi.width(text, scale)) < 40
                    rows_meet = not (y + 7 * scale <= ly or ly + 7 * lscale <= y)
                    self.assertFalse(near and rows_meet, (name, ltext, text, x, y))

    def test_each_wide_meter_is_nearest_its_own_peak(self):
        # With the widest peak (3 characters, 170 px at scale 10): the meter's left edge is 32 px from its own peak
        # and its right edge 46 px from the next strip's.
        for n in (1, 2, 3, 4):
            screen = hdmi.case(n, {i: dict(db=-16, hold=-15) for i in range(n)}, select=0)
            name = n
            peaks = [(x, x + hdmi.width(text, scale)) for x, y, text, scale, *_ in screen.strip_texts
                     if y == hdmi.MIX_Y + 96]
            meters = sorted(m[0] for m in screen.meters)
            mw = screen.meters[0][2]
            self.assertEqual(len(peaks), len(meters), name)
            for i, (mx, (px, pright)) in enumerate(zip(meters, sorted(peaks))):
                own = mx - pright
                for j, (ox, oright) in enumerate(sorted(peaks)):
                    if j != i:
                        other = ox - (mx + mw) if ox >= mx else mx - oright
                        self.assertLess(own, other, (name, i, j))

    def test_wide_strip_parts(self):
        # Two tracks: strip 1's box is x 552, so its parts start at x 556 (section 5's wide column).
        screen = hdmi.case(2, {0: dict(db=-16, hold=-15, name="SYNTH 1"), 1: dict(name="SYNTH 0")}, select=1)
        texts = {(x, y, text, scale) for x, y, text, scale, color, on in screen.strip_texts}
        self.assertIn((562, 272, "-15", 10), texts)      # peak: 6, 96; scale 10, never above bar.beat
        self.assertIn((562, 236, "PEAK", 4), texts)      # 6, 60
        self.assertIn((562, 376, "LEVEL", 4), texts)     # 6, 200
        self.assertIn((562, 412, "-16", 9), texts)       # level: 6, 236; scale 9
        self.assertIn((764, 236, 200, 702), screen.meters)  # meter: 208, 60, 200, 702
        self.assertIn((673, 1004, "SYNTH 1", 5), texts)  # key at 0, 800, 440 x 92: one line, scale 5, centered

    def test_wide_strip_worst_strings_stay_clear_of_the_meter(self):
        worst = {0: dict(db=-47, hold=-47), 1: dict(db=5.6, hold=6, over=True), 2: dict(mute=True, solo=True),
                 3: dict(off=True)}
        screen = hdmi.case(4, worst, select=0, arranger=False)
        for x, y, text, scale, color, on in screen.strip_texts:
            for mx, my, mw, mh in screen.meters:
                self.assertTrue(x + hdmi.width(text, scale) + 8 <= mx or mx + mw <= x or y + 7 * scale <= my
                                or my + mh <= y, (text, x, mx))

    def test_wide_names_fit_14_characters_a_line(self):
        room = hdmi.fits(0, 440 - 8, 5)
        self.assertEqual(room, 14)
        self.assertEqual(hdmi.name_lines("RHODES MK2 STAGE", 2, room), ["RHODES MK2", "STAGE"])
        self.assertEqual(hdmi.name_lines("FIELD RECORDING 128", 2, room), ["FIELD", "RECORDING 128"])

    def test_heading_says_track_when_the_name_starts_with_the_type(self):
        # A default name (SYNTH 1) above "1 SYNTH" reads as a swapped number: the heading says TRACK n instead.
        for number, kind, name, heading in ((1, "SYNTH", "SYNTH 1", "TRACK 1"), (2, "SYNTH", "SYNTH 0", "TRACK 2"),
                                            (6, "MIDI", "MIDI 3", "TRACK 6"), (8, "CV", "CV 1", "TRACK 8"),
                                            (1, "KIT", "TR-808", "1 KIT"), (2, "SYNTH", "SUB BASS", "2 SYNTH"),
                                            (3, "SYNTH", "SYNTHWAVE", "3 SYNTH"), (16, "SYNTH", "synth 4", "TRACK 16")):
            self.assertEqual(hdmi.heading(number, kind, name), heading, name)
        drawn = [t[2] for t in CASES["normal"].strip_texts if t[1] == hdmi.MIX_Y + 4]
        self.assertEqual(drawn, ["1 KIT", "2 SYNTH", "TRACK 3", "4 SYNTH", "5 SYNTH", "TRACK 6", "7 AUDIO", "TRACK 8"])

    def test_64_strips_fit_without_overlapping(self):
        columns, rows, _ = hdmi.plan(64)
        rects = [hdmi.strip_rect(i, columns, rows) for i in range(64)]
        for x, y, w, h in rects:
            self.assertGreaterEqual(x, hdmi.STRIP_X)
            self.assertLessEqual(x + w, hdmi.W - 24)
            self.assertGreaterEqual(y, hdmi.MIX_Y)
            self.assertLessEqual(y + h, hdmi.MIX_Y + hdmi.MIX_H)
        for i, a in enumerate(rects):
            for b in rects[i + 1:]:
                apart = a[0] + a[2] <= b[0] or b[0] + b[2] <= a[0] or a[1] + a[3] <= b[1] or b[1] + b[3] <= a[1]
                self.assertTrue(apart, (a, b))

    def test_64_tracks_draw(self):
        hdmi.case(64, select=63, track_count=70)

    def test_meter_heights(self):
        for db, pixels, height in ((None, 702, 0), (-60, 702, 0), (-48, 702, 0), (0, 702, 624), (6, 702, 702),
                                   (-12, 324, 216), (0, 162, 144), (-24, 126, 56)):
            self.assertEqual(hdmi.meter_height(db, pixels), height, (db, pixels))

    def test_fader_heights_are_the_knobs_gain_on_the_meters_scale(self):
        # push-mix-page.md section 13: 102 at the 0 tick, 128 +3.9 dB, 64 -8.1 dB, 6 under the scale's bottom.
        for position, pixels, height in ((102, 702, 624), (128, 702, 675), (64, 702, 519), (102, 162, 144),
                                         (102, 126, 112), (6, 702, 0), (0, 702, 0)):
            self.assertEqual(hdmi.fader_height(position, pixels), height, (position, pixels))

    def test_a_fader_mark_stays_beside_its_meter_and_clear_of_everything_else(self):
        for n in (4, 8, 16, 32, 64):
            columns, rows, mode = hdmi.plan(n)
            for position in (0, 1, 64, 128):
                screen = hdmi.case(n, {i: dict(volume=position) for i in range(n) if hdmi.tracks(n)[i]["volume"] is not None},
                                   select=0)
                self.assertEqual(len(screen.faders), len(screen.meters))
                for (x, y, w, h), (mx, my, mw, mh) in zip(screen.faders, screen.meters):
                    self.assertEqual(x, mx + mw + 2)
                    boxes = [hdmi.strip_rect(i, columns, rows, n) for i in range(n)]
                    bx, by, bw, bh = next(b for b in boxes if b[0] <= mx < b[0] + b[2] and b[1] <= my < b[1] + b[3])
                    self.assertLessEqual(x + w, bx + bw)
                    self.assertLessEqual(y + h, by + bh)
                    key, key_h = hdmi.TEMPLATES[mode]["key"]
                    self.assertTrue(y + h < by + key or y > by + key + key_h, (n, position))
                    for tx, ty, text, scale, color, on in screen.strip_texts:
                        apart = (tx + hdmi.width(text, scale) <= x or x + w <= tx or ty + 7 * scale <= y or y + h <= ty)
                        self.assertTrue(apart, (n, position, text))

    def test_a_track_without_a_volume_has_no_fader_mark_and_a_dimmed_one_a_dim_mark(self):
        self.assertEqual(len(hdmi.case(8).faders), 6)  # not MIDI 3 and CV 1
        screen = hdmi.case(8, {1: dict(off=True)})
        for i, ink in ((0, hdmi.WHITE), (1, hdmi.DIM)):
            x, y, w, h = screen.faders[i]
            self.assertEqual(screen.px[(y + h // 2) * hdmi.W + x], ink)

    def test_load_warnings(self):
        for percent, was, alert in ((69, "quiet", "quiet"), (70, "quiet", "warn"), (66, "warn", "warn"),
                                    (64, "warn", "quiet"), (90, "warn", "alarm"), (86, "alarm", "alarm"),
                                    (84, "alarm", "warn")):
            self.assertEqual(hdmi.load_alert(percent, was), alert, (percent, was))

    def test_underrun_holds(self):
        for seconds, alert in ((None, "quiet"), (0, "alarm"), (29.9, "alarm"), (30, "past"), (59.9, "past"),
                               (60, "quiet")):
            self.assertEqual(hdmi.underrun_alert(seconds), alert, seconds)

    def test_long_names_wrap_in_full_strips_and_keep_their_number(self):
        room = hdmi.fits(0, 216 - 8, 4)
        self.assertEqual(room, 8)
        self.assertEqual(hdmi.name_lines("RHODES MK2 STAGE", 2, room), ["RHODES", "MK2"])
        self.assertEqual(hdmi.name_lines("FIELD RECORDING 128", 2, room), ["FIELD", "RECOR128"])
        self.assertEqual(hdmi.name_lines("SUB BASS", 2, room), ["SUB BASS"])
        self.assertEqual(hdmi.name_lines("FIELD REC 128", 1, room), ["FIELD128"])

    def test_selected_name_in_header_is_the_selected_tracks(self):
        for n, select in ((8, 2), (16, 10), (48, 30), (8, 0)):
            ts = hdmi.tracks(n)
            screen = hdmi.case(n, select=select)
            header = [text for x, y, text, scale, color, on in screen.texts if y == 116 and color == hdmi.TEXT]
            self.assertEqual(header, [push.shortened(ts[select]["name"].upper(), 10).rstrip()], (n, select))

    def test_position_keeps_its_gap_to_the_bpm(self):
        # The position's place is x 700-1055: 48 px short of the BPM at x 1104, more than the widest gap inside a
        # position (". 1", 4 font columns: 44 px at scale 11), so the two never read as one number (section 5).
        # The BPM is left-aligned at x 1104, so its value doesn't change the position's scale.
        for bar, scale in ((1, 11), (999, 11), (1070, 10), (9999, 10), (10000, 8), (99999, 8)):
            for bpm in ("100.0", "999.9"):
                position = f"{bar}.1"
                screen = hdmi.case(8, position=position, bpm=bpm)
                drawn = [t for t in screen.texts if t[2] == position]
                self.assertEqual(len(drawn), 1, position)
                x, y, text, s, color, on = drawn[0]
                self.assertEqual((x, s, y + 7 * s), (700, scale, 127), (position, bpm))
                bpm_x = [t[0] for t in screen.texts if t[2] == bpm][0]
                self.assertEqual(bpm_x, 1104)
                self.assertGreaterEqual(bpm_x - (x + hdmi.width(text, s)), 48, (position, bpm))

    def test_words_in_the_position_keep_scale_11(self):
        for word, state in (("COUNT", "playing"), ("STOP", "stopped")):
            screen = hdmi.case(8, position=word, state=state)
            self.assertIn((700, 50, word, 11), [t[:4] for t in screen.texts], word)


if __name__ == "__main__":
    unittest.main()
