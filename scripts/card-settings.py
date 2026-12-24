#!/usr/bin/env python3
"""Carries the card's SETTINGS folder from the board's old card image to a deploy's new one (Dex pbcoalp8), and names
the files that the deploy takes off the card and that are nowhere else (zrpaae49).

    python3 -I card-settings.py <old card.img> <new card.img> [--share <folder>] [--no-settings]

A kiosk-only deploy replaces the whole card image. hdmi-kiosk.sh runs this on the board, on the new image, just before
it takes the old one's place, so the Deluge's settings on the card (community features, MIDI devices, MIDI Follow, mic
velocity, the performance view's defaults, favorites) are still there afterwards.

- The old card is only read. The engine may be playing from it: a file caught half-written is read again a moment later.
- A file on both cards: the old card's wins, as that is what the board was set to. The new card's other files stay.
- Left behind, and said so: a file that is empty or cut short (an XML file whose tags don't all close), or that the
  card's own tables no longer lead to. The engine starts with its defaults for it.
- Named, never carried: a file on the old card that is neither on the new one nor in the share (--share), by its path,
  case ignored, and its size. The engine's own temporary files and SETTINGS are left out of the list. --no-settings: the
  list alone.
- It never stops a deploy: whatever is wrong, it says so and exits 0. Nothing is written to the new card before all of
  the old one's settings have been read, and the folder is linked in last, so a failure leaves the new card as built.

FAT32 images only, which is what scripts/card-image.sh makes. Python's standard library only, so nothing needs
installing on the board. Tests: scripts/card-settings-test.sh.
"""
import argparse
import array
import os
import re
import struct
import sys
import time

FOLDER = "SETTINGS"
MOST_BYTES = 1024 * 1024  # all of the folder's files: they are a few KiB, so more than this is damage
MOST_DEPTH = 4  # folders in folders: SETTINGS has one level, the favorites
TRIES = 3
RETRY_SECONDS = 0.5
FREE, END = 0, 0x0FFFFFFF
MOST_NAMED = 40  # files named as dropped; how many more is said
DIRECTORY, VOLUME, LONG_NAME = 0x10, 0x08, 0x0F


class Damaged(Exception):
    pass


class Entry:
    """A file or folder: its name, its 32-byte directory entry, and what it holds (bytes, or a folder's entries)."""

    def __init__(self, name, raw, long_name, holds=None):
        self.name = name
        self.raw = raw  # the 8.3 entry: attributes, times, first cluster, size
        self.long_name = long_name  # the long name's entries, as they are on the card
        self.holds = holds

    @property
    def folder(self):
        return bool(self.raw[11] & DIRECTORY)

    @property
    def cluster(self):
        return (struct.unpack_from("<H", self.raw, 20)[0] << 16 | struct.unpack_from("<H", self.raw, 26)[0]) & 0x0FFFFFFF

    @property
    def size(self):
        return struct.unpack_from("<I", self.raw, 28)[0]


class Card:
    """A FAT32 image: its files read, clusters taken and freed."""

    def __init__(self, path, mode):
        self.file = open(path, mode, buffering=0)
        boot = self.read(0, 512)
        sector, per_cluster, reserved, fats = struct.unpack_from("<HBHB", boot, 11)
        sectors, fat_sectors = struct.unpack_from("<I", boot, 32)[0], struct.unpack_from("<I", boot, 36)[0]
        self.root = struct.unpack_from("<I", boot, 44)[0]
        if (boot[510:512] != b"\x55\xaa" or sector not in (512, 1024, 2048, 4096) or not per_cluster or not reserved
                or not 1 <= fats <= 2 or not fat_sectors or struct.unpack_from("<H", boot, 22)[0]):
            raise Damaged("not a FAT32 card image")
        self.cluster_bytes = sector * per_cluster
        self.fat_at = [(reserved + i * fat_sectors) * sector for i in range(fats)]
        self.data_at = (reserved + fats * fat_sectors) * sector
        self.info_at = struct.unpack_from("<H", boot, 48)[0] * sector
        count = min((sectors * sector - self.data_at) // self.cluster_bytes + 2, fat_sectors * sector // 4)
        if count <= 2:
            raise Damaged("not a FAT32 card image")
        self.fat = array.array("I", self.read(self.fat_at[0], count * 4))
        self.next_free = 2

    def read(self, at, size):
        self.file.seek(at)
        data = b""
        while len(data) < size:
            more = self.file.read(size - len(data))
            if not more:
                raise Damaged("the image ends early")
            data += more
        return data

    def write(self, at, data):
        self.file.seek(at)
        view = memoryview(data)
        while view:
            view = view[self.file.write(view):]

    def at(self, cluster):
        return self.data_at + (cluster - 2) * self.cluster_bytes

    def chain(self, cluster):
        """The clusters from this one on. A chain that leaves the card, meets a free cluster or loops is damage."""
        found, seen = [], set()
        while cluster < 0x0FFFFFF8:
            if not 2 <= cluster < len(self.fat) or cluster in seen:
                raise Damaged("its place on the card is damaged")
            seen.add(cluster)
            found.append(cluster)
            cluster = self.fat[cluster] & 0x0FFFFFFF
        return found

    def entries(self, cluster):
        """A folder's files and folders, without . and .. and the volume's label."""
        found, long_name = [], []
        for each in self.chain(cluster):
            block = self.read(self.at(each), self.cluster_bytes)
            for i in range(0, len(block), 32):
                raw = block[i:i + 32]
                if raw[0] == 0:
                    return found
                if raw[0] == 0xE5:
                    long_name = []
                elif raw[11] & 0x3F == LONG_NAME:
                    long_name.append(raw)
                else:
                    if not raw[11] & VOLUME and raw[0] != ord("."):
                        found.append(entry_named(raw, long_name))
                    long_name = []
        return found

    def contents(self, entry):
        if entry.size == 0:
            return b""
        clusters = self.chain(entry.cluster)
        if len(clusters) * self.cluster_bytes < entry.size:
            raise Damaged("its place on the card is damaged")
        return b"".join(self.read(self.at(c), self.cluster_bytes) for c in clusters)[:entry.size]

    def link(self, cluster, value):
        self.fat[cluster] = self.fat[cluster] & 0xF0000000 | value
        for start in self.fat_at:
            self.write(start + cluster * 4, struct.pack("<I", self.fat[cluster]))

    def store(self, data):
        """Writes data to free clusters, chained; the first one's number (0 for no data)."""
        taken = []
        for i in range(0, len(data), self.cluster_bytes):
            while self.next_free < len(self.fat) and self.fat[self.next_free] & 0x0FFFFFFF != FREE:
                self.next_free += 1
            if self.next_free == len(self.fat):
                raise Damaged("the new card is full")
            taken.append(self.next_free)
            self.next_free += 1
            self.write(self.at(taken[-1]), data[i:i + self.cluster_bytes].ljust(self.cluster_bytes, b"\0"))
        for here, following in zip(taken, taken[1:] + [END]):
            self.link(here, following)
        return taken[0] if taken else 0

    def count_free(self):
        """The free count FAT32 keeps for a quick answer, brought up to date."""
        if self.info_at and self.read(self.info_at, 4) == b"RRaA":
            free = sum(1 for value in self.fat[2:] if value & 0x0FFFFFFF == FREE)
            self.write(self.info_at + 488, struct.pack("<I", free))


def checksum(short):
    total = 0
    for byte in short:
        total = ((total & 1) << 7) + (total >> 1) + byte & 0xFF
    return total


def entry_named(raw, long_name):
    """The entry with its long name if that belongs to it, else its 8.3 name."""
    short = raw[:11]
    if long_name and all(part[13] == checksum(short) for part in long_name):
        units = b"".join(part[1:11] + part[14:26] + part[28:32] for part in reversed(long_name))
        name = units.decode("utf-16-le", "replace").split("\0")[0]
        return Entry(name, raw, long_name)
    base, suffix = short[:8].decode("cp437").rstrip(), short[8:].decode("cp437").rstrip()
    base = base.lower() if raw[12] & 0x08 else base
    suffix = suffix.lower() if raw[12] & 0x10 else suffix
    return Entry(base + ("." + suffix if suffix else ""), raw, [])


def whole(name, data):
    """Whether a settings file was written to its end: not empty, and in an XML file every tag closed."""
    if not data:
        return False
    if not name.upper().endswith(".XML"):
        return True
    if b"\0" in data:
        return False
    text = re.sub(rb"<\?.*?\?>|<!--.*?-->", b"", data, flags=re.S)
    tag = re.compile(rb"<(/?)([^\s<>/=\"]+)((?:\"[^\"]*\"|[^\"<>])*)>", re.S)
    opened, any_tag, last = [], False, 0
    for found in tag.finditer(text):
        if b"<" in text[last:found.start()]:
            return False
        last, any_tag = found.end(), True
        if found[1]:
            if not opened or opened.pop() != found[2]:
                return False
        elif not found[3].endswith(b"/"):
            opened.append(found[2])
    return any_tag and not opened and not text[last:].strip()


def folder_of(card, name):
    """The root folder of this name, or None."""
    return next((e for e in card.entries(card.root) if e.folder and e.name.upper() == name), None)


def tree(card, folder, path, room, left, depth=0):
    """The folder's files and folders with what they hold. left takes a line for each one that can't be used; None: the
    folder is the deploy's own, and all of it is taken as it is."""
    found = []
    for entry in card.entries(folder.cluster):
        where = path + "/" + entry.name
        try:
            if entry.folder:
                if depth == MOST_DEPTH:
                    raise Damaged("too many folders deep")
                entry.holds = tree(card, entry, where, room, left, depth + 1)
            else:
                room[0] -= entry.size
                if room[0] < 0:
                    raise Damaged("too big for a settings file")
                entry.holds = card.contents(entry)
                if left is not None and not whole(entry.name, entry.holds):
                    raise Damaged("empty or cut short")
            found.append(entry)
        except Damaged as why:
            if left is None:
                raise
            left.append("%s (%s)" % (where, why))
    return found


def old_settings(path):
    """The old card's settings and what was left out, read again while something looks half-written."""
    for attempt in range(TRIES):
        left = []
        if attempt:
            time.sleep(RETRY_SECONDS)
        try:
            card = Card(path, "rb")
            folder = folder_of(card, FOLDER)
            found = tree(card, folder, FOLDER, [MOST_BYTES], left) if folder else []
        except Damaged as why:
            if attempt == TRIES - 1:
                raise
            continue
        if not left:
            break
    return found, left


def merged(new, old):
    """The new card's entries with the old card's over them, by name, case ignored."""
    by_name = {e.name.upper(): e for e in new}
    for entry in old:
        there = by_name.get(entry.name.upper())
        if there and there.folder and entry.folder:
            entry.holds = merged(there.holds, entry.holds)
        by_name[entry.name.upper()] = entry
    return list(by_name.values())


def unique_short_names(entries):
    """Two cards can give the same 8.3 name to different long ones (COMMUN~1.XML): the later one gets a free one."""
    used = set()
    for entry in entries:
        short, number = entry.raw[:11], 1
        while short in used:
            tail = b"~%d" % number
            short = (entry.raw[:8].split(b" ")[0].split(b"~")[0][:8 - len(tail)] + tail).ljust(8) + entry.raw[8:11]
            number += 1
        used.add(short)
        if short != entry.raw[:11]:
            entry.raw = short + entry.raw[11:]
            entry.long_name = [part[:13] + bytes([checksum(short)]) + part[14:] for part in entry.long_name]


def pointing_to(raw, cluster, size):
    raw = bytearray(raw)
    struct.pack_into("<H", raw, 20, cluster >> 16)
    struct.pack_into("<H", raw, 26, cluster & 0xFFFF)
    struct.pack_into("<I", raw, 28, size)
    return bytes(raw)


def store_folder(card, entries, parent):
    """Writes the folder and all it holds to free clusters; its first cluster. parent is 0 for one in the root."""
    unique_short_names(entries)
    slots = 2 + sum(len(e.long_name) + 1 for e in entries)
    # Its place first, as its folders' .. point back to it.
    place = card.store(bytes(max(slots * 32, 1)))
    blank = b" " * 11 + bytes([DIRECTORY]) + bytes(20)
    listing = [pointing_to(b"." + blank[1:], place, 0), pointing_to(b".." + blank[2:], parent, 0)]
    for entry in entries:
        if entry.folder:
            first, size = store_folder(card, entry.holds, place), 0
        else:
            first, size = card.store(entry.holds), len(entry.holds)
        listing += entry.long_name + [pointing_to(entry.raw, first, size)]
    data = b"".join(listing)
    for i, cluster in enumerate(card.chain(place)):
        part = data[i * card.cluster_bytes:(i + 1) * card.cluster_bytes]
        card.write(card.at(cluster), part.ljust(card.cluster_bytes, b"\0"))
    return place


def clusters_of(card, folder):
    """Every cluster a folder and all in it use."""
    used = card.chain(folder.cluster)
    for entry in card.entries(folder.cluster):
        used += clusters_of(card, entry) if entry.folder else card.chain(entry.cluster) if entry.cluster else []
    return used


def root_slot(card):
    """Where the root folder has room for one more entry; a cluster more if it is full."""
    clusters = card.chain(card.root)
    for cluster in clusters:
        block = card.read(card.at(cluster), card.cluster_bytes)
        for i in range(0, len(block), 32):
            if block[i] in (0, 0xE5):
                return card.at(cluster) + i
    more = card.store(bytes(card.cluster_bytes))
    card.link(clusters[-1], more)
    return card.at(more)


def entry_place(card, wanted):
    """Where in the root folder this 8.3 entry is."""
    for cluster in card.chain(card.root):
        block = card.read(card.at(cluster), card.cluster_bytes)
        for i in range(0, len(block), 32):
            if block[i:i + 32] == wanted.raw:
                return card.at(cluster) + i
    raise Damaged("the new card's root folder changed")


def files_in(entries, path=""):
    for entry in entries:
        if entry.folder:
            yield from files_in(entry.holds, path + entry.name + "/")
        else:
            yield path + entry.name


def files_on(card):
    """Every file on the card, path to size. The engine's temporary files are left out."""
    found, seen, todo = {}, set(), [(card.root, "")]
    while todo:
        cluster, path = todo.pop()
        if cluster in seen:
            raise Damaged("its folders are damaged")
        seen.add(cluster)
        for entry in card.entries(cluster):
            if entry.name.startswith("."):
                continue
            if not entry.folder:
                found[path + entry.name] = entry.size
            elif entry.name.upper() != "TEMP":  # recordings not yet saved with a song
                todo.append((entry.cluster, path + entry.name + "/"))
    return found


def files_in_folder(top):
    """The same of a folder on the disk."""
    found = {}
    for folder, _, names in os.walk(top):
        for name in names:
            path = os.path.join(folder, name)
            found[os.path.relpath(path, top)] = os.lstat(path).st_size
    return found


def name_dropped(old_path, new_path, share):
    """Says which files are only on the old card."""
    kept = set()
    for files in (files_on(Card(new_path, "rb")), files_in_folder(share) if share else {}):
        kept.update((path.upper(), size) for path, size in files.items())
    dropped = sorted(path for path, size in files_on(Card(old_path, "rb")).items()
                     if (path.upper(), size) not in kept and not path.upper().startswith(FOLDER + "/"))
    if not dropped:
        return
    print("card: only on the old card, so not on the new one (it is kept as card.img.prev until the next deploy):")
    for path in dropped[:MOST_NAMED]:
        print("card:   " + path)
    if len(dropped) > MOST_NAMED:
        print("card: and %d more" % (len(dropped) - MOST_NAMED))


def carry(old_path, new_path):
    found, left = old_settings(old_path)
    for line in left:
        print("card settings: left behind, the engine uses its defaults: " + line)
    names = sorted(files_in(found))
    if not names:
        print("card settings: none on the old card to keep")
        return
    card = Card(new_path, "r+b")
    there = folder_of(card, FOLDER)
    if there:
        replaced = clusters_of(card, there)
        found = merged(tree(card, there, FOLDER, [MOST_BYTES], None), found)
        place = entry_place(card, there)
        card.write(place, pointing_to(there.raw, store_folder(card, found, 0), 0))
        for cluster in replaced:
            card.link(cluster, FREE)
    else:
        first = store_folder(card, found, 0)
        now = time.localtime()
        stamp = struct.pack("<HH", now.tm_hour << 11 | now.tm_min << 5 | now.tm_sec // 2,
                            max(now.tm_year - 1980, 0) << 9 | now.tm_mon << 5 | now.tm_mday)
        raw = FOLDER.encode().ljust(11) + bytes([DIRECTORY]) + bytes(10) + stamp + bytes(6)
        card.write(root_slot(card), pointing_to(raw, first, 0))
    card.count_free()
    print("card settings: kept " + ", ".join(names))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("old")
    parser.add_argument("new")
    parser.add_argument("--share", help="the share folder, whose files the engine puts back on the card")
    parser.add_argument("--no-settings", action="store_true", help="carry nothing over")
    args = parser.parse_args()
    # Whatever goes wrong in either, the deploy goes on.
    if not args.no_settings:
        try:
            carry(args.old, args.new)
        except FileNotFoundError as missing:
            print("card settings: none to keep: no %s" % missing.filename)
        except Exception as why:
            print("card settings: NOT kept, the engine starts with its defaults for them: %s" % (why or type(why).__name__))
    try:
        name_dropped(args.old, args.new, args.share)
    except FileNotFoundError:
        pass  # no old card: nothing to drop
    except Exception as why:
        print("card: can't list what is only on the old card: %s" % (why or type(why).__name__))
    return 0


sys.exit(main())
