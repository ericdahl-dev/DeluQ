#!/usr/bin/env python3
"""Tests of scripts/fm18p-bank-presets.py (Dex d28dpwb5): JX-8P banks and fm1-8p patch files into Deluge synth presets.
The expected records are fm1-8p's own frozen test vectors (deluge/hosted/fm1-8p/tests/vectors), made by its encoder in C,
not by this tool. Run: python3 -I scripts/fm18p-bank-presets-test.py. Exit 0 if all pass."""
import pathlib
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

HERE = pathlib.Path(__file__).resolve().parent
TOOL = HERE / "fm18p-bank-presets.py"
FM18P = HERE.parent / "deluge" / "hosted" / "fm1-8p"
VECTORS = FM18P / "tests" / "vectors"
FACTORY_SYX = FM18P / "data" / "jx8p-factory-1-32.syx"
TONE_HEAD = bytes([0xF0, 0x41, 0x35, 0x00, 0x21, 0x20, 0x01])


def vector_records():
    """records.txt: {id: the record's hex}"""
    out, name = {}, None
    for line in (VECTORS / "records.txt").read_text(encoding="latin-1").splitlines():
        if line.startswith("record "):
            name = line[7:]
        elif line.startswith("hex "):
            out[name] = line[4:]
    return out


def tone(name, fill=64):
    """a JX-8P tone message with every parameter byte at fill"""
    return TONE_HEAD + name.encode("ascii").ljust(10)[:10] + bytes([fill] * 49) + b"\xf7"


class Presets(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.dir = pathlib.Path(scratch.name)
        self.out = self.dir / "presets"

    def run_tool(self, *args):
        return subprocess.run([sys.executable, "-I", str(TOOL), *map(str, args)], capture_output=True, text=True)

    def bank(self, blob, name="bank.syx"):
        path = self.dir / name
        path.write_bytes(blob)
        return path

    def files(self):
        return sorted(p.name for p in self.out.iterdir()) if self.out.exists() else []

    def sounds(self):
        return [ET.parse(self.out / name).getroot() for name in self.files()]

    # The conversion

    def test_the_factory_bank_gives_fm1_8ps_own_records_byte_for_byte(self):
        r = self.run_tool(FACTORY_SYX, self.out)
        self.assertEqual(r.returncode, 0, r.stderr)
        vectors = vector_records()
        self.assertEqual([s.get("hostedRecord") for s in self.sounds()],
                         [vectors["factory-%02d" % n] for n in range(1, 33)])

    def test_a_patch_files_records_go_in_unchanged(self):
        r = self.run_tool(VECTORS / "edges.fm18p", self.out)
        self.assertEqual(r.returncode, 0, r.stderr)
        vectors = vector_records()
        want = ("all-min", "all-max", "older", "unknown-tag", "out-of-range", "no-entries")
        self.assertEqual(sorted(s.get("hostedRecord") for s in self.sounds()), sorted(vectors[w] for w in want))

    # The preset around the record

    def test_the_engine_is_named_before_its_record_and_the_voices_and_revision_are_there(self):
        self.run_tool(FACTORY_SYX, self.out)
        for sound in self.sounds():
            self.assertEqual(sound.tag, "sound")
            keys = list(sound.keys())
            self.assertEqual(sorted(("mode", "hostedEngine", "hostedRecord"), key=keys.index),
                             ["mode", "hostedEngine", "hostedRecord"])  # the engine is made by "hostedEngine"
            self.assertEqual([sound.get(k) for k in ("mode", "hostedEngine", "hostedSoundRevision", "hostedVoices")],
                             ["fm", "fm1-8p", "6", "6"])

    def test_the_factory_bank_gives_the_cards_factory_presets(self):
        # scripts/fm18p-presets.py's, "T01 PIANO 1.XML", which HeadlessTests loads and plays
        self.run_tool(FACTORY_SYX, self.out)
        card = HERE.parent / "deluge" / "tests" / "unit" / "headless" / "card" / "SYNTHS" / "FM1-8P"
        self.assertEqual({"T" + p.name: p.read_text() for p in self.out.iterdir()},
                         {p.name: p.read_text() for p in card.iterdir()})

    def test_a_real_deluge_plays_one_plain_sine(self):
        self.run_tool(self.bank(tone("ONE")), self.out)
        sound, = self.sounds()
        p = sound.find("defaultParams")
        self.assertEqual((sound.find("osc1").get("type"), p.get("oscAVolume")), ("sine", "0x7FFFFFFF"))
        for off in ("oscBVolume", "noiseVolume", "modulator1Amount", "modulator2Amount", "carrier1Feedback"):
            self.assertEqual(p.get(off), "0x80000000", off)

    def test_a_preset_for_another_engine_is_not_whole(self):
        self.run_tool(self.bank(tone("ONE")), self.out)
        path, = self.out.iterdir()
        path.write_text(path.read_text().replace('hostedEngine="fm1-8p"', 'hostedEngine="303"'))
        r = self.run_tool("--check", self.out)
        self.assertEqual((r.returncode, "0 of 1" in r.stdout), (1, True))

    def test_the_effects_are_off_and_the_volume_is_a_new_synths(self):
        self.run_tool(self.bank(tone("ONE")), self.out)
        sound, = self.sounds()
        p = sound.find("defaultParams")
        self.assertEqual(p.get("volume"), "0x4CCCCCA8")
        self.assertEqual(sound.get("modFXType"), "none")
        for off in ("reverbAmount", "delayFeedback", "bitCrush", "sampleRateReduction"):
            self.assertEqual(p.get(off), "0x80000000", off)

    def test_a_patch_files_own_sound_revision_is_kept_and_a_newer_one_is_said(self):
        r = self.run_tool(VECTORS / "sound-revision.fm18p", self.out)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(sorted(int(s.get("hostedSoundRevision")) for s in self.sounds()), [0, 1, 65535])
        self.assertIn("newer fm1-8p", r.stderr)

    # Names

    def test_names_are_numbered_and_no_two_are_the_same(self):
        self.run_tool(self.bank(tone("SAME") + tone("same") + tone("SAME")), self.out)
        self.assertEqual(self.files(), ["01 SAME.XML", "02 SAME.XML", "03 SAME.XML"])

    def test_odd_bytes_in_a_name_are_made_safe(self):
        self.run_tool(self.bank(tone('A/B:C*"<>') + tone("") + tone(" ..\\x\x01\x7f") + tone("AB\0CD")), self.out)
        self.assertEqual(self.files(), ["01 A_B_C.XML", "02 FM1-8P.XML", "03 __ X.XML", "04 AB CD.XML"])

    def test_a_tones_name_is_saved_as_the_fm_1s_own_import_saves_it(self):
        # firmware/jx8p.c's name(): capitals, a space for what its screen has no letter for, none at the ends
        self.run_tool(self.bank(tone(" soft~Pad! ")), self.out)
        sound, = self.sounds()
        self.assertEqual(bytes.fromhex(sound.get("hostedRecord"))[2:14], b"SOFT PAD\0\0\0\0")

    def test_a_bank_of_a_hundred_sorts_in_its_order(self):
        self.run_tool(VECTORS / "no-slot-100.fm18p", self.out)
        self.assertEqual([name[:3] for name in self.files()], ["%03d" % n for n in range(1, 101)])

    # Files that are there already

    def test_nothing_is_written_over_without_force(self):
        bank = self.bank(tone("ONE") + tone("TWO"))
        self.out.mkdir()
        mine = self.out / "02 two.xml"  # the card's file system ignores case
        mine.write_text("mine")
        r = self.run_tool(bank, self.out)
        self.assertEqual(r.returncode, 1)
        self.assertIn("exist already", r.stderr)
        self.assertEqual((self.files(), mine.read_text()), (["02 two.xml"], "mine"))
        self.assertEqual(self.run_tool(bank, self.out, "--force").returncode, 0)
        self.assertEqual(self.files(), ["01 ONE.XML", "02 two.xml"])
        self.assertIn("hostedRecord", mine.read_text())

    # Damaged banks

    def test_the_whole_tones_of_a_damaged_bank_are_written_at_their_own_numbers(self):
        cut, short = tone("CUT")[:30], tone("SHORT")[:40] + b"\xf7"
        r = self.run_tool(self.bank(b"junk" + tone("ONE") + cut + tone("THREE") + short + tone("FIVE")), self.out)
        self.assertEqual(r.returncode, 1)
        self.assertEqual(self.files(), ["01 ONE.XML", "03 THREE.XML", "05 FIVE.XML"])
        self.assertIn("tone 2 at byte 71 is cut short", r.stderr)
        self.assertIn("tone 4 at byte 168 has 41 bytes, not 67", r.stderr)

    def test_a_bank_cut_anywhere_never_crashes(self):
        whole = tone("ONE") + tone("TWO")
        for size in range(0, len(whole), 7):
            with self.subTest(size=size):
                out = self.dir / ("cut%d" % size)
                r = self.run_tool(self.bank(whole[:size]), out)
                self.assertEqual(r.returncode, 1 if size != 67 else 0)
                self.assertNotIn("Traceback", r.stderr)
                self.assertEqual(len(list(out.iterdir())) if out.exists() else 0, size // 67)

    def test_other_sysex_and_other_files_are_refused(self):
        for blob in (b"", b"hello", b"\xf0\x43\x00\x01\xf7", b"\xf0"):
            r = self.run_tool(self.bank(blob), self.out)
            self.assertEqual((r.returncode, self.files()), (1, []))
            self.assertIn("no JX-8P tone", r.stderr)
        r = self.run_tool(self.dir / "absent.syx", self.out)
        self.assertEqual(r.returncode, 1)
        self.assertNotIn("Traceback", r.stderr)

    def test_every_patch_file_of_fm1_8ps_list_loads_or_is_refused_as_it_says(self):
        lines = [x.split() for x in (VECTORS / "files.txt").read_text().splitlines() if x and x[0] != "#"]
        self.assertEqual(sum(x[0] == "refuse" for x in lines), 21)
        for n, line in enumerate(lines):
            with self.subTest(file=line[1]):
                out = self.dir / ("v%d" % n)
                r = self.run_tool(VECTORS / line[1], out)
                self.assertNotIn("Traceback", r.stderr)
                loaded, left_out = (0, 1) if line[0] == "refuse" else (int(line[2]), int(line[3]))
                self.assertEqual(len(list(out.iterdir())) if out.exists() else 0, loaded)
                self.assertEqual(r.returncode, 1 if left_out else 0)
                self.assertTrue(r.stderr or not left_out)

    # Reading back

    def test_check_counts_the_whole_presets_and_names_a_damaged_one(self):
        self.run_tool(FACTORY_SYX, self.out)
        r = self.run_tool("--check", self.out)
        self.assertEqual((r.returncode, "32 of 32" in r.stdout), (0, True))
        first = self.out / self.files()[0]
        first.write_text(first.read_text().replace('hostedRecord="c0', 'hostedRecord="'))
        r = self.run_tool("--check", self.out)
        self.assertEqual((r.returncode, "31 of 32" in r.stdout), (1, True))
        self.assertIn(first.name, r.stderr)


if __name__ == "__main__":
    unittest.main()
