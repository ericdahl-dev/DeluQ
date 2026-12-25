#!/usr/bin/env python3
"""hardware-compare.py: DeluQ's exports of a song's clips against a real Deluge's recordings of the same clips.
docs/benchmarks/hardware-compare.md says how it is done and what the figures mean. Stdlib only; run with python3 -I.

  hardware-compare.py <expected.tsv> <recordings> <exports>
      a row for each clip, and whether it is as expected. <recordings>/<song>/device/<clip>.WAV and
      <exports>/<song>/<clip>.WAV, 24-bit PCM. An export's name may have "_<n>BPM_<key>" in it, which 1.2.1 didn't write.

Expected (a TSV, # starts a comment): song, clip, whether it is exported with the song's effects (yes or no, for
hardware-compare.sh), difference in dB (at most; - if it says nothing),
level in dB (how far from the recording's, at most), and why.
A clip's first render (32 samples) is judged apart: "first 32 samples differ" beside the verdict, which it doesn't change.
Exit status: 0 if every clip is as expected, 1 if not, 2 if something is missing or can't be read.
"""
import array
import math
import pathlib
import re
import sys

RATE = 44100
SEARCH = 128  # samples either way: exports start up to a render or two apart
START = 32  # samples: a render, at a clip's start, compared on its own (compare())
SAME = -140.0  # what "no difference" is shown as
BETTER = 12.0  # dB under what is expected: the reason given may no longer hold


class Problem(Exception):
    pass


def read_wav(path):
    """The WAV's samples, its channels made one, as 24-bit integers (the sum of the channels over their number)."""
    data = pathlib.Path(path).read_bytes()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise Problem(f"{path}: not a WAV file")
    at, channels, bits = 12, 0, 0
    while at + 8 <= len(data):
        tag, size = data[at:at + 4], int.from_bytes(data[at + 4:at + 8], "little")
        if tag == b"fmt ":
            channels, bits = int.from_bytes(data[at + 10:at + 12], "little"), int.from_bytes(data[at + 22:at + 24], "little")
        elif tag == b"data":
            if bits != 24 or channels not in (1, 2):
                raise Problem(f"{path}: {bits} bits, {channels} channels; expected 24 bits, 1 or 2")
            body = data[at + 8:at + 8 + size]
            body = body[:len(body) // (3 * channels) * 3 * channels]
            wide = bytearray(len(body) // 3 * 4)  # each sample in the top three bytes of 32 bits, for its sign
            wide[1::4], wide[2::4], wide[3::4] = body[0::3], body[1::3], body[2::3]
            samples = array.array("i", bytes(wide))
            if sys.byteorder == "big":
                samples.byteswap()
            if channels == 1:
                return [s >> 8 for s in samples]
            return [((l >> 8) + (r >> 8)) / 2 for l, r in zip(samples[0::2], samples[1::2])]
        at += 8 + size + (size & 1)
    raise Problem(f"{path}: no audio in it")


def power(samples):
    return math.fsum(s * s for s in samples) / max(len(samples), 1)


def db(ratio_of_powers):
    return 10 * math.log10(ratio_of_powers) if ratio_of_powers > 0 else SAME


def lag_of(recording, export):
    """How many samples later the export has the recording's sound: where the two differ least over a tenth of a second
    from the recording's first sound. A steady tone fits again a cycle on, so a longer way off must fit clearly better."""
    recording, export = [0] * SEARCH + recording, [0] * SEARCH + export  # so an export can also be ahead
    start = next((i for i, s in enumerate(recording) if s), SEARCH)
    length = min(RATE // 10, len(recording) - start)
    part = recording[start:start + length]
    export = export + [0] * (start + SEARCH + length - len(export))
    best = None
    for lag in sorted(range(-SEARCH, SEARCH + 1), key=abs):
        other = export[start + lag:start + lag + length]
        off = sum((a - b) * (a - b) for a, b in zip(part, other))
        if best is None or off < 0.9 * best[0]:
            best = (off, lag)
    return best[1]


def compare(recording, export):
    """(difference, level, share of samples the same, start): the difference's power against the recording's and the
    export's against it, in dB, from the first sound to the recording's last, with the two lined up. The first render is
    left out of those and is the last figure, its own difference against the clip's level: a clip already sounding as its
    file starts has as much of it as the recorder caught (the Deluge's Freeverb clip: one sample, then 31 missing), and
    that one sample would be the whole quiet clip's difference."""
    if not any(recording):
        raise Problem("the recording is silent")
    lag = lag_of(recording, export)
    a, b = (recording[-lag:], export) if lag < 0 else (recording, export[lag:])
    last = max(i for i, s in enumerate(a) if s) + 1
    b = b[:last] + [0] * (last - len(b))
    a = a[:last]
    off = [x - y for x, y in zip(a, b)]
    rest = START if any(a[START:]) else 0  # all of a clip that is no longer than a render
    here = power(a[rest:])
    return (max(db(power(off[rest:]) / here), SAME), max(db(power(b[rest:]) / here), SAME),
            sum(1 for d in off[rest:] if d == 0) / (last - rest), max(db(power(off[:START]) / here), SAME))


def read_expected(path):
    rows = []
    for number, line in enumerate(pathlib.Path(path).read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        cells = line.split("\t")
        if len(cells) != 6 or cells[2] not in ("yes", "no"):
            raise Problem(f"{path}:{number}: expected 6 columns: song, clip, yes or no, difference, level, why")
        try:
            rows.append({"song": cells[0], "clip": cells[1], "difference": None if cells[3] == "-" else float(cells[3]), "level": float(cells[4]),
                         "why": cells[5]})
        except ValueError as error:
            raise Problem(f"{path}:{number}: {error}") from None
    if not rows:
        raise Problem(f"{path}: no clips in it")
    return rows


def export_of(folder, clip):
    """The export of this clip: <kind and name>_<number>.WAV, with or without the tempo and key 1.3 on writes in it."""
    name, number = clip.rsplit("_", 1)
    wanted = re.compile(re.escape(name) + r"(_\d+BPM_[^_]+)?_" + re.escape(number) + r"\.WAV", re.IGNORECASE)
    found = [p for p in sorted(folder.glob("*")) if wanted.fullmatch(p.name)] if folder.is_dir() else []
    if len(found) != 1:
        raise Problem(f"{folder}: {len(found)} exports of {clip}, expected 1")
    return found[0]


def verdict(row, difference, level):
    if abs(level) > row["level"]:
        return "LEVEL OFF"
    if row["difference"] is not None and difference > row["difference"]:
        return "DIFFERS MORE"
    if row["difference"] is not None and difference < row["difference"] - BETTER and difference > SAME:
        return "closer than expected: see its reason"
    return "as expected"


def run_compare(expected, recordings, exports):
    rows = read_expected(expected)
    recordings, exports = pathlib.Path(recordings), pathlib.Path(exports)
    off = 0
    print("| Song | Clip | Difference, dB | Level, dB | Samples the same | | Why it differs |")
    print("|---|---|---|---|---|---|---|")
    for row in rows:
        try:
            recording = read_wav(recordings / row["song"] / "device" / (row["clip"] + ".WAV"))
            difference, level, same, start = compare(recording, read_wav(export_of(exports / row["song"], row["clip"])))
        except Problem as problem:
            raise Problem(f"{row['song']}, {row['clip']}: {problem}") from None
        except OSError as problem:
            raise Problem(str(problem)) from None
        says = verdict(row, difference, level)
        off += says.isupper()
        if row["difference"] is not None and start > row["difference"]:
            says += f"; first {START} samples differ, {start:.1f} dB"
        shown = "none" if difference <= SAME else f"{difference:.1f}"
        print(f"| {row['song']} | {row['clip']} | {shown} | {level:+.2f} | {100 * same:.0f} % | {says} | {row['why']} |")
    print(f"\n{len(rows)} clips, {off} not as expected")
    return 1 if off else 0


def main(arguments):
    try:
        if len(arguments) == 3:
            return run_compare(*arguments)
    except (Problem, OSError) as problem:
        print(f"hardware-compare.py: {problem}", file=sys.stderr)
        return 2
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
