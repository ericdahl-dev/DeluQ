#!/bin/sh
# Builds the engine's card image (label DELUGE): the repo's card folder (deluge/tests/unit/headless/card), then
# an extra folder's contents merged over it (a file in both: the extra folder's wins), then a start song copied in as
# SONGS/HEADLESS.XML, the song the engine loads at start. With no extra folder: 192 MiB, the repo's card alone. With one:
# sized to fit it plus 64 MiB free for saving songs, never under 192 MiB.
# Its clusters are 32 KiB, as a Deluge's own card has: a playing sample holds the cluster it is in and the next one, and
# the next must be read before the first has played, so with small clusters a few voices of wide samples cut out (Dex
# 6es2yqh8: 4 KiB is 23 ms of 44.1 kHz stereo, shared by every voice that streams; 512 bytes is less than one render).
# FAT16, which is what 32 KiB clusters make of a card this size (FAT32 has 65525 clusters or more: over 2 GiB); a folder
# that needs more than that gets FAT32. The image is checked to be so, or there is none.
# Each file and folder is allowed 32 KiB of slack for its last cluster.
# Left off the card: the extra folder's top-level dotfiles (.DS_Store), ._* files, __MACOSX/ and tools/ (the folder's
# own helper scripts). Junk deeper down is copied: hdmi-kiosk.sh's rsync leaves it out before this runs.
# The extra folder (e.g. Synthstrom's factory KITS, SYNTHS, SAMPLES and your own SONGS) stays outside the repo: its
# content is never committed. Needs mkfs.fat (dosfstools) and mcopy (mtools).
# Usage: scripts/card-image.sh <image> [<extra folder> [<start song, relative to the extra folder>]]
# Tests: scripts/card-image-test.sh.
set -e
[ -n "$1" ] || { echo "Usage: $0 <image> [<extra folder> [<start song>]]" >&2; exit 2; }
out=$1 extra=$2 song=$3
card=$(cd "$(dirname "$0")/../deluge/tests/unit/headless/card" && pwd)
if [ -n "$extra" ] && [ ! -d "$extra" ]; then
	echo "card-image: the extra folder $extra isn't there" >&2
	exit 1
fi
if [ -n "$song" ] && [ ! -f "$extra/$song" ]; then
	echo "card-image: the start song $song isn't in $extra" >&2
	exit 1
fi

# entries <folder>: its top-level entries that go on the card, one a line.
entries() {
	find "$1" -mindepth 1 -maxdepth 1 ! -name '.*' ! -name tools ! -name __MACOSX
}

kib=196608
if [ -n "$extra" ]; then
	bytes=$(entries "$extra" | while IFS= read -r e; do find "$e" -type f -exec wc -c {} +; done |
		awk '$2 != "total" { n += $1 } END { print n + 0 }')
	entries=$(entries "$extra" | while IFS= read -r e; do find "$e"; done | wc -l)
	need=$(((bytes / 1024 + entries * 32 + 65536 + 1023) / 1024 * 1024))
	[ $need -gt $kib ] && kib=$need
fi

rm -f "$out"
trap 'rm -f "$out"' EXIT
# FAT16 has at most 65524 clusters: 2047 MiB of them, with room for its tables. FAT32's fewest, with room for its own, is
# 2056 MiB.
fat=16
if [ $kib -gt 2096128 ]; then
	fat=32
	[ $kib -gt 2105344 ] || kib=2105344
fi
mkfs.fat -C -F $fat -s 64 -n DELUGE "$out" $kib > /dev/null
# What it is, by its own first sector: 512-byte sectors, 64 a cluster, and FAT16's sectors a table (0 on FAT32), then by
# the number of clusters, which is what decides it (a FAT16 card of fewer than 4085 is read as FAT12).
word() { od -An -v -j "$1" -N "$2" -t "u$2" "$out" | tr -d ' '; }
sectors=$(word 19 2)
[ "$sectors" != 0 ] || sectors=$(word 32 4)
made=16 table=$(word 22 2)
[ "$table" != 0 ] || { made=32; table=$(word 36 4); }
clusters=$(((sectors - $(word 14 2) - $(word 16 1) * table - $(word 17 2) / 16) / 64))
if [ "$(word 11 2)" != 512 ] || [ "$(word 13 1)" != 64 ] || [ $made != $fat ] || [ $clusters -lt 4085 ] ||
	{ [ $fat = 16 ] && [ $clusters -gt 65524 ]; } || { [ $fat = 32 ] && [ $clusters -lt 65525 ]; }; then
	echo "card-image: mkfs.fat didn't make a FAT$fat card of 32 KiB clusters (FAT$made, $(word 13 1) sectors a cluster, $clusters clusters)" >&2
	exit 1
fi
mcopy -s -i "$out" "$card"/* ::
# -D o: a file already on the card is overwritten, without asking.
if [ -n "$extra" ]; then
	entries "$extra" | while IFS= read -r e; do
		mcopy -s -D o -i "$out" "$e" :: < /dev/null || exit 1
	done
fi
[ -z "$song" ] || mcopy -D o -i "$out" "$extra/$song" ::SONGS/HEADLESS.XML < /dev/null
trap - EXIT
