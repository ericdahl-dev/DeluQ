#!/usr/bin/env python3
"""clip-compare.py: what differs between two audio clips, in plain words. Stdlib only; run with python3 -I.

  clip-compare.py <old.wav> <new.wav> [--json]
  clip-compare.py --selftest

Says whether they are the same to the bit; if not, how far one is moved against the other (looked for up to 2048 samples each
way; a held tone fits at every whole wave, so there it can be out by some), what only one of them has at its start or end,
where they differ and by how many dB, the clicks that only one of them has, and how the loudness and the tone (by octave bands) differ in the places where the clips do. Judges nothing: a smaller
number isn't a better sound. WAV, PCM of 16, 24 or 32 bits or 32-bit float. Times are the old one's.

  Level        of the stretch that both have, and of the loudest channel; each channel's own if they don't change alike.
  Difference   RMS and peak of new minus old, in dB against the old clip's. Under -60 dB is mostly not heard.
  Click        a millisecond whose sharpest bend (second difference of the samples) is CLICK times that of the milliseconds round
               it, and above -66 dBFS. A drum's own attack counts as one too, so only those are named that are
               6 dB sharper in one clip than in the same channel of the other, beyond what the whole channel is louder.
Exit status: 0 the same to the bit, 1 they differ, 2 they can't be compared.
"""
import array
import cmath
import json
import math
import operator
import pathlib
import random
import sys
import traceback

FLOOR = -200.0
WINDOW = 0.05     # s: the differences are found in pieces of this length
HEARD = -60.0     # dB: a piece differs if its difference is above this, against the old clip's loudest piece
JOIN = 0.25       # s: places nearer to each other than this are named as one
SHIFT = 2048      # samples to look for a shift in, each way
CLICK = 8.0
CLICK_LEAST = 10 ** (-66 / 20)
SAME_CLICK = 0.004  # s
CLICK_GONE = 6.0  # dB: a click is one clip's alone if the other is softer there by this
OFFSET = 0.001    # a constant offset (DC) that changes by this is named
FFT = 4096


class Problem(Exception):
    pass


def db(value):
    return max(20 * math.log10(value), FLOOR) if value > 0 else FLOOR


def read_wav(path):
    """The rate, and each channel's samples, -1 to 1."""
    try:
        data = pathlib.Path(path).read_bytes()
    except OSError as error:
        raise Problem(f"{path}: {error.strerror}")
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise Problem(f"{path}: not a WAV file")
    at, kind, channels, rate, bits = 12, 0, 0, 0, 0
    while at + 8 <= len(data):
        tag, size = data[at:at + 4], int.from_bytes(data[at + 4:at + 8], "little")
        body = data[at + 8:at + 8 + size]
        if tag == b"fmt ":
            kind, channels = int.from_bytes(body[:2], "little"), int.from_bytes(body[2:4], "little")
            rate, bits = int.from_bytes(body[4:8], "little"), int.from_bytes(body[14:16], "little")
            if kind == 0xFFFE and len(body) >= 26:
                kind = int.from_bytes(body[24:26], "little")
        elif tag == b"data":
            if channels == 0 or rate == 0:
                raise Problem(f"{path}: no format before its samples")
            body = body[:len(body) - len(body) % (channels * bits // 8 or 1)]
            if (kind, bits) == (3, 32):
                numbers, scale = array.array("f", body), 1.0
            elif (kind, bits) == (1, 16):
                numbers, scale = array.array("h", body), 2.0 ** -15
            elif (kind, bits) == (1, 32):
                numbers, scale = array.array("i", body), 2.0 ** -31
            elif (kind, bits) == (1, 24):
                wide = bytearray(len(body) // 3 * 4)
                for i in range(3):
                    wide[i + 1::4] = body[i::3]
                numbers, scale = array.array("i", bytes(wide)), 2.0 ** -31
            else:
                raise Problem(f"{path}: format {kind} of {bits} bits")
            if sys.byteorder == "big":
                numbers.byteswap()
            if not numbers:
                break
            if kind == 3:
                wrong = [i for i, x in enumerate(numbers) if not math.isfinite(x)]
                if wrong:
                    raise Problem(f"{path}: {len(wrong)} samples are not a number or infinite, the first at "
                                  f"{wrong[0] // channels / rate:.3f} s")
            return rate, [array.array("d", map(scale.__mul__, numbers[c::channels])) for c in range(channels)]
        at += 8 + size + size % 2
    raise Problem(f"{path}: no samples")


def rms(samples):
    return math.sqrt(math.fsum(x * x for x in samples) / len(samples)) if samples else 0.0


def find_shift(old, new):
    """How many samples later the new one is: where the old one's loudest piece fits best, at whatever level. 0 if none fits
    clearly better."""
    size = min(8192, len(old), len(new))
    if size < 256:
        return 0
    at = max(range(0, min(len(old), len(new)) - size + 1, size // 2), key=lambda i: rms(old[i:i + size]))
    piece = old[at:at + size]
    nothing = array.array("d", bytes(8 * SHIFT))
    around = nothing + new[max(at - SHIFT, 0):at + size + SHIFT] + nothing  # a clip may begin or end within the piece
    begin = SHIFT + min(at, SHIFT)

    def misfit(shift, step):
        """What is left of the piece without the other, at the level that fits best."""
        mine, other = piece[::step], around[begin + shift:begin + shift + size:step]
        whole, power = sum(map(operator.mul, mine, mine)), sum(map(operator.mul, other, other))
        alike = sum(map(operator.mul, mine, other))
        left = whole - alike * alike / power if power else whole
        if alike < 0 and (shift or left > whole / 1000):  # upside down only in place, and wholly: a tone is at each half wave
            return whole
        return left
    here = misfit(0, 1)
    if here <= 1e-6 * sum(map(operator.mul, piece, piece)):
        return 0
    # Every shift by a part of the samples, then the best few by all of them
    some = sorted(range(-SHIFT, SHIFT + 1), key=lambda s: misfit(s, 16))[:96]
    fits = {s: misfit(s, 1) for s in some}
    best = min(fits, key=fits.get)
    if fits[best] >= here / 4:
        return 0
    # A held tone fits about as well at every whole wave: then the nearest
    return min((s for s in fits if s == best or (fits[s] <= 1.5 * fits[best] and fits[s] < min(misfit(s - 1, 1), misfit(s + 1, 1)))), key=abs)


def clicks(channel, rate):
    """{millisecond: how sharp}"""
    step = max(rate // 1000, 8)
    bends = [abs(channel[i - 1] - 2 * channel[i] + channel[i + 1]) for i in range(1, len(channel) - 1)]
    sharpest = [max(bends[i:i + step]) for i in range(0, len(bends) - step + 1, step)]
    found = {}
    for i, here in enumerate(sharpest):
        if here < CLICK_LEAST:
            continue
        # Nearest two left out: a click lies across two. The louder side counts, so a note's start after silence does too
        # only if it is sharper than what follows it.
        sides = [sorted(side) for side in (sharpest[max(i - 22, 0):max(i - 1, 0)], sharpest[i + 2:i + 23]) if len(side) >= 5]
        if sides and here > CLICK * max(side[len(side) // 2] for side in sides):
            found[i * step / rate] = here
    return found


def spectrum(samples):
    """Power in each bin of a window of FFT samples."""
    data = [x * (0.5 - 0.5 * math.cos(2 * math.pi * i / FFT)) for i, x in enumerate(samples)]
    data += [0.0] * (FFT - len(data))

    def fft(values):
        size = len(values)
        if size == 1:
            return values
        even, odd = fft(values[::2]), fft(values[1::2])
        turned = [cmath.exp(-2j * math.pi * k / size) * odd[k] for k in range(size // 2)]
        return [e + t for e, t in zip(even, turned)] + [e - t for e, t in zip(even, turned)]
    return [abs(x) ** 2 for x in fft(data)[:FFT // 2]]


BANDS = [(0, 60), (60, 125), (125, 250), (250, 500), (500, 1000), (1000, 2000), (2000, 4000), (4000, 8000), (8000, 24000)]


def tone(channels, start, end, rate):
    """The level of each band between two samples, in dB, and the strongest frequency."""
    total = [0.0] * (FFT // 2)
    if end - start < FFT:  # a short place goes in the middle of the window, whose ends count for nothing
        start = max(min((start + end - FFT) // 2, len(channels[0]) - FFT), 0)
        end = start + FFT
    pieces = list(range(start, max(end - FFT, start) + 1, FFT // 2))
    for at in pieces[::max(len(pieces) // 24, 1)]:
        for channel in channels:
            for i, power in enumerate(spectrum(channel[at:at + FFT])):
                total[i] += power
    width = rate / FFT
    top = max(range(int(20 / width) + 1, FFT // 2 - 1), key=lambda i: total[i])
    a, b, c = (math.log(total[i] + 1e-30) for i in (top - 1, top, top + 1))
    bend = a - 2 * b + c
    nudge = 0.5 * (a - c) / bend if bend else 0
    strongest = (top + max(-0.5, min(0.5, nudge))) * width  # no more than half a bin: at the edge it may be no peak
    return [db(math.sqrt(sum(total[int(low / width) + (low > 0):int(high / width) + 1]))) for low, high in BANDS], strongest


def compare(old_path, new_path):
    (rate, old), (new_rate, new) = read_wav(old_path), read_wav(new_path)
    if rate != new_rate:
        raise Problem(f"rates differ: {rate} and {new_rate} Hz")
    if len(old) != len(new):
        raise Problem(f"channels differ: {len(old)} and {len(new)}")
    result = {"rate": rate, "channels": len(old), "seconds": [len(old[0]) / rate, len(new[0]) / rate], "same": old == new}
    if result["same"]:
        return result
    loudest = max(range(len(old)), key=lambda c: rms(old[c]))
    shift = find_shift(old[loudest], new[loudest])
    begins = max(-shift, 0), max(shift, 0)
    length = min(len(old[0]) - begins[0], len(new[0]) - begins[1])
    if length < FFT:
        raise Problem(f"too short to compare: both have only {max(length, 0)} samples, and it takes {FFT}")
    result["only_one_has"] = [
        {"clip": name, "end": end, "seconds": len(part[0]) / rate, "peak_db": db(max(max(map(abs, c)) for c in part))}
        for name, one, begin in zip(("old", "new"), (old, new), begins)
        for end, part in (("first", [c[:begin] for c in one]), ("last", [c[begin + length:] for c in one])) if part[0]]
    old, new = ([c[begin:begin + length] for c in one] for one, begin in zip((old, new), begins))
    offset = begins[0] / rate  # what the old one's time is at the start of the stretch that both have
    changed = [array.array("d", map(operator.sub, b, a)) for a, b in zip(old, new)]
    each = [[db(rms(a)), db(rms(b))] for a, b in zip(old, new)]
    result.update(shift=shift, level_db=[max(levels) for levels in zip(*each)], channel_level_db=each,
                  peak_db=[db(max(max(map(abs, c)) for c in one)) for one in (old, new)],
                  upside_down=[c + 1 for c, (a, b) in enumerate(zip(old, new))
                               if sum(map(operator.mul, a, b)) < -0.999 * length * rms(a) * rms(b)],
                  offset=[[math.fsum(a) / length, math.fsum(b) / length] for a, b in zip(old, new)],
                  first=next((offset + i / rate for i in range(length) if any(c[i] for c in changed)), None))
    silent = result["level_db"][0] <= FLOOR
    result.update(difference_db=None if silent else db(max(map(rms, changed))) - result["level_db"][0],
                  difference_peak_db=None if silent else db(max(max(map(abs, c)) for c in changed)) - result["peak_db"][0])

    piece = int(WINDOW * rate)
    starts = range(0, length, piece)
    levels = [max(rms(c[i:i + piece]) for c in old) for i in starts]
    loudest = max(levels) or 1.0
    apart = [db(max(rms(c[i:i + piece]) for c in changed) / loudest) for i in starts]
    places = []
    for i, value in enumerate(apart):
        if value > HEARD:
            if places and (i - places[-1][1]) * WINDOW <= JOIN:
                places[-1][1] = i + 1
            else:
                places.append([i, i + 1])
    result["places"] = []
    for first, last in places:
        start, end = first * piece, min(last * piece, length)
        (before, was), (after, now) = tone(old, start, end, rate), tone(new, start, end, rate)
        top = max(*before, *after)
        quiet = min(max(rms(c[start:end]) for c in one) for one in (old, new)) < 10 ** (-80 / 20)
        result["places"].append({
            "from": offset + start / rate, "to": offset + end / rate, "difference_db": None if silent else max(apart[first:last]),
            "level_db": [db(max(rms(c[start:end]) for c in one)) for one in (old, new)],
            "strongest_hz": None if quiet else [was, now],
            "bands": [] if quiet else [[low, high, b - a] for (low, high), a, b in zip(BANDS, before, after)
                      if max(a, b) > top - 50 and abs(b - a) >= 1]})

    # The sharpest bend near each click of one, in the other: where a click went, it is much smaller
    def sharpest(c, at):
        near = SAME_CLICK * rate
        low, high = max(int(at * rate - near), 1), min(int(at * rate + near) + max(rate // 1000, 8), length - 1)
        return db(max((abs(c[i - 1] - 2 * c[i] + c[i + 1]) for i in range(low, high)), default=0))
    result["clicks"] = []
    for which, (one, others) in enumerate(((old, new), (new, old))):
        alone = []
        for channel, other, levels in zip(one, others, each):
            louder = max(levels[which] - levels[1 - which], 0)
            for at, size in clicks(channel, rate).items():
                there = sharpest(other, at)
                if db(size) - there - louder >= CLICK_GONE:
                    alone.append([offset + at, db(size), there])
        kept = []
        for click in sorted(alone):
            if not kept or click[0] - kept[-1][0] > SAME_CLICK:
                kept.append(click)
            elif click[1] > kept[-1][1]:
                kept[-1] = click
        result["clicks"].append(kept)
    return result


def words(r):
    def level(value):
        return "silent" if value <= FLOOR else f"{value:.1f}"

    lines = [f"{r['seconds'][0]:.2f} s and {r['seconds'][1]:.2f} s, {r['rate']} Hz, {r['channels']} channel(s)"]
    if r["same"]:
        return lines + ["THE SAME, to the bit."]
    if r["shift"]:
        lines.append(f"The new one is {abs(r['shift'])} samples ({abs(r['shift']) * 1000 / r['rate']:.2f} ms) "
                     f"{'later' if r['shift'] > 0 else 'earlier'}; the rest is with that taken out.")
    else:
        lines.append(f"Timing: no shift found (looked {SHIFT} samples, {SHIFT * 1000 / r['rate']:.0f} ms, each way).")
    for part in r["only_one_has"]:
        lines.append(f"Only the {part['clip']} one has its {part['end']} {part['seconds']:.3f} s, left out below: "
                     + ("silent." if part["peak_db"] <= FLOOR else f"peak {part['peak_db']:.1f} dBFS."))
    if r["first"] is None:
        return lines + ["Apart from that they are the same."]
    lines.append(f"Level: {level(r['level_db'][0])} -> {level(r['level_db'][1])} dBFS RMS, peak {level(r['peak_db'][0])} -> {level(r['peak_db'][1])}.")
    changes = [b - a for a, b in r["channel_level_db"]]
    if max(changes) - min(changes) >= 0.1:
        lines.append("  by channel: " + ", ".join(f"{c}: {level(a)} -> {level(b)}" for c, (a, b) in enumerate(r["channel_level_db"], 1)))
    for c in r["upside_down"]:
        lines.append(f"Channel {c} is upside down in the new one (its polarity is flipped).")
    for c, (a, b) in enumerate(r["offset"], 1):
        if abs(b - a) >= OFFSET:
            lines.append(f"Channel {c} has another constant offset (DC): {a:+.4f} -> {b:+.4f} of full scale.")
    if r["difference_db"] is not None:
        lines.append(f"Difference: {r['difference_db']:.1f} dB RMS, {r['difference_peak_db']:.1f} dB peak, against the old one. First at {r['first']:.3f} s.")
    if not r["places"]:
        lines.append(f"No piece of {WINDOW * 1000:.0f} ms differs by more than {HEARD:.0f} dB.")
    for p in r["places"]:
        a, b = p["level_db"]
        text = f"  {p['from']:.2f} to {p['to']:.2f} s: "
        if p["difference_db"] is not None:
            text += f"differs by {p['difference_db']:.0f} dB at most; "
        text += f"level {level(a)} -> {level(b)} dB" + (f" ({b - a:+.1f})" if min(a, b) > FLOOR else "")
        if p["strongest_hz"]:
            was, now = p["strongest_hz"]
            cents = 1200 * math.log2(now / was) if was > 0 and now > 0 else 0
            text += f"; strongest {was:.1f} -> {now:.1f} Hz ({cents / 100:+.2f} semitones)" if abs(cents) > 15 else f"; strongest {was:.0f} Hz in both"
        lines.append(text)
        if p["bands"]:
            lines.append("    tone: " + ", ".join(f"{low}-{high} Hz {d:+.1f} dB" for low, high, d in p["bands"]))
    for name, mine in zip(("old", "new"), r["clicks"]):
        most = sorted(sorted(mine, key=lambda click: -click[1])[:20])
        listed = ", ".join(f"{at:.3f} s ({size:.0f} dB, {other:.0f} in the other)" for at, size, other in most)
        lines.append(f"Clicks only in the {name} one, or {CLICK_GONE:.0f} dB sharper there: {len(mine)}" + (", the sharpest 20" if len(mine) > 20 else "") + (f": {listed}" if mine else ""))
    return lines


def selftest():
    import contextlib
    import io
    import struct
    import tempfile
    rate = 44100
    failed = []

    def check(name, test):
        """test returns None if it is right, or what it found."""
        try:
            wrong = test()
        except Exception as error:
            wrong = repr(error)
        if wrong is not None:
            failed.append(name)
            print(f"FAILED: {name}: {wrong}", file=sys.stderr)

    def write(path, channels, kind=1, bits=16, extensible=False, chunk=b""):
        pack = (lambda x: struct.pack("<f", x)) if kind == 3 else (
            lambda x: max(-1 << bits - 1, min((1 << bits - 1) - 1, round(x * (1 << bits - 1)))).to_bytes(bits // 8, "little", signed=True))
        body = b"".join(pack(x) for frame in zip(*channels) for x in frame)
        frame = len(channels) * bits // 8
        form = struct.pack("<HHIIHH", 0xFFFE if extensible else kind, len(channels), rate, rate * frame, frame, bits)
        if extensible:
            form += struct.pack("<HHIH", 22, bits, 0, kind) + bytes.fromhex("000000001000800000aa00389b71")
        data = b"WAVE"
        for tag, content in ((b"LIST", chunk), (b"fmt ", form), (b"data", body)):
            if content or tag == b"data":
                data += tag + struct.pack("<I", len(content)) + content + bytes(len(content) % 2)
        pathlib.Path(path).write_bytes(b"RIFF" + struct.pack("<I", len(data)) + data)
    random.seed(1)

    def sine(hz, seconds, level=0.3):
        return [level * math.sin(2 * math.pi * hz * i / rate) for i in range(int(seconds * rate))]

    def with_click(samples, at, size):
        return [x + (size * math.exp(-(i - at) / 60) if i >= at else 0) for i, x in enumerate(samples)]
    base = sine(220, 1)
    noisy = [x + random.uniform(-0.1, 0.1) for x in base]
    sweep = [0.3 * math.sin(2 * math.pi * (100 + 400 * i / rate) * i / rate) for i in range(rate)]
    clicked = with_click(base, 20000, 0.1)
    drum = [0.8 * math.exp(-i / 3000) * math.sin(2 * math.pi * 60 * i / rate + 0.5) for i in range(30000)]
    silence = [0.0] * len(base)
    bad = base[:]
    bad[4410] = math.nan
    real = {"kind": 3, "bits": 32}
    with tempfile.TemporaryDirectory() as folder:
        a_wav, b_wav = folder + "/a.wav", folder + "/b.wav"

        def of(a, b, how_a={}, how_b={}):
            """Compared, a list of samples being both channels."""
            write(a_wav, a if isinstance(a[0], list) else [a, a], **how_a)
            write(b_wav, b if isinstance(b[0], list) else [b, b], **how_b)
            return compare(a_wav, b_wav)

        def expect(name, a, b, right, **how):
            def test():
                r = of(a, b, **how)
                text = "\n".join(words(r))
                return None if right(r, text) else text
            check(name, test)

        def refuse(name, a, b, why, **how):
            def test():
                try:
                    of(a, b, **how)
                except Problem as problem:
                    return None if why in str(problem) else str(problem)
                return "not refused"
            check(name, test)

        expect("the same", base, base, lambda r, t: r["same"])
        expect("later", noisy, [0.0] * 37 + noisy, lambda r, t: r["shift"] == 37 and r["first"] is None)
        expect("earlier", [0.0] * 37 + noisy, noisy, lambda r, t: r["shift"] == -37 and r["first"] is None)
        expect("a click that went", clicked, base, lambda r, t: [len(c) for c in r["clicks"]] == [1, 0]
               and abs(r["clicks"][0][0][0] - 20000 / rate) < 0.002
               and len(r["places"]) == 1 and r["places"][0]["from"] <= 20000 / rate <= r["places"][0]["to"])
        expect("half as loud", base, [x * 0.5 for x in base],
               lambda r, t: abs(r["level_db"][1] - r["level_db"][0] + 6.02) < 0.01 and r["clicks"] == [[], []])

        def pitch(r, t):
            was, now = r["places"][0]["strongest_hz"]
            return abs(1200 * math.log2(now / was) - 600) < 15
        expect("another pitch", base, sine(220 * 2 ** 0.5, 1), pitch)

        # The formats
        same = lambda r, t: r["same"]
        expect("24 bits, extensible, a chunk of odd length", noisy, noisy, same,
               how_a={"bits": 24}, how_b={"bits": 24, "extensible": True, "chunk": b"odd"})
        expect("float, extensible, mono", [noisy], [noisy], same, how_a=real, how_b={**real, "extensible": True})
        refuse("not a number", base, bad, "2 samples are not a number or infinite, the first at 0.100 s", how_a=real, how_b=real)
        refuse("no samples", [[]], [[]], "no samples")
        refuse("too short", noisy[:3000], base[:3000], "only 3000 samples, and it takes 4096")

        # Shifts, and what only one has
        expect("a drum at the very start, earlier", [0.0] * 37 + drum, drum, lambda r, t: r["shift"] == -37 and r["first"] is None)
        expect("later and softer", noisy, [0.0] * 50 + [x * 0.4 for x in noisy], lambda r, t: r["shift"] == 50)
        expect("the left channel silent, the right one later", [silence, noisy], [silence, ([0.0] * 37 + noisy)[:len(noisy)]],
               lambda r, t: r["shift"] == 37)
        expect("a start cut off", noisy, noisy[500:], lambda r, t: r["shift"] == -500 and r["first"] is None
               and "Only the old one has its first 0.011 s, left out below: peak -" in t)
        expect("a burst put before", noisy, [0.9] * 500 + noisy, lambda r, t: "Only the new one has its first 0.011 s, left out below: peak -0.9" in t)
        expect("a longer one", noisy, noisy + noisy, lambda r, t: "Only the new one has its last 1.000 s, left out below: peak -" in t)
        expect("a longer one, silent there, is as loud", noisy, [x * 0.5 for x in noisy] + silence * 2,
               lambda r, t: abs(r["level_db"][1] - r["level_db"][0] + 6.02) < 0.01 and "last 2.000 s, left out below: silent" in t)
        expect("moved too far to be found", noisy, [0.0] * 3000 + noisy, lambda r, t: "no shift found (looked 2048 samples, 46 ms, each way)" in t)
        expect("times are the old one's", [0.0] * 1900 + with_click(sweep, 20000, 0.5), sweep, lambda r, t: r["shift"] == -1900
               and abs(r["clicks"][0][0][0] - 21900 / rate) < 0.002 and abs(r["first"] - 21900 / rate) < 0.001
               and r["places"][0]["from"] <= 21900 / rate <= r["places"][0]["to"])

        # Levels
        tone_of_200 = sine(rate / 200, 1)
        rough = lambda samples: [x + random.uniform(-0.002, 0.002) for x in samples]
        expect("a held tone later: the nearest of the waves that fit", rough(tone_of_200), rough(sine(rate / 200, 1.1)[170:170 + rate]),
               lambda r, t: r["shift"] == 30)
        expect("upside down", base, [-x for x in base], lambda r, t: r["shift"] == 0 and "Channel 2 is upside down" in t)
        expect("noise upside down in one channel", [noisy, noisy], [noisy, [-x for x in noisy]],
               lambda r, t: r["shift"] == 0 and "Channel 2 is upside down" in t and "Channel 1" not in t)
        expect("one channel louder", [noisy, [x * 0.25 for x in noisy]], [noisy, [x * 0.5 for x in noisy]],
               lambda r, t: "by channel: 1: -13.2 -> -13.2, 2: -25.2 -> -19.2" in t)
        expect("a constant offset", base, [x + 0.02 for x in base], lambda r, t: "constant offset (DC): +0.0000 -> +0.0200" in t)
        expect("silence, then sound", silence, base, lambda r, t: "Level: silent -> -13.5" in t and "semitones" not in t
               and "Difference" not in t and "tone:" not in t)
        expect("sound, then silence", base, silence, lambda r, t: "Level: -13.5 -> silent" in t and "semitones" not in t and "tone:" not in t)

        # Clicks
        # As the kicks of a ducked bass: the new one has a small click of its own where the old one's large one was
        expect("a click that got smaller", with_click(base, 20000, 0.3), with_click(base, 20000, 0.02),
               lambda r, t: [len(c) for c in r["clicks"]] == [1, 0])
        expect("a click that went on the left, while the right has one in both", [clicked, clicked], [base, clicked],
               lambda r, t: [len(c) for c in r["clicks"]] == [1, 0])
        expect("a softer clip's clicks didn't go", clicked, [x * 0.4 for x in clicked], lambda r, t: r["clicks"] == [[], []])
        expect("a click at the start of its place still counts in the tone", with_click(base, 4410, 0.1), base,
               lambda r, t: any(low == 2000 and change < -20 for low, high, change in r["places"][0]["bands"]))

        many = base
        for i in range(25):
            many = with_click(many, 2000 + 1500 * i, 0.3 if i == 24 else 0.02)
        expect("the sharpest of many clicks is listed", many, base,
               lambda r, t: len(r["clicks"][0]) == 25 and "25, the sharpest 20: " in t and f"{38000 / rate:.2f}" in t)

        def status(*arguments):
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                return main(list(arguments))

        def statuses():
            write(a_wav, [base])
            write(b_wav, [noisy])
            pathlib.Path(folder + "/text.wav").write_text("no sound")
            found = [status(a_wav, a_wav), status(a_wav, b_wav), status(a_wav, folder + "/text.wav"), status(a_wav, folder + "/none.wav")]
            return None if found == [0, 1, 2, 2] else found
        check("exit status", statuses)
    print(f"clip-compare: self-test {f'FAILED ({len(failed)})' if failed else 'passed'}")
    return 1 if failed else 0


def main(arguments):
    if arguments == ["--selftest"]:
        return selftest()
    paths = [a for a in arguments if a != "--json"]
    if len(paths) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        result = compare(*paths)
    except Problem as problem:
        print(f"clip-compare: {problem}", file=sys.stderr)
        return 2
    except Exception:  # Python's own exit status would be 1: they differ
        traceback.print_exc()
        return 2
    print(json.dumps(result) if "--json" in arguments else "\n".join(words(result)))
    return 0 if result["same"] else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
