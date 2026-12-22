#!/bin/sh
# Builds the engine's card image (FAT32, label DELUGE): the repo's card folder (deluge/tests/unit/headless/card), then
# an extra folder's contents merged over it (a file in both: the extra folder's wins), then a start song copied in as
# SONGS/HEADLESS.XML, the song the engine loads at start. With no extra folder: 64 MiB, the repo's card alone, as
# before. With one: sized to fit it plus 64 MiB free for saving songs, never under 64 MiB. Each file and folder is
# allowed 32 KiB of slack for its last cluster: generous, since mkfs.fat picks 4 KiB clusters at these sizes.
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

kib=65536
if [ -n "$extra" ]; then
	bytes=$(entries "$extra" | while IFS= read -r e; do find "$e" -type f -exec wc -c {} +; done |
		awk '$2 != "total" { n += $1 } END { print n + 0 }')
	entries=$(entries "$extra" | while IFS= read -r e; do find "$e"; done | wc -l)
	need=$(((bytes / 1024 + entries * 32 + 65536 + 1023) / 1024 * 1024))
	[ $need -gt $kib ] && kib=$need
fi

rm -f "$out"
trap 'rm -f "$out"' EXIT
mkfs.fat -C -F 32 -n DELUGE "$out" $kib > /dev/null
mcopy -s -i "$out" "$card"/* ::
# -D o: a file already on the card is overwritten, without asking.
if [ -n "$extra" ]; then
	entries "$extra" | while IFS= read -r e; do
		mcopy -s -D o -i "$out" "$e" :: < /dev/null || exit 1
	done
fi
[ -z "$song" ] || mcopy -D o -i "$out" "$extra/$song" ::SONGS/HEADLESS.XML < /dev/null
trap - EXIT
