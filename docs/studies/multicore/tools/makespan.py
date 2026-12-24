#!/usr/bin/env python3
"""makespan.py TRACE.gz VOICE_SHARE LOAD_PERCENT: what each way to split a render could give at best on a song.
A render_trace.cpp trace says which voices each sound rendered, window by window, and what they weigh against each other;
the share of a render that is voices and the song's load on one Cortex-A53 scale them to microseconds. The handoff costs
are the ones measured (handoff.c); a job goes to the first lane that is free, as the prototype's do."""
import gzip, sys, statistics as st, heapq
from collections import defaultdict
path, share, load = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
weights = defaultdict(list); windows = []; cur = []; voices = []
for line in gzip.open(path, "rt"):
    f = line.split()
    if f[0] == "V":
        key = (f[1], f[2], f[4], f[5]); weights[key].append(int(f[6])); voices.append((key, int(f[3])))
    elif f[0] == "S":
        cur.append((f[1], voices)); voices = []
    else:
        windows.append((int(f[1]), cur)); cur = []; voices = []
med = {k: st.median(v) for k, v in weights.items()}
SAMPLE = 2  # OscType::SAMPLE's number is checked by the caller's table of types
types = defaultdict(int)
for _, ss in windows:
    for _, vs in ss:
        for k, t in vs: types[t] += 1
print("voices by first oscillator type:", dict(types))
total_frames = sum(w for w, _ in windows); total_us = total_frames / 44100 * 1e6 * load / 100
voice_ns = sum(med[k] for _, ss in windows for _, vs in ss for k, _ in vs)
scale = total_us * share / voice_ns
serial = total_us * (1 - share) / len(windows)
hist = defaultdict(int)
for _, ss in windows:
    for _, vs in ss:
        if vs: hist[len(vs)] += 1
print("sounds rendered by how many voices they had:", dict(sorted(hist.items())))
def lanes(jobs, n):
    h = [0.0] * n; heapq.heapify(h)
    for j in jobs: heapq.heappush(h, heapq.heappop(h) + j)
    return max(h)
SAMPLES = set(int(x) for x in sys.argv[4].split(",")) if len(sys.argv) > 4 else set()
def cost(n, how, hand):
    out = []
    for _, ss in windows:
        t = serial
        if how == "voice":      # each sound's voices, joined before its effects; sampled ones stay on the main thread
            for _, vs in ss:
                c = [med[k] * scale for k, ty in vs if ty not in SAMPLES]; own = sum(med[k] * scale for k, ty in vs if ty in SAMPLES)
                alone = sum(c)
                t += own + (min(alone, lanes(c, n) + hand) if n > 1 and len(c) > 1 else alone)
        elif how == "output":   # whole sounds
            j = [sum(med[k] for k, _ in vs) * scale for _, vs in ss if vs]
            t += min(sum(j), lanes(sorted(j, reverse=True), n) + hand) if n > 1 else sum(j)
        elif how == "all":      # every synth voice of the window in one pool
            c = [med[k] * scale for _, vs in ss for k, ty in vs if ty not in SAMPLES]
            t += sum(med[k] * scale for _, vs in ss for k, ty in vs if ty in SAMPLES)
            t += min(sum(c), lanes(c, n) + hand) if n > 1 else sum(c)
        out.append(t)
    return out
base = cost(1, "voice", 0); b99 = sorted(base)[int(len(base) * .99)]
print(f"{len(windows)} windows, mean {sum(base)/len(base):.1f} us, p99 {b99:.1f} us, serial {serial:.1f} us a window")
print("split, handoff us | " + " | ".join(f"{n} cores: mean gain, p99 gain" for n in (2, 3, 4)))
for how in ("voice", "output", "all"):
    for hand in (0, 1, 3, 10, 30):
        r = []
        for n in (2, 3, 4):
            c = cost(n, how, hand); r.append(f"{sum(base)/sum(c):.2f}x, {b99/sorted(c)[int(len(c)*.99)]:.2f}x")
        print(f"{how:7} {hand:3} | " + " | ".join(r))
