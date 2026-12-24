#!/usr/bin/env python3
"""rolling.py <folder>: reads windows.sh's results. Is there a tail that matters? In microseconds, not shares of a window's own length:
each window, and the rendering of any 128 frames in a row, which is what the engine's ring can absorb (2902 us of sound)."""
import csv, glob, os, sys
RING, RING_US = 128, 128 / 44100 * 1e6
def q(v, p): return v[min(len(v) - 1, int(p * len(v)))]
def rolling(rows):
    """The time spent on every run of 128 frames, one starting at each window, the last window of a run taken in proportion."""
    out, last, us, frames = [], 0, 0.0, 0
    for w, f in rows:
        while last < len(rows) and frames < RING:
            us += rows[last][0]; frames += rows[last][1]; last += 1
        if frames < RING: break
        out.append(us - rows[last - 1][0] * (frames - RING) / rows[last - 1][1])
        us -= w; frames -= f
    return out
def line(name, v, limit=None):
    v = sorted(v); m = q(v, .5)
    print(f"    {name:22} median {m:6.0f}   99 % {q(v,.99):6.0f}   99.9 % {q(v,.999):6.0f} ({q(v,.999)/m:.2f}x)   worst {v[-1]:6.0f} ({v[-1]/m:.2f}x)" + (f"   over {limit:.0f} us: {sum(x > limit for x in v)}" if limit else ""))
    return q(v, .999) / m
found = {}
for lanes in ("1", "solo", "2", "3"):
    windows, runs, held, each = [], [], 0, []
    for path in sorted(glob.glob(os.path.join(sys.argv[1], f"lanes-{lanes}-*.csv"))):
        rows = [(float(r["tick_us"]) + float(r["notes_us"]) + float(r["render_us"]), int(r["frames"]), int(r["switches"])) for r in csv.DictReader(open(path))][100:]
        held += sum(s > 0 for *_, s in rows); rows = [(u, f) for u, f, _ in rows]
        windows += rows; r = rolling(rows); runs += r; each.append(max(r))
    if not windows: continue
    print(f"\n== DELUQ_LANES={lanes}: {len(windows)} windows, {held} of them preempted (left in)")
    line("whole windows", [u for u, f in windows if f == 32])
    short = [u for u, f in windows if f < 32]
    if short: line("cut short by a tick", short)
    found[lanes] = line("any 128 frames", runs, RING_US), max(runs), sum(u for u, _ in windows) / sum(f for _, f in windows) * 0.0441 * 100
    print(f"    each round's worst 128 frames: {', '.join(f'{x:.0f}' for x in each)} us")
if "1" in found:
    print("\n== Against upstream's code (1 lane)")
    for lanes, (tail, worst, load) in found.items():
        print(f"  {lanes:5} mean {load:5.1f} % of real time ({found['1'][2]/load:.2f}x)   worst 128 frames {worst:5.0f} us ({found['1'][1]/worst:.2f}x)")
    tail = found["1"][0]
    print(f"\nUpstream's 99.9 % of any 128 frames is {tail:.2f} times its median: " + ("no tail to hunt (under 1.5)." if tail < 1.5 else "a tail: run slow-windows.sh."))
