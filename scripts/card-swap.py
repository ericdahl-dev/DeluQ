#!/usr/bin/env python3
"""Puts a deploy's new card and programs in place on the board without losing a file (Dex xntj4eqj, findings 12 and 13).

    python3 -I card-swap.py look <folder> [--new <card.img>] [--share <folder>]
    python3 -I card-swap.py swap <folder> [--share <folder>] [--no-settings]
    python3 -I card-swap.py back <folder> [--share <folder>]

<folder> is ~/deluq-kiosk: card.img, the programs, and in .new what the deploy brought. hdmi-kiosk-board.sh runs them.

look, while the old engine plays and saves: flushes what was brought to the disk, and compares every file of the old card,
byte by byte, with the one of that path on the new card and in the share. What it finds it notes in .new/look.json, with
each file's entry on the card, which a save changes; one saved just before is read again at the swap all the same. It writes nothing else. It reads a lot, so it is run paced
(card-pace.py).

swap, with the engine stopped, so its saves are all on the card: only what the look didn't find elsewhere, or has changed
since, is read now. In this order:
1. The old card's settings go into the new one (card-settings.py), all of them or none. If the new card is left half
   written, everything stops here.
2. A file that is only on the old card goes into the share, from where the engine puts it on the new card. One the share has in
   another version: the newer of the two keeps the name, the other is beside it as .bak, as the engine's own sync does.
3. card.img.prev, the card before the old one, may go: but only if each of its files was seen elsewhere, by content. If not,
   it is set aside as card.img.keep-<date>, and what only it has is named. Nothing deletes those but you.
4. The old card and programs get .prev names, and the new ones take their places, each by one rename, the card last; the
   folder is flushed after each step. A power cut leaves an old or a new one of each, whole, and both cards.
Whatever goes wrong, the old card and engine are in place, and the exit code is 1.

back: the .prev card and programs in place again, and today's as .prev, so a second back undoes it. What only today's card has
goes into the share first. The card that comes back is not written to.

What could be neither compared nor put into the share is named, and noted in card.img.prev.only, so that the next deploy
keeps that card. Python's standard library only. Tests: scripts/card-swap-test.sh, hdmi-kiosk-test.sh.
"""
import argparse
import errno
import importlib.util
import json
import os
import stat
import struct
import sys
import time

sys.dont_write_bytecode = True  # no __pycache__ among a deploy's files
spec = importlib.util.spec_from_file_location("card_settings", os.path.join(os.path.dirname(os.path.abspath(__file__)), "card-settings.py"))
settings = importlib.util.module_from_spec(spec)
spec.loader.exec_module(settings)

PIECE = 256 * 1024
MOST_NAMED = 40  # files named at once; how many more is said
CARD, PREVIOUS, NOTE = "card.img", "card.img.prev", "card.img.prev.only"
PROGRAMS = ("deluq", "deluq-bounce", "HdmiKiosk")  # the ones whose old version is kept too; deluq-bounce is the export's
TEMPORARY = ".deluq-carry.tmp"
# Seconds before the look that a file must have been saved for what the look found to count: FAT's clock has steps of two, so one
# saved again right after, as big and in the same place, has the same entry.
SETTLED = 5
UNREADABLE = "(the card can't be read)"


class File:
    """A file on a card image."""

    def __init__(self, card, path, entry):
        self.card, self.path, self.entry, self.size = card, path, entry, entry.size
        self.mark = entry.raw.hex()  # a save changes it: the time, the first cluster or the size

    @property
    def modified(self):
        clock, date = struct.unpack_from("<HH", self.entry.raw, 22)
        try:
            return time.mktime((1980 + (date >> 9), date >> 5 & 15, date & 31, clock >> 11, clock >> 5 & 63, (clock & 31) * 2, 0, 0, -1))
        except (OverflowError, ValueError):
            return 0

    def pieces(self):
        """What it holds, its clusters read together where they lie together."""
        left, chain = self.size, self.card.chain(self.entry.cluster) if self.size else []
        if len(chain) * self.card.cluster_bytes < left:
            raise settings.Damaged("its place on the card is damaged")
        most = max(PIECE // self.card.cluster_bytes, 1)
        while left:
            run = 1
            while run < min(most, len(chain)) and chain[run] == chain[0] + run:
                run += 1
            data = self.card.read_file(self.card.at(chain[0]), run * self.card.cluster_bytes)[:left]
            del chain[:run]
            left -= len(data)
            yield data


def files_of(path):
    """Every file on a card image by its path, upper case. The engine's temporary files and SETTINGS are left out; the
    recordings of songs not yet saved (TEMP) are not."""
    card = settings.Card(path, "rb")
    found, seen, todo = {}, set(), [(card.root, "")]
    while todo:
        cluster, folder = todo.pop()
        if cluster in seen:
            raise settings.Damaged("its folders are damaged")
        seen.add(cluster)
        for entry in card.entries(cluster):
            if entry.name.startswith(".") or not folder and entry.folder and entry.name.upper() == settings.FOLDER:
                continue
            if entry.folder:
                if entry.cluster:
                    todo.append((entry.cluster, folder + entry.name + "/"))
            else:
                found[(folder + entry.name).upper()] = File(card, folder + entry.name, entry)
    return found


def disk_pieces(file):
    while True:
        data = file.read(PIECE)
        if not data:
            return
        yield data


def same(one, other):
    """Whether two runs of pieces are the same bytes, however each is cut."""
    a = b = b""
    while True:
        a, b = a or next(one, b""), b or next(other, b"")
        if not a or not b:
            return a == b
        size = min(len(a), len(b))
        if a[:size] != b[:size]:
            return False
        a, b = a[size:], b[size:]


class Share:
    """The shared folder. Paths are found in any case, as on a card; links are never followed."""

    def __init__(self, top):
        self.top = top if top and os.path.isdir(top) else None

    def find(self, path):
        """The file's place and its folder's; None for what isn't there."""
        folder = self.top
        *folders, name = path.split("/")
        for part in folders:
            folder = folder and self.step(folder, part, stat.S_ISDIR)
        return folder and self.step(folder, name, stat.S_ISREG), folder

    def step(self, folder, name, kind):
        for there in (name, *(n for n in os.listdir(folder) if n.upper() == name.upper())):
            place = os.path.join(folder, there)
            try:
                if kind(os.lstat(place).st_mode):
                    return place
            except FileNotFoundError:
                continue
        return None

    def holds(self, place, file):
        """Whether this file of the share is the card's."""
        with open(place, "rb", buffering=0, opener=lambda p, flags: os.open(p, flags | os.O_NOFOLLOW)) as there:
            return os.fstat(there.fileno()).st_size == file.size and same(file.pieces(), disk_pieces(there))

    def baks(self, name):
        yield name + ".bak"
        for number in range(1, 1000):
            yield "%s.%d.bak" % (name, number)

    def has(self, file):
        """The place that has the card's file: under its name, or as a .bak of it."""
        if not self.top:
            return None
        place, folder = self.find(file.path)
        if place and self.holds(place, file):
            return place
        for bak in self.baks(os.path.basename(file.path)) if folder else ():
            place = os.path.join(folder, bak)
            if not os.path.lexists(place):
                return None
            if os.path.isfile(place) and not os.path.islink(place) and self.holds(place, file):
                return place
        return None

    def put(self, file, on_new_card):
        """The card's file into the share, flushed; where it is now."""
        if not self.top:
            raise OSError(errno.ENOENT, "no shared folder")
        folder = self.top
        *folders, name = file.path.split("/")
        for part in folders:
            if part in ("", ".", ".."):
                raise settings.Damaged("its path can't be used")
            there = self.step(folder, part, stat.S_ISDIR)
            if not there:
                there = os.path.join(folder, part)
                os.mkdir(there)
                flush(folder)
            folder = there
        temporary = os.path.join(folder, TEMPORARY)
        if os.path.lexists(temporary):
            os.unlink(temporary)
        try:
            with open(temporary, "xb") as out:
                for piece in file.pieces():
                    out.write(piece)
                out.flush()
                os.utime(out.fileno(), (file.modified, file.modified))
                os.fsync(out.fileno())
            there = self.step(folder, name, stat.S_ISREG)
            if there and os.lstat(there).st_mtime <= file.modified + 2:  # FAT's times are two seconds apart
                self.beside(there, folder, os.path.basename(there))
                os.replace(temporary, there)  # what was there has a second name now
                place = there
            elif there or on_new_card:  # the share's newer one, or the deploy's own, keeps the name
                place = self.beside(temporary, folder, name)
            else:
                place = os.path.join(folder, name)
                os.link(temporary, place)  # never over anything
            flush(folder)
            return place
        finally:
            if os.path.lexists(temporary):
                os.unlink(temporary)

    def beside(self, place, folder, name):
        """A second name, the first .bak that is free."""
        for bak in self.baks(name):
            try:
                os.link(place, os.path.join(folder, bak))
                return os.path.join(folder, bak)
            except FileExistsError:
                continue
        raise OSError(errno.EEXIST, "a thousand .bak files")


def flush(path):
    """A file, or a folder's names, onto the disk."""
    place = os.open(path, os.O_RDONLY)
    try:
        os.fsync(place)
    finally:
        os.close(place)


def identity(path):
    try:
        there = os.stat(path)
        return [there.st_ino, there.st_size]
    except FileNotFoundError:
        return None


def noted(path):
    try:
        with open(path) as file:
            found = json.load(file)
        return found if isinstance(found, dict) else {}
    except (OSError, ValueError):
        return {}


def note(path, what):
    with open(path + ".tmp", "w") as file:
        json.dump(what, file)
        file.flush()
        os.fsync(file.fileno())
    os.replace(path + ".tmp", path)


def name(paths, head):
    print(head)
    for path in paths[:MOST_NAMED]:
        print("card:   " + path)
    if len(paths) > MOST_NAMED:
        print("card:   and %d more" % (len(paths) - MOST_NAMED))


def why(problem):
    return "%s" % (problem or type(problem).__name__)


def elsewhere(file, cards, share):
    """Where the same file is: a card's number among these, a place in the share, or None."""
    for number, card in enumerate(cards):
        there = card.get(file.path.upper())
        if there and there.size == file.size and same(file.pieces(), there.pieces()):
            return number
    return share.has(file)


def look(folder, new_path, share):
    """Compares the old card, and the one before it, with all that stays."""
    notes = {"at": time.time(), "old": identity(os.path.join(folder, CARD)), "new": identity(new_path), "found": {}, "only": {}}
    try:
        new = files_of(new_path)
    except settings.Damaged as problem:
        print("card: the new card can't be read: %s" % why(problem))
        return 1
    if notes["old"]:
        try:
            old = files_of(os.path.join(folder, CARD))
            for key, file in old.items():
                try:
                    where = elsewhere(file, [new], share)
                except (settings.Damaged, OSError):
                    where = None  # half-saved now, perhaps: read again with the engine stopped
                if where is None:
                    notes["only"][key] = file.mark
                else:
                    there = None if where == 0 else [where, os.lstat(where).st_size, os.lstat(where).st_mtime_ns]
                    notes["found"][key] = [file.mark, there]
        except settings.Damaged as problem:
            print("card: the old card can't be read: %s" % why(problem))
    notes["previous"] = look_previous(folder, new_path, share)
    note(os.path.join(folder, ".new", "look.json"), notes)
    print("card: %d files of the old card compared; %d are neither on the new one nor in the share" %
          (len(notes["found"]) + len(notes["only"]), len(notes["only"])))
    return 0


def look_previous(folder, new_path, share):
    """What only card.img.prev has, which goes if that is nothing. A list from its own swap saves reading all of it."""
    previous = os.path.join(folder, PREVIOUS)
    which = identity(previous)
    if not which or which in (identity(os.path.join(folder, CARD)), identity(new_path)):
        return {"card": which, "only": []}
    written = noted(os.path.join(folder, NOTE))
    if written.get("card") == which and written.get("only") == []:
        return {"card": which, "only": []}
    only = []
    try:
        files = files_of(previous)
        if written.get("card") == which and UNREADABLE not in written["only"]:
            only = [p for p in written["only"] if p.upper() not in files]  # the settings, say
            files = {k: f for k, f in files.items() if k in {p.upper() for p in written["only"]}}
        cards = []
        for path in (new_path, os.path.join(folder, CARD)):
            try:
                cards.append(files_of(path))
            except (settings.Damaged, OSError):
                pass
        for file in files.values():
            try:
                if elsewhere(file, cards, share) is None:
                    only.append(file.path)
            except (settings.Damaged, OSError) as problem:
                only.append("%s (%s)" % (file.path, why(problem)))
    except settings.Damaged:
        only = [UNREADABLE]
    return {"card": which, "only": sorted(only)}


def secure(folder, new_path, share, notes):
    """Sees to it that each file of the old card is on the new one or in the share. What couldn't be."""
    old_path = os.path.join(folder, CARD)
    if not os.path.exists(old_path):
        return []
    known = notes if notes.get("old") == identity(old_path) and notes.get("new") == identity(new_path) else {}
    only, carried, new = [], [], None
    try:
        new, old = files_of(new_path), files_of(old_path)
    except settings.Damaged as problem:
        print("card: the old card can't be read, so what only it has isn't known: %s" % why(problem))
        return [UNREADABLE]
    for key, file in sorted(old.items()):
        try:
            mark, there = known.get("found", {}).get(key, (None, None))
            settled = file.modified + SETTLED < known.get("at", 0)
            if settled and mark == file.mark and (not there or unchanged(*there)):
                continue
            if not (settled and known.get("only", {}).get(key) == file.mark) and elsewhere(file, [new], share) is not None:
                continue
            place = share.has(file) or share.put(file, key in new)
            carried.append("%s: %s" % (file.path, os.path.relpath(place, share.top)))
        except (settings.Damaged, OSError, ValueError) as problem:
            only.append("%s (%s)" % (file.path, why(problem)))
    if carried:
        name(carried, "card: only on the old card, so put into the shared folder (the engine copies from there what belongs on its card, but no .bak):")
    if only:
        name(only, "card: only on the old card, and it couldn't be put into the shared folder:")
    return only


def unchanged(place, size, modified):
    try:
        there = os.lstat(place)
        return stat.S_ISREG(there.st_mode) and [there.st_size, there.st_mtime_ns] == [size, modified]
    except OSError:
        return False


def set_aside(folder, notes):
    """The card before the old one kept under a name of its own, if it has something nobody else has."""
    previous = os.path.join(folder, PREVIOUS)
    which = identity(previous)
    if not which or which == identity(os.path.join(folder, CARD)):
        return
    seen = notes.get("previous", {})
    only = seen.get("only") if seen.get("card") == which else ["(it wasn't compared)"]
    if only == []:
        return
    stamp = time.strftime("card.img.keep-%Y%m%d-%H%M%S")
    os.rename(previous, os.path.join(folder, stamp))
    name(only, "card: the card before the old one has what nothing else has, so it is kept as %s until you delete it:" % stamp)


def second_name(folder, path, previous):
    """previous: another name for the file at path, in one step. Nothing if there is none at path."""
    place = os.path.join(folder, path)
    if os.path.exists(place):
        link = os.path.join(folder, "." + previous + ".tmp")
        if os.path.lexists(link):
            os.unlink(link)
        os.link(place, link)
        os.replace(link, os.path.join(folder, previous))


def swap(folder, share, keep_settings):
    brought = os.path.join(folder, ".new")
    new_path = os.path.join(brought, CARD)
    notes = noted(os.path.join(brought, "look.json"))
    if not notes:
        print("card: the cards weren't compared, so nothing is changed")
        return 1
    old_path = os.path.join(folder, CARD)
    try:
        kept = settings.keep(old_path, new_path) if keep_settings and os.path.exists(old_path) else True
    except settings.HalfWritten as problem:
        print("card settings: %s. Nothing is changed" % why(problem))
        return 1
    only = secure(folder, new_path, share, notes) + ([] if kept else [settings.FOLDER])
    if os.path.exists(old_path):
        note(os.path.join(folder, NOTE), {"card": identity(old_path), "only": only})
        set_aside(folder, notes)
        for program in PROGRAMS:
            second_name(folder, program, program + ".prev")
        second_name(folder, CARD, PREVIOUS)
        flush(folder)
    # The card last: until then the old one is in place, which has everything, and the new engine plays it as well.
    try:
        for file in sorted(f.name for f in os.scandir(brought) if f.is_file(follow_symlinks=False)):
            if file not in (CARD, "look.json"):
                os.replace(os.path.join(brought, file), os.path.join(folder, file))
        flush(folder)
        os.replace(new_path, old_path)
    except OSError as problem:
        for program in PROGRAMS:
            second_name(folder, program + ".prev", program)
        flush(folder)
        print("card: %s. The old engine is back in place" % why(problem))
        return 1
    flush(folder)
    print("card: the new card and engine are in place")
    return 0


def back(folder, share):
    for need in (PREVIOUS, "deluq.prev"):
        if not os.path.exists(os.path.join(folder, need)):
            print("card: no %s: there is nothing to go back to" % need)
            return 1
    notes = noted(os.path.join(folder, ".new", "look.json"))
    # Today's settings are only on today's card, which becomes .prev: say so there, so that it isn't dropped.
    only = secure(folder, os.path.join(folder, PREVIOUS), share, notes) + [settings.FOLDER]
    note(os.path.join(folder, NOTE), {"card": identity(os.path.join(folder, CARD)), "only": only})
    for file in (CARD, *PROGRAMS):
        place, previous, today = (os.path.join(folder, n) for n in (file, file + ".prev", "." + file + ".today"))
        if os.path.exists(previous) and os.path.exists(place):
            if os.path.lexists(today):
                os.unlink(today)
            os.link(place, today)
            os.replace(previous, place)
            os.replace(today, previous)
            flush(folder)
    print("card: the card and engine before this one are in place again; back once more undoes it")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("what", choices=("look", "swap", "back"))
    parser.add_argument("folder")
    parser.add_argument("--new", help="look: the card to compare with (.new/card.img)")
    parser.add_argument("--share", help="the share folder, whose files the engine puts on its card")
    parser.add_argument("--no-settings", action="store_true", help="swap: leave the old card's settings behind")
    args = parser.parse_args()
    share = Share(args.share)
    if args.what == "look":
        brought = os.path.join(args.folder, ".new")
        for file in os.scandir(brought):
            if file.is_file(follow_symlinks=False):
                flush(file.path)
        flush(brought)
        return look(args.folder, args.new or os.path.join(brought, CARD), share)
    if args.what == "back":
        return back(args.folder, share)
    return swap(args.folder, share, not args.no_settings)


if __name__ == "__main__":
    sys.exit(main())
