#!/usr/bin/env python3
"""How long the disk under the card image takes to flush, and what its flushes do to reads beside them.

Uses two files of its own, made in the folder given and removed at the end: never card.img, which it neither opens nor
needs. Put the folder on the same disk as card.img (~/deluq-kiosk on the board).

  python3 -I card-flush-time.py FOLDER [--mb 256] [--seconds 20]

Prints, in ms (median, 99 in 100, longest):
  one sector, flushed     a FAT or folder sector: most of a save's flushes
  32 KiB, flushed         a run of a song's file
  a save                  12 writes and 11 flushes, as saving a song over an old one makes
  32 KiB read             from the disk, not from memory: a sample cluster, with nothing else going on
  ... while saving        the same with saves one after another beside it. A stereo cluster lasts 186 ms.
"""
import argparse
import os
import random
import sys
import threading
import time

SECTOR = 512
CLUSTER = 32 * 1024


def summary(name, seconds):
    ms = sorted(1000 * s for s in seconds)
    print(f"{name:28} {ms[len(ms) // 2]:9.2f} {ms[int(len(ms) * 0.99)]:9.2f} {ms[-1]:9.2f}   ({len(ms)} times)", flush=True)


def timed(work):
    start = time.monotonic()
    work()
    return time.monotonic() - start


def make(path, size):
    fd = os.open(path, os.O_RDWR | os.O_CREAT | os.O_EXCL | os.O_CLOEXEC, 0o600)
    piece = os.urandom(1 << 20)
    for _ in range(size >> 20):
        os.write(fd, piece)
    os.fsync(fd)
    return fd


def main():
    options = argparse.ArgumentParser()
    options.add_argument("folder")
    options.add_argument("--mb", type=int, default=256)
    options.add_argument("--seconds", type=float, default=20)
    given = options.parse_args()
    size = given.mb << 20
    paths = [os.path.join(given.folder, f"card-flush-time-{os.getpid()}-{n}.tmp") for n in ("written", "read")]
    free = os.statvfs(given.folder)
    if free.f_bavail * free.f_frsize < 2 * size + (200 << 20):
        sys.exit("not enough room: it needs the two files and 200 MB to spare")
    made = []
    try:
        for path in paths:
            made.append(path)
            if path == paths[0]:
                written = make(path, size)
            else:
                read = make(path, size)
        dice = random.Random(1)

        def write(length):
            os.pwrite(written, os.urandom(length), dice.randrange(size // CLUSTER) * CLUSTER)

        def flushed(length):
            write(length)
            return timed(lambda: os.fdatasync(written))

        def save():
            for step in range(12):
                write(CLUSTER if step < 1 else SECTOR)
                if step:
                    os.fdatasync(written)

        def reads_for(seconds):
            # Each cluster once, after all are dropped from memory: so every one comes from the disk.
            os.posix_fadvise(read, 0, 0, os.POSIX_FADV_DONTNEED)
            places = list(range(size // CLUSTER))
            dice.shuffle(places)
            took, end = [], time.monotonic() + seconds
            while places and time.monotonic() < end:
                at = places.pop() * CLUSTER
                took.append(timed(lambda: os.pread(read, CLUSTER, at)))
                time.sleep(0.005)
            return took

        os.posix_fadvise(read, 0, 0, os.POSIX_FADV_RANDOM)  # no reading ahead
        print(f"{'ms':28} {'median':>9} {'99 %':>9} {'longest':>9}")
        summary("one sector, flushed", [flushed(SECTOR) for _ in range(200)])
        summary("32 KiB, flushed", [flushed(CLUSTER) for _ in range(200)])
        summary("a save", [timed(save) for _ in range(50)])
        summary("32 KiB read", reads_for(given.seconds))
        stop = threading.Event()

        def saving():
            while not stop.is_set():
                save()

        beside = threading.Thread(target=saving)
        beside.start()
        try:
            took = reads_for(given.seconds)
        finally:
            stop.set()
            beside.join()
        summary("32 KiB read while saving", took)
    finally:
        for path in made:
            if os.path.exists(path):
                os.unlink(path)


main()
