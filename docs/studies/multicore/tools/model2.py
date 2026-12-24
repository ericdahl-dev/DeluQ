#!/usr/bin/env python3
"""model2.py TRACE.gz VOICE_SHARE LOAD_PERCENT [runs]: a song's renders on the board with 1, 2 and 3 lanes, the hand-over drawn at random from what
handoff.c measured there (hybrid, one helper on CPU 3, the engine stopped or on; its join is the longest a begun voice was held). As makespan.py scales a trace; a render's first
shared-out sound finds the helper asleep, later ones find it spinning. A voice begun by a helper that is held up is waited for."""
import gzip, sys, random, statistics as st
from collections import defaultdict
path, share, load = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]); random.seed(1)
W = defaultdict(list); windows = []; cur = []; v = []
for line in gzip.open(path, "rt"):
    f = line.split()
    if f[0] == "V": k = (f[1], f[2], f[4], f[5]); W[k].append(int(f[6])); v.append((k, int(f[3])))
    elif f[0] == "S": cur.append(v); v = []
    else: windows.append((int(f[1]), cur)); cur = []; v = []
med = {k: st.median(x) for k, x in W.items()}
us = sum(w for w, _ in windows) / 44100 * 1e6 * load / 100
scale = us * share / sum(med[k] for _, ss in windows for s in ss for k, _ in s); serial = us * (1 - share) / len(windows)
Q = (0, .5, .99, .999, 1)
def draw(q):  # a value between the measured percentiles
    u = random.random(); i = next(i for i in range(4) if u <= Q[i + 1]); return q[i] * (q[i+1] / q[i]) ** ((u - Q[i]) / (Q[i+1] - Q[i]))  # geometric: only these five points are known
T = {"idle": dict(first=(4, 5.9, 8.8, 16.7, 40.7), later=(.05, .1, .1, .1, .6), wake=(2, 3.1, 14.6, 26.9, 38.6), held=(.05, .1, 2, 6, 13)),
     "engine": dict(first=(4, 9.1, 52, 263, 378), later=(.05, .1, .2, 3.9, 18), wake=(2, 3.1, 14.6, 26.9, 38.6), held=(.05, .1, 34, 264, 526))}
MODE = "idle"
def render(ss, n, tails):
    t = serial; first = True
    for s in ss:
        own = [med[k] * scale for k, ty in s if ty in (8, 10, 11, 12)]; c = [med[k] * scale for k, ty in s if ty not in (8, 10, 11, 12)]
        t += sum(own)
        if n == 1 or len(c) < 2: t += sum(c); continue
        m = T[MODE]; q = (lambda x: draw(x)) if tails else (lambda x: x[1])
        wake = q(m["wake"]) if first else 0.1
        free = [wake] + [q(m["first"] if first else m["later"]) for _ in range(n - 1)]; first = False; end = 0
        for j in c:
            i = min(range(n), key=lambda i: free[i]); free[i] += j
            if i: end = max(end, free[i])
        t += max(free[0], end + (q(m["held"]) if end else 0)) + .3
    return t
for MODE, name in (("idle", "engine stopped"), ("engine", "engine on")):
    for n in (1, 2, 3) if MODE == "idle" else (2,):
        r = sorted(render(ss, n, True) for _, ss in windows); L = len(r)
        print(f"{name:15} {n} lanes: mean {sum(r)/L:6.1f}  p99 {r[int(L*.99)]:6.1f}  p99.9 {r[int(L*.999)]:6.1f}  worst {r[-1]:6.1f} us")
