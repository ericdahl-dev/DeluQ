#!/usr/bin/env python3
"""Checks beside-engine.py without a board: how it reads the kernel's trace, and a run beside a stand-in for the engine."""
import importlib.util
import json
import os
import stat
import subprocess
import sys
import tempfile

here = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("beside_engine", os.path.join(here, "beside-engine.py"))
beside = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(beside)
failed = []


def check(name, fine, got=""):
    print(("PASS " if fine else "FAIL ") + name + ("" if fine else f": {got}"))
    if not fine:
        failed.append(name)


# The thread, 40, is off core 2 for 0.2 ms, which it asked for; then for 3 ms, while the Wi-Fi's receive thread has the core;
# then for 0.6 ms with nothing sampled, coming back on another core than the one it left.
recorded = """
           deluq      40/40      [002] 10.000000000: PERF_RECORD_SWITCH_CPU_WIDE OUT          next pid/tid:     0/0
           deluq      40/40      [002] 10.000200000: PERF_RECORD_SWITCH_CPU_WIDE IN           prev pid/tid:     0/0
           deluq      40/40      [002] 10.001000000: PERF_RECORD_SWITCH_CPU_WIDE OUT          next pid/tid:   994/994
   napi/dummy#-0     994/994    [002] 10.001010000: PERF_RECORD_SWITCH_CPU_WIDE IN           prev pid/tid:    40/40
   napi/dummy#-0     994/994    [002] 10.002000000:     500000 cycles:k:
\tffff800080a0 ath10k_htt_rx_pop_paddr+0x10
\tffff800080a1 ath10k_snoc_napi_poll+0x20

   napi/dummy#-0     994/994    [002] 10.003000000:     500000 cycles:k:
\tffff800080a2 [unknown]
\tffff800080a0 ath10k_htt_rx_pop_paddr+0x14

 my program (x)      77/78     [001] 10.003500000:     500000 cycles:k:
\tffff800080b0 elsewhere

           deluq      40/40      [002] 10.004000000: PERF_RECORD_SWITCH_CPU_WIDE IN           prev pid/tid:   994/994
           deluq      40/40      [002] 10.005000000: PERF_RECORD_SWITCH_CPU_WIDE OUT preempt  next pid/tid:    18/18
           deluq      40/40      [000] 10.005600000: PERF_RECORD_SWITCH_CPU_WIDE IN           prev pid/tid:     0/0
""".splitlines()
found = beside.waits(recorded, 40)
check("two waits, longest first", [(w["ms"], w["core"]) for w in found] == [(3.0, 2), (0.6, 2)], found)
check("what had its core", found and found[0]["core_had"] == {
    "napi/dummy#-0": {"samples": 2, "mostly": "ath10k_htt_rx_pop_paddr"}} and found[1]["core_had"] == {}, found)

line = ("engine up 600 s: song playing, 0 underruns (0 new), worst audio call 2245 us, audio load 14.5 %; engine late 19 (19 new), "
        "late periods 70 (69 new), fewest queued 32, near misses 0, direness max 14, culls 3 (2 new: 0 hard, 2 soft, 0 under min), "
        "voices culled 2; longest gap between audio calls 3439 us (77 us on CPU)")
check("a status line's new figures", list(beside.figures(line).values()) == [19, 69, 0, 2, 2245, 3439, 77], beside.figures(line))

with tempfile.TemporaryDirectory() as folder:
    log = os.path.join(folder, "log")
    engine = subprocess.Popen(["sh", "-c", f'while :; do echo "{line}" >> "{log}"; sleep 4; done'])
    bounce = os.path.join(folder, "bounce")
    with open(bounce, "w") as file:
        file.write('#!/bin/sh\necho "$@" >> "$(dirname "$0")/bounced"\nnice >> "$(dirname "$0")/nice"\nsleep 0.3\n')
    os.chmod(bounce, os.stat(bounce).st_mode | stat.S_IXUSR)
    card = os.path.join(folder, "card.img")
    with open(card, "wb") as file:
        file.write(b"card" * 1000)
    out = os.path.join(folder, "out")
    done = subprocess.run(
        [sys.executable, "-I", os.path.join(here, "beside-engine.py"), out, "--arms", "idle,both", "--seconds", "2", "--no-trace",
         "--pid", str(engine.pid), "--journal", f"tail -n 0 -F {log}", "--bounce", bounce, "--card", card, "--folder", folder,
         "--bounce-cpus", "0"], capture_output=True, text=True, timeout=60)
    engine.terminate()
    engine.wait()
    check("it runs beside an engine", done.returncode == 0, done.stdout + done.stderr)
    check("the table", "late periods" in done.stdout and "least memory available" in done.stdout, done.stdout)
    check("no load failed", "FAILED" not in done.stdout, done.stdout)
    both = json.load(open(os.path.join(out, "both.json")))
    check("each second counted", len(both["firmware_by_second"]) == 2, both["firmware_by_second"])
    check("the bounce ran, at nice 19", both["loads"][0]["times"] > 1 and set(open(os.path.join(folder, "nice")).read().split()) == {"19"},
          both["loads"])
    check("from a copy of the card", "--card /tmp/beside-engine-" in open(os.path.join(folder, "bounced")).read())
    check("nothing left behind", sorted(os.listdir(folder)) == ["bounce", "bounced", "card.img", "log", "nice", "out"]
          and not [name for name in os.listdir("/tmp") if name.startswith("beside-engine-")], os.listdir(folder))
sys.exit(1 if failed else 0)
