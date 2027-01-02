#!/usr/bin/env python3
"""A bank of JX-8P patches (.syx) or an fm1-8p patch file (.fm18p) into Deluge synth presets for the synth mode FM1-8P,
one file a patch, "NN NAME.XML" (Dex d28dpwb5). For the card's SYNTHS folder, or a folder in it.

usage:
  scripts/fm18p-bank-presets.py BANK FOLDER [--force]
      writes BANK's patches as presets into FOLDER, which is made if it isn't there. NN is a patch's place in the bank.
      If one of the presets exists already, nothing is written; --force replaces those.
  scripts/fm18p-bank-presets.py --check FOLDER
      reads every preset in FOLDER back, and says how many are whole.

A damaged .syx: what is wrong is said, and the tones that are whole are written. A damaged .fm18p is refused whole, as
its format asks (deluge/hosted/fm1-8p/docs/patch-file.md); only a patch of a record version not known here is left out.
Exit 0 if every patch was written (or is whole), 1 if anything was refused or left out, 2 for a wrong command line.

fm1-8p's own tools decide the sound: tools/jx8p.py and tools/patchfile.py, pinned in deluge/hosted/fm1-8p."""
import argparse
import os
import pathlib
import re
import sys
import xml.etree.ElementTree as ET
from collections import namedtuple

sys.dont_write_bytecode = True  # no __pycache__ in the vendored folder
FM18P = pathlib.Path(__file__).resolve().parent.parent / "deluge" / "hosted" / "fm1-8p"
sys.path.insert(0, str(FM18P / "tools"))
import jx8p  # noqa: E402
import params  # noqa: E402
import patchfile  # noqa: E402

ENGINE = "fm1-8p"  # hostedEngine: hosted::Slot's saved name for it (deluge/hosted/hosted_slot.h)
MODE = "fm"  # beside it: what a real Deluge, which skips the hosted tags, plays the preset as
VOICES = 6  # hosted::Fm18p::kVoices (deluge/hosted/fm18p_hosted.h): the FM-1 has 4
SYSEX, SYSEX_END = 0xF0, 0xF7
TONE_BYTES = 59
NAME_FIRST, NAME_BYTES = 2, 12  # where a record holds its name
# What the FM-1's screen has letters for (DFONT_CHARS, docs/ui/mockups/display_font.h in fm1-8p)
SCREEN_CHARS = " #%+-./0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ"

# number: the patch's place in its bank, from 1. record: fm1-8p's saved record. revision: the sound revision it was made
# on, 0 when not known.
Patch = namedtuple("Patch", "number revision record")
Bank = namedtuple("Bank", "patches count faults notes")  # count: the places in the bank, whole or not


class Refused(Exception):
    """A bank or a preset that can't be used; its text says why."""


# ---- from a bank to records


def encode_record(name, values):
    """A record as fm1-8p's store_encode makes it (firmware/patch_codec.c, version 1): every param, by its tag."""
    entries = b"".join(bytes([p.tag]) + (values[p.enum] & 0xFFFF).to_bytes(2, "little")
                       for p in sorted(params.PARAMS, key=lambda p: p.tag))
    size = patchfile.REC_HEADER + len(entries)
    text = name.encode("ascii")[:NAME_BYTES].ljust(NAME_BYTES, b"\0")
    return bytes([size, patchfile.REC_VERSION]) + text + bytes([len(params.PARAMS)]) + entries


def tone_name(tone):
    """A tone's name as fm1-8p's own import saves it (firmware/jx8p.c, name()): capitals, and a space for a character its
    screen doesn't have."""
    text = tone.params[:jx8p.NAME_LEN].decode("ascii").upper()
    return "".join(c if c in SCREEN_CHARS else " " for c in text).strip(" ")


class ToneConverter:
    """JX-8P tones into records, as fm1-8p's patch_values does (firmware/patch.c): each field its param, in the param's
    range, and every other param at its default."""

    def __init__(self):
        self.ranges = {p.enum: params.values(p, str(FM18P)) for p in params.PARAMS}

    def record(self, tone):
        values = {enum: default for enum, (_, _, default) in self.ranges.items()}
        fields = jx8p.to_engine(tone)
        for field in params.PATCH_FIELDS:
            if field.param:
                low, high, _ = self.ranges[field.param]
                values[field.param] = max(low, min(high, fields[field.name]))
        return encode_record(tone_name(tone), values)


def is_tone_head(message):
    """Whether a message starts as a JX-8P tone does: F0 41 35 0n 21 20 01 (as firmware/syx_import.c has it)."""
    return (len(message) >= 7 and message[:3] == jx8p.APR_HEADER and message[3] < 0x10
            and message[4:7] == b"\x21\x20\x01")


def read_syx(blob):
    """A SysEx dump: every whole tone in it, and a fault for each message that isn't whole."""
    converter, revision = ToneConverter(), patchfile.sound_revision(str(FM18P))
    patches, faults, count, at = [], [], 0, blob.find(SYSEX)
    while at >= 0:
        end = at + 1
        while end < len(blob) and blob[end] < 0x80:
            end += 1
        whole = end < len(blob) and blob[end] == SYSEX_END
        message = blob[at:end + 1] if whole else blob[at:end]
        tone = is_tone_head(message)
        count += tone
        what = "tone %d" % count if tone else "a message"
        if not whole:
            faults.append("%s at byte %d is cut short or damaged (no end)" % (what, at))
        elif tone and len(message) != jx8p.APR_LEN:
            faults.append("%s at byte %d has %d bytes, not %d" % (what, at, len(message), jx8p.APR_LEN))
        elif tone:
            patches.append(Patch(count, revision, converter.record(jx8p.parse_syx(message)[0])))
        at = blob.find(SYSEX, end)
    if not count:
        raise Refused("; ".join(["no JX-8P tone in it"] + faults))
    return Bank(patches, count, faults, [])


def read_patch_file(blob):
    """An fm1-8p patch file (.fm18p)."""
    try:
        whole, skipped = patchfile.unpack(blob)
    except patchfile.Refused as e:
        raise Refused(str(e)) from None
    left_out = {s.number for s in skipped}
    count = len(whole) + len(skipped)
    numbers = [n for n in range(1, count + 1) if n not in left_out]
    # patchfile.notes gives a line for each patch left out, then one for each made on a newer fm1-8p
    lines = patchfile.notes(whole, skipped, patchfile.sound_revision(str(FM18P)))
    return Bank([Patch(n, p.revision, p.record) for n, p in zip(numbers, whole)], count,
                lines[:len(skipped)], lines[len(skipped):])


def read_bank(path):
    blob = path.read_bytes()
    if blob[:4] == patchfile.MAGIC or path.suffix.lower() == ".fm18p":
        return read_patch_file(blob)
    return read_syx(blob)


# ---- from a record to a preset


def safe_name(record):
    """A record's name for the screen and the card: hosted::sanitizeName's rule (deluge/hosted/fm18p_hosted.cpp)."""
    text = record[NAME_FIRST:NAME_FIRST + NAME_BYTES].split(b"\0")[0].decode("latin-1")
    return re.sub(r"[^A-Za-z0-9 _-]", "_", text).strip(" ") or "FM1-8P"


def file_name(number, count, record):
    return "%0*d %s.XML" % (max(2, len(str(count))), number, safe_name(record))


# The same text as the factory presets' (scripts/fm18p-presets.py). The volume a new Deluge synth had until upstream #5583 (40 of 50), centered,
# every effect off; a param that isn't here loads at the Deluge's default. "mode" comes first, then "hostedEngine", which
# makes the engine that "hostedRecord" is for. The oscillators, the envelope and the FM amounts do nothing in the hosted
# engine: they are what a real Deluge plays instead, one plain sine.
PRESET = """<?xml version="1.0" encoding="UTF-8"?>
<sound
	firmwareVersion="c1.4.0"
	earliestCompatibleFirmware="4.1.0-alpha"
	polyphonic="poly"
	voicePriority="1"
	mode="fm"
	hostedEngine="{engine}"
	hostedRecord="{record}"
	hostedSoundRevision="{revision}"
	hostedVoices="{voices}"
	lpfMode="24dB"
	modFXType="none">
	<osc1 type="sine" transpose="0" cents="0" retrigPhase="-1" />
	<osc2 type="sine" transpose="0" cents="0" retrigPhase="-1" />
	<unison num="1" detune="8" />
	<defaultParams
		portamento="0x80000000"
		oscAVolume="0x7FFFFFFF"
		oscBVolume="0x80000000"
		noiseVolume="0x80000000"
		modulator1Amount="0x80000000"
		modulator2Amount="0x80000000"
		carrier1Feedback="0x80000000"
		carrier2Feedback="0x80000000"
		volume="0x4CCCCCA8"
		pan="0x00000000"
		lpfFrequency="0x7FFFFFFF"
		lpfResonance="0x80000000"
		hpfFrequency="0x80000000"
		hpfResonance="0x80000000"
		modFXDepth="0x80000000"
		delayFeedback="0x80000000"
		reverbAmount="0x80000000"
		sampleRateReduction="0x80000000"
		bitCrush="0x80000000"
		waveFold="0x80000000">
		<envelope1 attack="0x80000000" decay="0xE6666654" sustain="0x7FFFFFFF" release="0x80000000" />
	</defaultParams>
</sound>
"""


def preset_xml(record, revision, voices=VOICES):
    """A Deluge synth preset that plays this record, as text."""
    return PRESET.format(engine=ENGINE, record=patchfile.record_hex(record), revision=revision, voices=voices)


def read_preset(path):
    """The record of a preset this tool wrote; Refused says what is wrong with it."""
    try:
        sound = ET.parse(path).getroot()
        if sound.tag != "sound" or (sound.get("mode"), sound.get("hostedEngine")) != (MODE, ENGINE):
            raise Refused("not an FM1-8P preset")
        record = bytes.fromhex(sound.get("hostedRecord", ""))
        int(sound.get("hostedSoundRevision", ""))
        voices = int(sound.get("hostedVoices", ""))
    except (ET.ParseError, ValueError) as e:
        raise Refused("damaged (%s)" % e) from None
    if len(record) < 2 or record[1] != patchfile.REC_VERSION:
        raise Refused("no record of a version known here")
    fault = patchfile.record_fault(record)
    if fault or voices != VOICES:
        raise Refused(fault or "%d voices, not %d" % (voices, VOICES))
    return record


# ---- the commands


def write_presets(bank, folder, force):
    """bank's patches into folder: how many. Refused, with nothing written, if one is there already and not force."""
    texts = {file_name(p.number, bank.count, p.record): preset_xml(p.record, p.revision) for p in bank.patches}
    folder.mkdir(parents=True, exist_ok=True)
    there = {name.upper(): name for name in os.listdir(folder)}  # the card's file system ignores case
    taken = [there[name.upper()] for name in texts if name.upper() in there]
    if taken and not force:
        raise Refused("%d of the presets exist already in %s, such as \"%s\": nothing written (--force replaces them)"
                      % (len(taken), folder, taken[0]))
    for name, text in texts.items():
        with open(folder / there.get(name.upper(), name), "w" if force else "x", encoding="ascii", newline="\n") as f:
            f.write(text)
    return len(texts)


def convert(bank_path, folder, force):
    bank = read_bank(bank_path)
    for line in bank.faults + bank.notes:
        print("%s: %s" % (bank_path, line), file=sys.stderr)
    if not bank.patches:
        raise Refused("no whole patch in it")
    written = write_presets(bank, folder, force)
    print("%s: %d of %d patches written as presets to %s" % (bank_path, written, bank.count, folder))
    return 1 if bank.faults else 0


def check(folder):
    paths = sorted(p for p in folder.iterdir() if p.suffix.upper() == ".XML")
    bad = 0
    for path in paths:
        try:
            read_preset(path)
        except Refused as e:
            bad += 1
            print("%s: %s" % (path, e), file=sys.stderr)
    print("%s: %d of %d presets are whole" % (folder, len(paths) - bad, len(paths)))
    return 1 if bad or not paths else 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("bank", nargs="?", type=pathlib.Path, help="a .syx or .fm18p file")
    ap.add_argument("folder", type=pathlib.Path, help="where the presets go")
    ap.add_argument("--force", action="store_true", help="replace presets that exist already")
    ap.add_argument("--check", action="store_true", help="read FOLDER's presets back instead of writing any")
    a = ap.parse_args(argv)
    if a.check == (a.bank is not None):
        ap.error("--check takes only a folder" if a.check else "a bank and a folder are needed")
    try:
        return check(a.folder) if a.check else convert(a.bank, a.folder, a.force)
    except (Refused, OSError) as e:
        print("fm18p-bank-presets: %s: %s" % (a.folder if a.check else a.bank, e), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
