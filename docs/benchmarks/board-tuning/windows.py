#!/usr/bin/env python3
"""The board-tuning table (docs/benchmarks/board-tuning.md) from the saved snapshot logs.

Each log holds a snapshot taken a few seconds after each of the engine's 300 s status lines: the engine's deluq
threads' scheduler figures (/proc/<pid>/task/*/stat, status, schedstat), cpufreq's time in each clock, and the status
line itself. Each pair of snapshots in a row is one 300 s window. A window is labeled with the setting it ran under
(LABELS below, by the snapshot that ends it); windows not labeled (start-up, the minute a setting changed in) are left
out of the table and listed below it.

Usage: python3 windows.py snaps-1.txt snaps-2.txt
"""
import re
import sys

# The window ending at this snapshot (UTC, HH:MM) ran under this setting. From the run notes in board-tuning.md.
LABELS = {
    # snaps-1.txt: the engine started 13:00:04 (master b4a842c), governor schedutil, song DEMO playing
    "13:20": "schedutil", "13:25": "schedutil",
    # 13:25:31 governor set to performance, and the song was stopped on the Push at the same time (Eric's save of
    # DEMO 3): the windows after it play nothing and are left out.
    # snaps-2.txt: the engine started 14:03:14 (this branch), deluq-tuning.service applied, DEMO playing
    "14:13": "performance", "14:18": "performance",
    "14:23": "schedutil (unit stopped 14:18:35)", "14:28": "schedutil (unit stopped 14:18:35)",
    "14:33": "performance + firmware thread alone on CPU 3", "14:38": "performance + firmware thread alone on CPU 3",
}
FINAL_FROM = "14:48"  # from here on: performance, pins undone 14:38:57 (the 30-minute run)

LINE = re.compile(
    r"song (\w+).*worst audio call (\d+) us, audio load ([\d.]+) %; engine late \d+ \((\d+) new\), late periods \d+ "
    r"\((\d+) new\), fewest queued (\d+), near misses \d+, direness max (\d+), culls \d+ \((\d+) new"
)
GAP = re.compile(r"longest gap between audio calls (\d+) us \((\d+) us on CPU\)")


def snapshots(path):
    out = []
    for block in open(path).read().split("=== ")[1:]:
        s = {"thr": {}, "freq": {}, "line": ""}
        for ln in block.splitlines():
            if ln.startswith("time "):
                s["hm"] = ln.split()[2][:5]
                s["t"] = int(ln.split()[1])
            elif ln.startswith("thr "):
                tid = ln.split()[1]
                sched = ln.split("sched=")[1].split()
                nvcs = int(re.search(r"nvcs=(\d+)", ln).group(1))
                s["thr"][tid] = (int(sched[0]), int(sched[1]), nvcs)
            elif ln.startswith("freq "):
                p = ln.split()[1:]
                for i in range(0, len(p) - 1, 2):
                    if p[i].startswith("trans"):
                        break
                    s["freq"][p[i]] = int(p[i + 1])
            elif "engine up" in ln:
                s["line"] = ln
        if "t" in s:
            out.append(s)
    return out


def rows(path):
    snaps = snapshots(path)
    for a, b in zip(snaps, snaps[1:]):
        label = LABELS.get(b["hm"])
        if label is None and b["hm"] >= FINAL_FROM and b["hm"].startswith(("14:", "15:")) and path.endswith("2.txt"):
            label = "performance (30-minute run)"
        m = LINE.search(b["line"])
        g = GAP.search(b["line"])
        # The firmware's thread: the process's first thread, its pid.
        fw = min(b["thr"], key=int)
        cpu = nvcs = None
        if fw in a["thr"]:
            dt = b["t"] - a["t"]
            cpu = 100 * (b["thr"][fw][0] - a["thr"][fw][0]) / 1e9 / dt
            nvcs = b["thr"][fw][2] - a["thr"][fw][2]
        total = sum(b["freq"][k] - a["freq"].get(k, 0) for k in b["freq"]) or 1
        top = 100 * (b["freq"].get("2016000", 0) - a["freq"].get("2016000", 0)) / total
        yield b["hm"], label, m, g, cpu, nvcs, top


def main():
    print("| Window to (UTC) | Setting | Engine late | Late periods | Culls | Direness max | Worst call (us) | "
          "Longest gap (us, on CPU) | Audio load | Firmware thread | Preempted | At 2016 MHz |")
    print("|---|---|---|---|---|---|---|---|---|---|---|---|")
    skipped = []
    for path in sys.argv[1:]:
        for hm, label, m, g, cpu, nvcs, top in rows(path):
            if label is None or m is None or m[1] != "playing":
                skipped.append(f"{hm} ({'song ' + m[1] if m else 'no line'}{', ' + label if label else ''})")
                continue
            gap = f"{g[1]} ({g[2]})" if g else "not logged"
            print(f"| {hm} | {label} | {m[4]} | {m[5]} | {m[8]} | {m[7]} | {m[2]} | {gap} | {m[3]} % | "
                  f"{cpu:.0f} % of a core | {nvcs} | {top:.0f} % |")
    print()
    print("Left out: " + ", ".join(skipped))


if __name__ == "__main__":
    main()
