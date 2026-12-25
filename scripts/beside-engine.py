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
  net     a big file copied to the board over the network, at full speed. Start it beforehand, on the PC:
            ssh BOARD 'until [ -e /tmp/beside-engine.net ]; do sleep 1; done; exec cat > ~/deluq-kiosk/beside-engine.net' \\
              < A BIG FILE
          (640 MB takes half a minute here; the file is removed after the arm)
  both    bounce and copy
Options: --song SONGS/HEADLESS.XML  --bounce PATH  --card PATH  --bounce-cpus 0,1  --bounce-idle (SCHED_IDLE)
  --copy-mib-a-second N (0: full speed)  --folder (for the copies; default ~/deluq-kiosk, on the card's disk)  --no-trace

In RESULTS, for each arm: <arm>.json, all that was counted. Printed: a table, and the longest times the firmware's thread
was off its core in 20 s of the arm, with what its core did meanwhile. It sleeps a fifth of a millisecond at a time, so more
than half a millisecond is a wait. By perf and sudo, which the board has; its kernel is built without tracing. perf's
recording, some MB a second, is kept in memory and removed.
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
NET_FLAG = "/tmp/beside-engine.net"
TICKS = os.sysconf("SC_CLK_TCK")


def text(path):
    with open(path) as file:
        return file.read()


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


def net_load(given):
    path = os.path.join(given.folder, "beside-engine.net")

    def once(load):
        open(NET_FLAG, "w").close()
        load.stopping.wait()
        os.unlink(NET_FLAG)
        if not os.path.exists(path):
            raise RuntimeError("nothing came over the network: was the copy waiting on the PC?")
        os.unlink(path)

    return once


# ---- What the firmware's thread waited for: every switch on every core, and what the kernel was doing, by perf

def recording():
    return f"/tmp/beside-engine-{os.getpid()}.perf"


def record_start(seconds):
    """perf for so many seconds, on the last core, away from most of the engine's work; None if it can't be."""
    try:
        return subprocess.Popen(
            ["sudo", "-n", "taskset", "-c", str(os.cpu_count() - 1), "perf", "record", "-q", "-a", "--switch-events", "-k", "mono",
             "-e", "cycles:k", "-F", "2000", "-g", "--kernel-callchains", "-m", "4M", "-o", recording(), "--", "sleep", str(seconds)],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except OSError:
        return None


def record_read(tid):
    """The waits in the recording, which is then removed; None if there is none. After the arm: reading it takes a while."""
    try:
        if not os.path.exists(recording()):
            return None
        with subprocess.Popen(
                ["sudo", "-n", "nice", "-n", "19", "perf", "script", "-i", recording(), "--show-switch-events", "--ns", "-F",
                 "comm,pid,tid,cpu,time,event,ip,sym"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True) as script:
            return waits(script.stdout, tid)
    finally:
        subprocess.run(["sudo", "-n", "rm", "-f", recording()], stderr=subprocess.DEVNULL, check=False)


EVENT = re.compile(r"^\s*(.*?)\s+(\d+)/(\d+)\s+\[(\d+)\]\s+([\d.]+):\s+(.*)$")


def waits(lines, tid, least_ms=0.5):
    """The times this thread was off its core for least_ms or more, longest first, and what had the core it left,
    where it is woken: it may come back on another, moved there because it waited."""
    tid = str(tid)
    left = None
    recent = {}  # by core: the last kernel samples there, (time, thread, its stack from the inside out)
    found = []
    stack = None
    for line in lines:
        match = EVENT.match(line)
        if match is None:
            frame = line.split()
            if stack is not None and len(frame) > 1:
                stack.append(frame[1].split("+")[0])
            continue
        comm, _, thread, core, at, rest = match.groups()
        at = float(at)
        stack = None
        if "PERF_RECORD_SWITCH" not in rest:
            stack = []
            there = recent.setdefault(core, [])
            there.append((at, comm, stack))
            del there[:-100]
        elif thread == tid and " OUT" in rest:
            left = (at, core)
        elif thread == tid and " IN" in rest and left is not None:
            off = (at - left[0]) * 1000
            if off >= least_ms:
                found.append((off, at, int(left[1]), [sample for sample in recent.get(left[1], []) if sample[0] >= left[0]]))
            left = None
    result = []
    for off, at, core, samples in sorted(found, key=lambda wait: -wait[0]):
        had = {}
        for _, comm, frames in samples:
            named = next((frame for frame in frames if frame != "[unknown]"), "")
            had.setdefault(comm, []).append(named)
        result.append({"ms": round(off, 3), "at": at, "core": core, "core_had": {
            comm: {"samples": len(names), "mostly": max(set(names), key=names.count)}
            for comm, names in sorted(had.items(), key=lambda item: -len(item[1]))[:3]}})
    return result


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
    running = [Load(bounce_load(given, card) if make is bounce_load else copy_load(given) if make is copy_load else net_load(given))
               for make in loads]
    began = time.monotonic()
    seconds, record = [], None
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
            if second == 1 and not given.no_trace:
                record = record_start(min(20, int(given.seconds) - 1))
    finally:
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
    if record is not None:
        record.wait()
        found = record_read(firmware)
        if found is None:
            print("no recording: sudo or perf isn't there")
        else:
            result["waits"], result["waits_over_half_a_ms"] = found[:40], len(found)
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
        if "waits" in result:
            print(f"{result['arm']}: off its core for half a millisecond or more {result['waits_over_half_a_ms']} times in 20 s")
        for wait in result.get("waits", [])[:6]:
            had = ", ".join(f"{comm} ({what['mostly']})" for comm, what in wait["core_had"].items())
            print(f"  {wait['ms']:.2f} ms on core {wait['core']}, which had {had or 'nothing that was sampled'}")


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
