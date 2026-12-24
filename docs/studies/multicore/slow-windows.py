#!/usr/bin/env python3
"""slow-windows.py <folder>: reads slow-windows.sh's results. Times are microseconds of a window (its song tick, its note starts and its
render), never a share of its length: a window that a song tick cuts to 4 frames costs nearly a whole one."""
import csv, glob, os, sys
C = ("cycles", "instructions", "l1i_miss", "l1d_miss", "l2_miss", "dtlb_miss", "mispredicted")
def q(v, p): v = sorted(v); return v[min(len(v) - 1, int(p * len(v)))]
def mean(v): v = list(v); return sum(v) / max(1, len(v))
def load(path):
    rows = []
    for i, r in enumerate(csv.DictReader(open(path))):
        w = {k: float(x) for k, x in r.items()}
        w["i"] = i; w["us"] = w["tick_us"] + w["notes_us"] + w["render_us"]
        for c in C: w[c] = w["tick_" + c] + w["render_" + c]
        rows.append(w)
    for a, b in zip(rows, rows[1:]): b["after"] = a["frames"]
    rows[0]["after"] = 32
    return rows[100:]  # the first windows are the song's start
def kind(w):
    # A tick is actioned at the start of the window after the one it cut short, or of a whole one when it falls on its edge.
    return "cut short by a tick" if w["frames"] < 32 else "with a tick" if w["after"] < 32 or w["tick_us"] > 20 else "plain"
folder = sys.argv[1]; full = {}
for pace in ("sleep", "spin", "none"):
    runs = [load(p) for p in sorted(glob.glob(os.path.join(folder, pace + "-*.csv")))]
    if not runs: continue
    rows = [w for r in runs for w in r]; held = [w for w in rows if w["switches"]]
    rows = [w for w in rows if not w["switches"]]
    full[pace] = rows
    print(f"\n== {pace}: {len(rows)} windows in {len(runs)} runs; {len(held)} more were preempted and are left out (their worst {max([w['us'] for w in held] or [0]):.0f} us)")
    for k in ("plain", "with a tick", "cut short by a tick"):
        v = [w["us"] for w in rows if kind(w) == k]
        if v: print(f"  {k:20} {len(v):7}: median {q(v,.5):6.0f}  99 % {q(v,.99):6.0f}  99.9 % {q(v,.999):6.0f}  worst {max(v):6.0f} us")
    whole = [w for w in rows if w["frames"] == 32]; cut = q([w["us"] for w in whole], .999)
    slow = [w for w in whole if w["us"] >= cut]; mid = sorted(whole, key=lambda w: w["us"])[len(whole)*45//100:len(whole)*55//100]
    print(f"  the slowest 0.1 % of whole windows ({len(slow)}, from {cut:.0f} us) against the middle tenth; {sum(kind(w) != 'plain' for w in slow)} of them have a tick")
    print(f"    {'':14}{'middle':>10}{'slow':>10}{'more':>10}")
    for c in ("us", "tick_us", "notes_us", "render_us") + C + ("voices",):
        a, b = mean(w[c] for w in mid), mean(w[c] for w in slow); print(f"    {c:14}{a:10.0f}{b:10.0f}{b-a:10.0f}")
    a, b = (mean(w["cycles"] for w in x) / max(1, mean(w["instructions"] for w in x)) for x in (mid, slow))
    extra = mean(w["cycles"] for w in slow) - mean(w["cycles"] for w in mid)
    if extra > 0 and a:
        work = a * (mean(w["instructions"] for w in slow) - mean(w["instructions"] for w in mid))
        print(f"    cycles an instruction: {a:.2f} in the middle, {b:.2f} in the slow. Of the slow ones' extra cycles, more instructions explain {100*work/extra:.0f} %, slower ones {100-100*work/extra:.0f} %")
if len(full) == 3:
    print("\n== What idling costs: plain windows, median / 99.9 % us, cycles an instruction")
    for p in full:
        r = [w for w in full[p] if kind(w) == "plain"]
        print(f"  {p:6} {q([w['us'] for w in r],.5):6.0f} / {q([w['us'] for w in r],.999):6.0f}   {mean(w['cycles'] for w in r)/max(1,mean(w['instructions'] for w in r)):.2f}   l2 misses {mean(w['l2_miss'] for w in r):.0f}")
    print("  sleep over spin: the core idling (its caches emptied, other work on it). spin over none: other causes of the pace itself.")
