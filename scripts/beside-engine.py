#!/usr/bin/env python3
"""What disturbs the engine when something else runs on the board: measured beside the live engine, which is left as it is.

    python3 -I beside-engine.py RESULTS [--arms idle,bounce,copy,both] [options]     on the board, as the engine's user

The engine logs a line every 300 s. Each arm starts just after one, puts its load on for 180 s and ends with the next
line, whose new figures are thus that arm's alone: 5 minutes an arm. Nothing of the engine's is stopped, changed or
written, and card.img is only read, once, before the arms.

Arms:
  idle    nothing
  bounce  deluq-bounce again and again, from a copy of the card in memory: its CPU, memory and memory traffic, no disk
  copy    a 192 MB file written to the disk at full speed, every 20 s: the disk and the kernel's writing, no network
  net     what comes in over the network, thrown away: start beforehand, on the PC,
            ssh BOARD 'until [ -e /tmp/beside-engine.net ]; do sleep 1; done; exec cat > /dev/null' < A BIG FILE
  both    bounce and copy
Options: --song SONGS/HEADLESS.XML  --bounce PATH  --card PATH  --bounce-cpus 0,1  --bounce-idle (SCHED_IDLE)
  --copy-mib-a-second N (0: full speed)  --folder (for the copy; default ~/deluq-kiosk, on the card's disk)  --no-trace

In RESULTS, for each arm: <arm>.json, all that was counted, and <arm>.trace, 20 s of what the firmware's thread waited for
(the kernel's own tracing, by sudo; left off as it was found). Printed: a table, and what the longest waits were made of:
  late to run   it was ready, and its core was busy with something the kernel wouldn't leave for it, named
  blocked       it waited for the disk or a lock (state D), or slept past its time
"""
import argparse
import json
import os
import re
import subprocess
import sys
import threading
import time

UNIT = "deluq-engine"
TRACING = "/sys/kernel/tracing"
INSTANCE = TRACING + "/instances/beside-engine"
NET_FLAG = "/tmp/beside-engine.net"
TICKS = os.sysconf("SC_CLK_TCK")


def text(path):
    with open(path) as file:
        return file.read()


def sudo(script):
    """A shell script as root; its output, or None if it can't be."""
    done = subprocess.run(["sudo", "-n", "sh", "-c", script], capture_output=True, text=True)
    return done.stdout if done.returncode == 0 else None


# ---- What is counted

def thread_names(pid):
    """The engine's threads by what they are: it gives each real-time one a priority of its own (host_realtime.h)."""
    names = {}
    for tid in os.listdir(f"/proc/{pid}/task"):
        try:
            fields = text(f"/proc/{pid}/task/{tid}/stat").rpartition(")")[2].split()
        except OSError:
            continue
        priority, policy = int(fields[37]), int(fields[38])
        names[tid] = f"fifo {priority}" if policy == 1 else "ordinary"
    return names


def thread_counts(pid, tid):
    fields = text(f"/proc/{pid}/task/{tid}/stat").rpartition(")")[2].split()
    ran, waited, times = (int(n) for n in text(f"/proc/{pid}/task/{tid}/schedstat").split())
    status = dict(re.findall(r"^(\w+):\s+(\d+)", text(f"/proc/{pid}/task/{tid}/status"), re.M))
    return {
        "minor_faults": int(fields[7]),
        "major_faults": int(fields[9]),
        "ran_ms": ran / 1e6,
        "ready_but_waiting_ms": waited / 1e6,
        "times_run": times,
        "slept": int(status["voluntary_ctxt_switches"]),
        "preempted": int(status["nonvoluntary_ctxt_switches"]),
        "disk_wait_ms": int(fields[39]) * 1000 / TICKS,  # 0 where the kernel doesn't keep it
    }


def machine_counts():
    vmstat = dict(line.split() for line in text("/proc/vmstat").splitlines())
    wanted = ("pgmajfault", "pgfault", "pswpin", "pswpout", "pgpgin", "pgpgout", "pgscan_direct", "pgscan_kswapd",
              "pgsteal_kswapd", "pgsteal_direct", "workingset_refault_file", "workingset_activate_file", "allocstall_normal",
              "allocstall_movable", "compact_stall")
    counts = {name: int(vmstat[name]) for name in wanted if name in vmstat}
    for path, kind in (("/proc/interrupts", "irq"), ("/proc/softirqs", "softirq")):
        lines = text(path).splitlines()
        cpus = len(lines[0].split())
        for line in lines[1:]:
            parts = line.split()
            each = [int(n) for n in parts[1:1 + cpus] if n.isdigit()]
            name = parts[0].rstrip(":") + (" " + parts[-1] if kind == "irq" and len(parts) > cpus + 1 else "")
            for cpu, count in enumerate(each):
                counts[f"{kind} {name} cpu{cpu}"] = count
    return counts


def memory():
    found = dict(re.findall(r"^(\w+):\s+(\d+)", text("/proc/meminfo"), re.M))
    return {name: int(found[name]) // 1024 for name in ("MemTotal", "MemAvailable", "Cached", "Dirty", "Writeback", "Shmem")}


def difference(after, before):
    return {name: round(value - before[name], 3) for name, value in after.items() if name in before}


# ---- The loads

class Load:
    """Something put on the board until stop(): run() again and again, on a thread of this program's."""

    def __init__(self, once):
        self.stopping = threading.Event()
        self.child = None
        self.problem = None
        self.times = 0
        self.thread = threading.Thread(target=self.run, args=(once,))
        self.thread.start()

    def run(self, once):
        try:
            while not self.stopping.is_set():
                once(self)
                self.times += 1
        except Exception as problem:  # said in the results: an arm without its load is no arm
            self.problem = repr(problem)

    def command(self, arguments):
        self.child = subprocess.Popen(arguments, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
                                      preexec_fn=lambda: os.nice(19))
        said = self.child.communicate()[1]
        if self.child.returncode != 0 and not self.stopping.is_set():
            raise RuntimeError(f"{arguments[0]}: {said.strip()[-300:]}")

    def stop(self):
        self.stopping.set()
        if self.child is not None and self.child.poll() is None:
            self.child.terminate()
        self.thread.join()


def bounce_load(given, card):
    wav = os.path.join("/tmp", f"beside-engine-{os.getpid()}.wav")
    command = [given.bounce, "--card", card, "--song", given.song, "--out", wav, "--bars", "0", "--tail", "0", "--temp", "/tmp"]
    # As bounce.sh runs it: no real-time rights, the lowest priority (Load.command()), idle I/O, these cores.
    command = ["sh", "-c", 'ulimit -r 0; exec "$@"', "sh", "ionice", "-c", "3", "taskset", "-c", given.bounce_cpus] + (
        ["chrt", "-i", "0"] if given.bounce_idle else []) + command

    def once(load):
        try:
            load.command(command)
        finally:
            if os.path.exists(wav):
                os.unlink(wav)

    return once


def copy_load(given):
    path = os.path.join(given.folder, f"beside-engine-{os.getpid()}.tmp")
    piece = os.urandom(1 << 20)

    def once(load):
        began = time.monotonic()
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        try:
            for n in range(192):
                if load.stopping.is_set():
                    break
                os.write(fd, piece)
                if given.copy_mib_a_second:
                    os.fdatasync(fd)
                    load.stopping.wait(max(0, began + (n + 1) / given.copy_mib_a_second - time.monotonic()))
        finally:
            os.close(fd)
            os.unlink(path) if load.stopping.is_set() else None
        load.stopping.wait(max(0, began + 20 - time.monotonic()))  # at most 1.7 GB an arm
        if os.path.exists(path):
            os.unlink(path)

    return once


def net_load():
    def once(load):
        open(NET_FLAG, "w").close()
        load.stopping.wait()
        os.unlink(NET_FLAG)

    return once


# ---- The kernel's own word for what the firmware's thread waited for

def trace_start(tid):
    """Every time it sleeps, is woken and runs, and what else has the kernel's attention meanwhile."""
    return sudo(f"""set -e; [ -d {TRACING}/instances ] || mount -t tracefs none {TRACING}; mkdir -p {INSTANCE}; cd {INSTANCE}
echo 0 > tracing_on; echo 6000 > buffer_size_kb; echo mono > trace_clock
echo 'pid == {tid}' > events/sched/sched_waking/filter
echo 1 > events/sched/sched_waking/enable; echo 1 > events/sched/sched_switch/enable
for e in irq/softirq_entry irq/softirq_exit irq/irq_handler_entry irq/irq_handler_exit; do echo 1 > events/$e/enable; done
echo > trace; echo 1 > tracing_on; echo ok""") is not None


def trace_stop(path):
    out = sudo(f"cd {INSTANCE} && echo 0 > tracing_on && cat trace; cd /; rmdir {INSTANCE}")
    if out is None:
        return False
    with open(path, "w") as file:
        file.write(out)
    return True


EVENT = re.compile(r"^\s*(.+)-(\d+)\s+\[(\d+)\]\s+\S+\s+([\d.]+):\s+(\w+):\s*(.*)$")


def waits(lines, tid, least_ms=0.5):
    """The firmware's thread's waits over least_ms beyond what it asked for, longest first: from ready to running, with what
    had its core; or in state D, blocked. A sleep it asked for is no wait."""
    tid = str(tid)
    out_at = out_state = woken_at = None
    recent = {}  # by CPU: what happened there, the last 400 events
    found = []
    for line in lines:
        match = EVENT.match(line)
        if match is None:
            continue
        _, _, cpu, at, event, rest = match.groups()
        at = float(at)
        there = recent.setdefault(cpu, [])
        if event == "sched_waking":
            woken_at = at
            continue
        if event == "sched_switch":
            fields = dict(re.findall(r"(prev_comm|prev_pid|prev_state|next_comm|next_pid)=(.*?)(?= \w+=| ==>|$)", rest))
            if fields.get("next_pid") == tid and out_at is not None:
                ready = out_at if out_state.startswith("R") else woken_at if woken_at and woken_at >= out_at else None
                if ready is not None and (at - ready) * 1000 >= least_ms:
                    had = {}
                    since, who = ready, fields["prev_comm"]
                    for when, name, kind in there:
                        if when >= ready and kind in ("softirq", "irq"):
                            had[f"{kind} {name}"] = had.get(f"{kind} {name}", 0) + 1
                    found.append({"at": at, "ms": round((at - ready) * 1000, 3), "kind": "late to run", "cpu": int(cpu),
                                  "after": who, "in_it": dict(sorted(had.items(), key=lambda h: -h[1])[:4])})
                if out_state.startswith("D") and woken_at and (woken_at - out_at) * 1000 >= least_ms:
                    found.append({"at": at, "ms": round((woken_at - out_at) * 1000, 3), "kind": "blocked", "cpu": int(cpu)})
                out_at = None
            if fields.get("prev_pid") == tid:
                out_at, out_state, woken_at = at, fields.get("prev_state", "?"), None
            there.append((at, fields.get("next_comm", "?"), "run"))
        elif event == "softirq_entry":
            there.append((at, re.search(r"action=(\w+)", rest).group(1), "softirq"))
        elif event == "irq_handler_entry":
            there.append((at, re.search(r"name=(\S+)", rest).group(1), "irq"))
        del there[:-400]
    return sorted(found, key=lambda wait: -wait["ms"])


# ---- The arms

class Journal:
    """The engine's status lines as they come."""

    def __init__(self, command):
        self.process = subprocess.Popen(command, shell=True, stdout=subprocess.PIPE, text=True, start_new_session=True)
        self.lines = []
        self.changed = threading.Condition()
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.process.stdout:
            if "engine up" in line:
                with self.changed:
                    self.lines.append(line[line.index("engine up"):].strip())
                    self.changed.notify_all()

    def next(self, seconds=330):
        with self.changed:
            have = len(self.lines)
            if not self.changed.wait_for(lambda: len(self.lines) > have, seconds):
                sys.exit(f"no status line from the engine in {seconds} s: is {UNIT} running, and its song playing?")
            return self.lines[-1]

    def close(self):
        os.killpg(self.process.pid, 15)


def figures(status):
    """The new counts in a status line."""
    def number(pattern):
        match = re.search(pattern, status)
        return int(match.group(1)) if match else None

    return {
        "engine late": number(r"engine late \d+ \((\d+) new"), "late periods": number(r"late periods \d+ \((\d+) new"),
        "underruns": number(r"\d+ underruns \((\d+) new"), "culls": number(r"culls \d+ \((\d+) new"),
        "worst call us": number(r"worst audio call (\d+)"), "longest gap us": number(r"longest gap between audio calls (\d+)"),
        "of it on CPU": number(r"us \((\d+) us on CPU"),
    }


def run_arm(arm, given, journal, card):
    pid = given.pid or int(subprocess.run(["pgrep", "-x", "-o", "deluq"], capture_output=True, text=True).stdout or 0)
    if not pid:
        sys.exit("no deluq is running")
    threads = thread_names(pid)
    firmware = next((tid for tid, name in threads.items() if name == "fifo 40"), str(pid))
    print(f"{arm}: waiting for the engine's status line", flush=True)
    journal.next()
    print(f"{arm}: {given.seconds:.0f} s from now", flush=True)
    before = {tid: thread_counts(pid, tid) for tid in threads}
    machine = machine_counts()
    memory_before = memory()
    loads = {"bounce": [bounce_load], "copy": [copy_load], "net": [net_load], "both": [bounce_load, copy_load]}.get(arm, [])
    running = [Load(bounce_load(given, card) if make is bounce_load else copy_load(given) if make is copy_load else net_load())
               for make in loads]
    began = time.monotonic()
    seconds, traced, traced_to = [], given.no_trace, None
    last = before[firmware]
    lowest = memory_before
    try:
        for second in range(1, int(given.seconds) + 1):
            time.sleep(max(0, began + second - time.monotonic()))
            now = thread_counts(pid, firmware)
            seconds.append(difference(now, last))
            last = now
            here = memory()
            lowest = here if here["MemAvailable"] < lowest["MemAvailable"] else lowest
            if not traced and second >= min(60, given.seconds / 3):
                traced = True
                if trace_start(firmware):
                    traced_to = second + min(20, given.seconds / 3)
                else:
                    print("no trace: sudo or the kernel's tracing isn't there")
            if traced_to is not None and second >= traced_to:
                traced_to = None
                trace_stop(os.path.join(given.results, arm + ".trace"))
    finally:
        if traced_to is not None:
            trace_stop(os.path.join(given.results, arm + ".trace"))
        for load in running:
            load.stop()
    after = {}
    for tid in threads:
        try:
            after[tid] = thread_counts(pid, tid)
        except OSError:
            pass  # it ended
    result = {
        "arm": arm, "seconds": given.seconds, "options": {name: str(value) for name, value in vars(given).items()},
        "loads": [{"times": load.times, "problem": load.problem} for load in running],
        "threads": {f"{threads[tid]} ({tid})": difference(after[tid], before[tid]) for tid in after},
        "machine": {name: count for name, count in difference(machine_counts(), machine).items() if count},
        "memory_mb": {"before": memory_before, "least available": lowest},
        "firmware_by_second": seconds, "firmware_thread": firmware,
    }
    print(f"{arm}: load off; waiting for the line it counts in", flush=True)
    result["status"] = journal.next()
    result["figures"] = figures(result["status"])
    trace = os.path.join(given.results, arm + ".trace")
    if os.path.exists(trace):
        with open(trace) as lines:
            result["waits"] = waits(lines, firmware)[:40]
    with open(os.path.join(given.results, arm + ".json"), "w") as file:
        json.dump(result, file, indent=1)
    return result


def report(results):
    names = list(results[0]["figures"])
    rows = [["", *(result["arm"] for result in results)]]
    rows += [[name, *(str(result["figures"][name]) for result in results)] for name in names]

    def firmware(result):
        return next(counts for name, counts in result["threads"].items() if name.endswith(f"({result['firmware_thread']})"))

    for name in ("major_faults", "minor_faults", "preempted", "ready_but_waiting_ms", "disk_wait_ms", "ran_ms"):
        rows.append([f"its thread: {name}", *(str(round(firmware(result)[name], 1)) for result in results)])
    rows.append(["major faults, all its threads", *(str(sum(counts["major_faults"] for counts in result["threads"].values()))
                                                   for result in results)])
    rows.append(["least memory available, MB", *(str(result["memory_mb"]["least available"]["MemAvailable"]) for result in results)])
    widths = [max(len(row[i]) for row in rows) for i in range(len(rows[0]))]
    for row in rows:
        print("  ".join(cell.ljust(width) for cell, width in zip(row, widths)).rstrip())
    for result in results:
        for load in result["loads"]:
            if load["problem"]:
                print(f"{result['arm']}: ITS LOAD FAILED: {load['problem']}")
        for wait in result.get("waits", [])[:6]:
            print(f"{result['arm']}: {wait['ms']:.2f} ms {wait['kind']} on CPU {wait['cpu']}"
                  + (f", after {wait['after']}, with {wait['in_it']}" if wait["kind"] == "late to run" else ""))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    home = os.path.expanduser("~")
    parser.add_argument("results")
    parser.add_argument("--arms", default="idle,bounce,copy,both")
    parser.add_argument("--song", default="SONGS/HEADLESS.XML")
    parser.add_argument("--bounce", default=f"{home}/deluq-kiosk/deluq-bounce")
    parser.add_argument("--bounce-cpus", default="0,1")
    parser.add_argument("--bounce-idle", action="store_true")
    parser.add_argument("--card", default=f"{home}/deluq-kiosk/card.img")
    parser.add_argument("--copy-mib-a-second", type=float, default=0)
    parser.add_argument("--folder", default=f"{home}/deluq-kiosk")
    parser.add_argument("--no-trace", action="store_true")
    parser.add_argument("--seconds", type=float, default=180)
    # For the test: an engine that isn't the service's.
    parser.add_argument("--pid", type=int, default=0)
    parser.add_argument("--journal", default=f"journalctl -f -n 0 -o cat -u {UNIT}")
    given = parser.parse_args()
    arms = given.arms.split(",")
    unknown = set(arms) - {"idle", "bounce", "copy", "net", "both"}
    if unknown:
        parser.error(f"no arm {', '.join(sorted(unknown))}")
    os.makedirs(given.results, exist_ok=True)
    journal = Journal(given.journal)
    card = None
    results = []
    try:
        if {"bounce", "both"} & set(arms):
            if not os.access(given.bounce, os.X_OK):
                sys.exit(f"no deluq-bounce at {given.bounce}")
            card = f"/tmp/beside-engine-{os.getpid()}.img"
            size = os.path.getsize(given.card)
            room = os.statvfs("/tmp")
            if room.f_bavail * room.f_frsize < 2 * size + (64 << 20):
                sys.exit(f"/tmp hasn't room for the card twice ({2 * size >> 20} MB)")
            print(f"copying the card ({size >> 20} MB) into memory, slowly", flush=True)
            with open(given.card, "rb") as source, open(card, "wb") as copy:
                while piece := source.read(1 << 20):
                    copy.write(piece)
                    time.sleep(0 if given.pid else 1 / 16)
        for arm in arms:
            results.append(run_arm(arm, given, journal, card))
    finally:
        journal.close()
        for path in (card, NET_FLAG):
            if path is not None and os.path.exists(path):
                os.unlink(path)
        if results:
            report(results)


if __name__ == "__main__":
    main()
