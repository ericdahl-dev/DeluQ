#!/bin/sh
# Builds the engine's card image (FAT32, label DELUGE): the repo's card folder (deluge/tests/unit/headless/card), then
# an extra folder's contents merged over it (a file in both: the extra folder's wins), then a start song copied in as
# SONGS/HEADLESS.XML, the song the engine loads at start. With no extra folder: 64 MiB, the repo's card alone, as
# before. With one: sized to fit it (each file and folder given a whole 32 KiB cluster, the most mkfs.fat picks below
# 32 GiB) plus 64 MiB free for saving songs, never under 64 MiB.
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

kib=65536
if [ -n "$extra" ]; then
	bytes=$(find "$extra" -type f -exec wc -c {} + | awk '$2 != "total" { n += $1 } END { print n + 0 }')
	entries=$(find "$extra" | wc -l)
	need=$(((bytes / 1024 + entries * 32 + 65536 + 1023) / 1024 * 1024))
	[ $need -gt $kib ] && kib=$need
fi

rm -f "$out"
trap 'rm -f "$out"' EXIT
mkfs.fat -C -F 32 -n DELUGE "$out" $kib > /dev/null
mcopy -s -i "$out" "$card"/* ::
# -D o: a file already on the card is overwritten, without asking.
if [ -n "$extra" ] && [ -n "$(ls -A "$extra")" ]; then
	mcopy -s -D o -i "$out" "$extra"/* :: < /dev/null
fi
[ -z "$song" ] || mcopy -D o -i "$out" "$extra/$song" ::SONGS/HEADLESS.XML < /dev/null
trap - EXIT
