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


# The thread, 40, sleeps, is woken, and gets its core 3 ms later, after network softirqs; then sleeps on the disk for 2 ms;
# then sleeps 5 ms because it asked to, and runs at once when woken, which is no wait.
trace = """
           deluq-40      [000] d..2. 10.000000: sched_switch: prev_comm=deluq prev_pid=40 prev_prio=59 prev_state=S ==> next_comm=swapper/0 next_pid=0 next_prio=120
          <idle>-0       [000] d.h2. 10.001000: sched_waking: comm=deluq pid=40 prio=59 target_cpu=000
          <idle>-0       [000] ..s1. 10.001010: softirq_entry: vec=3 [action=NET_RX]
          <idle>-0       [000] ..s1. 10.002500: softirq_exit: vec=3 [action=NET_RX]
          <idle>-0       [000] ..s1. 10.002510: softirq_entry: vec=3 [action=NET_RX]
 my program (x)-77       [000] d..2. 10.004000: sched_switch: prev_comm=my program (x) prev_pid=77 prev_prio=120 prev_state=R ==> next_comm=deluq next_pid=40 next_prio=59
           deluq-40      [000] d..2. 10.005000: sched_switch: prev_comm=deluq prev_pid=40 prev_prio=59 prev_state=D ==> next_comm=swapper/0 next_pid=0 next_prio=120
          <idle>-0       [001] d.h2. 10.007000: sched_waking: comm=deluq pid=40 prio=59 target_cpu=000
          <idle>-0       [000] d..2. 10.007010: sched_switch: prev_comm=swapper/0 prev_pid=0 prev_prio=120 prev_state=R ==> next_comm=deluq next_pid=40 next_prio=59
           deluq-40      [000] d..2. 10.008000: sched_switch: prev_comm=deluq prev_pid=40 prev_prio=59 prev_state=S ==> next_comm=swapper/0 next_pid=0 next_prio=120
          <idle>-0       [000] d.h2. 10.013000: sched_waking: comm=deluq pid=40 prio=59 target_cpu=000
          <idle>-0       [000] d..2. 10.013010: sched_switch: prev_comm=swapper/0 prev_pid=0 prev_prio=120 prev_state=R ==> next_comm=deluq next_pid=40 next_prio=59
""".splitlines()
found = beside.waits(trace, 40)
check("two waits, longest first", [(w["ms"], w["kind"]) for w in found] == [(3.0, "late to run"), (2.0, "blocked")], found)
check("what had its core", found and found[0]["after"] == "my program (x)" and found[0]["in_it"] == {"softirq NET_RX": 2}, found)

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
