#!/usr/bin/env python3
"""Tests of scripts/hardware-compare.py on WAVs made here, whose answers are known: a copy, a copy moved, half as loud,
one with a known amount of something else in it. Run: python3 -I scripts/hardware-compare-test.py. Exit 0 if all pass."""
import math
import pathlib
import subprocess
import sys
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parent / "hardware-compare.py"
# A tone that dies away, so no two of its cycles are the same.
TONE = [round(2000000 * math.exp(-i / 20000) * math.sin(2 * math.pi * 441 * i / 44100)) for i in range(1, 8001)]


def wav(path, samples, channels=1, bits=24):
    body = b"".join(int(s).to_bytes(bits // 8, "little", signed=True) for s in samples)
    form = (1).to_bytes(2, "little") + channels.to_bytes(2, "little") + (44100).to_bytes(4, "little")
    form += (44100 * channels * bits // 8).to_bytes(4, "little") + (channels * bits // 8).to_bytes(2, "little")
    form += bits.to_bytes(2, "little")
    chunks = b"fmt " + (16).to_bytes(4, "little") + form + b"smpl" + (3).to_bytes(4, "little") + b"abc\0"
    chunks += b"data" + len(body).to_bytes(4, "little") + body
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"RIFF" + (4 + len(chunks)).to_bytes(4, "little") + b"WAVE" + chunks)


class HardwareCompare(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.root = pathlib.Path(self.folder.name)

    def compare(self, recording, export, difference="-100", level="0.1", name="SYNTH_CLIP_Bass_120BPM_A-2-MINOR_003.WAV",
                **kind):
        wav(self.root / "rec" / "My Song" / "device" / "SYNTH_CLIP_Bass_003.WAV", recording)
        wav(self.root / "exp" / "My Song" / name, export, **kind)
        return self.run_on(f"My Song\tSYNTH_CLIP_Bass_003\tno\t{difference}\t{level}\tbecause\n")

    def run_on(self, table):
        expected = self.root / "expected.tsv"
        expected.write_text("# a comment\n" + table, encoding="utf-8")
        ran = subprocess.run([sys.executable, "-I", str(SCRIPT), str(expected), str(self.root / "rec"),
                              str(self.root / "exp")], capture_output=True, text=True, check=False)
        return ran.returncode, ran.stdout, ran.stderr

    def test_a_copy_is_the_same_wherever_it_starts(self):
        for export in (TONE, TONE[1:], [0] * 32 + TONE, [0] * 100 + TONE + [0] * 500):
            status, out, _ = self.compare(TONE, export)
            self.assertEqual(0, status, out)
            self.assertIn("| none | +0.00 | 100 % | as expected | because |", out.replace("-0.00", "+0.00"))

    def test_a_start_the_recorder_caught_in_part_does_not_decide(self):
        # A clip that is sounding as its file starts: the Deluge's has one sample, then goes on 31 further.
        sounding = TONE[20:]
        cut = sounding[:1] + sounding[32:]
        for export in (sounding, sounding[32:]):
            status, out, _ = self.compare(cut, export)
            self.assertEqual(0, status, out)
            self.assertIn("| none | ", out)
            self.assertIn("| as expected; first 32 samples differ, " if export is sounding else "| as expected |", out)

    def test_a_fault_in_the_first_render_is_said(self):
        # A sweep: a steady tone would fit again a cycle on, without the fault.
        sweep = [round(2000000 * math.sin(2 * math.pi * (300 + i / 4) * i / 44100)) for i in range(1, 8001)]
        status, out, _ = self.compare(sweep, [0] * 32 + sweep[32:])
        self.assertEqual(0, status, out)
        self.assertIn("first 32 samples differ, ", out)

    def test_a_difference_just_after_the_start_is_found(self):
        self.assertEqual(1, self.compare(TONE, TONE[:32] + [0] * 32 + TONE[64:])[0])

    def test_half_as_loud_is_6_dB_down_and_that_far_off(self):
        status, out, _ = self.compare(TONE, [s / 2 for s in TONE])
        self.assertEqual(1, status)
        self.assertIn("| -6.0 | -6.02 | ", out)
        self.assertIn("| LEVEL OFF; ", out)

    def test_an_added_tone_60_dB_down_is_found(self):
        size = 0.001 * math.sqrt(2 * sum(s * s for s in TONE) / len(TONE))  # a sine that is a thousandth as loud
        with_more = [round(s + size * math.sin(2 * math.pi * 3000 * i / 44100)) for i, s in enumerate(TONE)]
        status, out, _ = self.compare(TONE, with_more)
        self.assertEqual(1, status)
        self.assertIn("| -60.0 | +0.00 | ", out)
        self.assertIn("| DIFFERS MORE; ", out)
        self.assertEqual(0, self.compare(TONE, with_more, difference="-58")[0])
        self.assertIn("closer than expected", self.compare(TONE, with_more, difference="-40")[1])

    def test_a_note_cut_short_differs(self):
        status, out, _ = self.compare(TONE, TONE[:4000])
        self.assertEqual(1, status, out)

    def test_a_clip_random_by_design_is_held_to_its_level_only(self):
        other = [round(2000000 * math.exp(-i / 20000) * math.sin(2 * math.pi * 470 * i / 44100)) for i in range(1, 8001)]
        self.assertEqual(0, self.compare(TONE, other, difference="-")[0])
        self.assertEqual(1, self.compare(TONE, [s / 2 for s in other], difference="-")[0])

    def test_stereo_is_compared_as_the_sum_of_its_channels(self):
        both = [s for pair in zip(TONE, TONE) for s in pair]
        self.assertEqual(0, self.compare(TONE, both, channels=2)[0])

    def test_the_older_firmwares_name_is_found_too(self):
        self.assertEqual(0, self.compare(TONE, TONE, name="SYNTH_CLIP_Bass_003.WAV")[0])

    def test_what_is_missing_or_unreadable_is_said(self):
        status, _, err = self.compare(TONE, TONE, name="SYNTH_CLIP_Lead_003.WAV")
        self.assertEqual(2, status)
        self.assertIn("0 exports of SYNTH_CLIP_Bass_003", err)
        (self.root / "exp" / "My Song" / "SYNTH_CLIP_Lead_003.WAV").unlink()
        self.assertEqual(2, self.compare(TONE, [s >> 8 for s in TONE], bits=16)[0])
        self.assertEqual(2, self.compare([0] * 8000, TONE)[0])

    def test_a_table_with_a_bad_line_is_refused(self):
        for bad in ("My Song\tclip\tno\t-100\t0.1\n", "My Song\tclip\tmaybe\t-100\t0.1\twhy\n", "My Song\tclip\tno\tx\t0.1\twhy\n"):
            status, _, err = self.run_on(bad)
            self.assertEqual(2, status)
            self.assertIn("expected.tsv:2", err)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
