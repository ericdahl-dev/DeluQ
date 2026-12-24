#!/usr/bin/env python3
"""Runs a deploy's rsync on the board without disturbing the engine that is playing (Dex om6114nb).

    python3 -I card-pace.py <MiB a second, 0: no limit> <folder> <command> [<arguments>...]

hdmi-kiosk.sh has rsync run this in place of itself on the board (--rsync-path). rsync's own --bwlimit only limits what
goes over the network. What it takes from the card already on the board, nearly all of it, it reads twice and writes once
as fast as the disk goes: 516 MB, in one burst. So this counts what the command reads and writes (/proc/<pid>/io) and
stops it (SIGSTOP) after each piece until the piece's time is over. While it is stopped, the folder's files are flushed
to the disk and dropped from memory, so no big flush builds up and the engine's own files stay cached.

The command runs at the lowest CPU priority and, where the disk's scheduler honors it (bfq), the idle I/O class. The
rate holds either way. stdin, stdout and the exit code are the command's own. Python's standard library only.
Tests: hdmi-kiosk-test.sh. Not yet tried on the board.
"""
import os
import shutil
import signal
import subprocess
import sys
import time

MIB = 1024 * 1024
MOST_PIECE = 4 * MIB
LOOK_SECONDS = 0.005  # between looks at the counts while the command runs
FIND_SECONDS = 0.25  # between looks for the processes it started (rsync's receiver)


def group(leader):
    """The processes in the command's process group."""
    found = []
    for name in os.listdir("/proc"):
        if name.isdigit():
            try:
                with open(f"/proc/{name}/stat") as stat:
                    # After the name, which may hold anything: state, parent, process group.
                    if int(stat.read().rpartition(")")[2].split()[2]) == leader:
                        found.append(name)
            except (OSError, IndexError):
                pass  # it ended meanwhile
    return found


def moved(pid):
    """The bytes a process has read and written so far, on files, pipes and the network alike."""
    try:
        with open(f"/proc/{pid}/io") as io:
            counts = dict(line.split(":") for line in io)
        return int(counts["rchar"]) + int(counts["wchar"])
    except (OSError, KeyError, ValueError):
        return 0


def flush(folder):
    for entry in os.scandir(folder):
        if not entry.is_file(follow_symlinks=False):
            continue
        try:
            file = os.open(entry.path, os.O_RDONLY)
        except OSError:
            continue  # renamed or gone meanwhile
        try:
            os.fdatasync(file)
            os.posix_fadvise(file, 0, 0, os.POSIX_FADV_DONTNEED)
        except OSError:
            pass  # the command meets the same error itself, and says so
        finally:
            os.close(file)


def signal_group(leader, number):
    try:
        os.killpg(leader, number)
    except ProcessLookupError:
        pass


def main():
    rate = float(sys.argv[1]) * MIB
    folder = sys.argv[2]
    command = sys.argv[3:]
    if shutil.which("ionice"):
        command = ["ionice", "-c", "3"] + command
    os.nice(19)
    # A process group of its own, to stop and start as one.
    child = subprocess.Popen(command, start_new_session=True)

    def ended(number, _frame):
        # Never leave it stopped: it is told to end too, and runs on to do so.
        signal_group(child.pid, number)
        signal_group(child.pid, signal.SIGCONT)
        sys.exit(128 + number)

    for number in (signal.SIGHUP, signal.SIGINT, signal.SIGTERM):
        signal.signal(number, ended)

    piece = min(MOST_PIECE, rate / 4) if rate else MOST_PIECE
    counts = {}
    before = 0
    piece_started = time.monotonic()
    find_at = 0
    while child.poll() is None:
        now = time.monotonic()
        if now >= find_at:
            for pid in group(child.pid):
                counts.setdefault(pid, 0)
            find_at = now + FIND_SECONDS
        for pid in counts:
            counts[pid] = max(counts[pid], moved(pid))  # one that has ended still counts
        done = sum(counts.values())
        if done - before < piece:
            time.sleep(LOOK_SECONDS)
            continue
        signal_group(child.pid, signal.SIGSTOP)
        try:
            flush(folder)
            if rate:
                time.sleep(max(0, piece_started + (done - before) / rate - time.monotonic()))
        finally:
            signal_group(child.pid, signal.SIGCONT)
        before = done
        piece_started = time.monotonic()
    return child.returncode if child.returncode >= 0 else 128 - child.returncode


sys.exit(main())
