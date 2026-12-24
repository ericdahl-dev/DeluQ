#!/bin/sh
# Checks card-image.sh: the card image from the repo's card folder alone, with an extra folder and a start song, grown
# to fit big extra content, and a missing start song. Fixtures are small dummy files made here. Needs sh, mtools and
# dosfstools (mkfs.fat): run it in deluge-host or on the devvm, as CI does.
# Usage: scripts/card-image-test.sh
cd "$(dirname "$0")" || exit 1
IMAGE=$PWD/card-image.sh
CARD=$PWD/../deluge/tests/unit/headless/card
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; failed=1; }
# kib <file>: its size in KiB.
kib() { echo $(($(wc -c < "$1") / 1024)); }
# listing <image>: every path on it, sorted.
listing() { mdir -/ -b -i "$1" :: 2> /dev/null | sed 's,^::/,,; s,/$,,' | sort; }

# format <image>: its cluster size, its file system and whether it is sound, as fsck.fat finds them.
format() {
	fsck.fat -n -v "$1" > "$T/fsck" 2>&1 && sound=sound || sound=damaged
	bytes=$(sed -n 's/^ *\([0-9]*\) bytes per cluster$/\1/p' "$T/fsck")
	bits=$(sed -n 's/.*[ (]\([0-9]*\)[ -]bit.* entries.*/\1/p; s/^ *2 FATs, \([0-9]*\) bit entries.*/\1/p' "$T/fsck" | head -1)
	echo "$bytes FAT$bits $sound"
}

# No extra folder: 192 MiB with the repo's card on it.
if sh "$IMAGE" "$T/plain.img" > "$T/said" 2>&1; then ok "builds with no extra folder"; else bad "no extra: $(cat "$T/said")"; fi
[ "$(kib "$T/plain.img")" = 196608 ] && ok "192 MiB" || bad "size $(kib "$T/plain.img") KiB"
[ "$(format "$T/plain.img")" = "32768 FAT16 sound" ] && ok "32 KiB clusters, FAT16, sound" || bad "format: $(format "$T/plain.img") $(cat "$T/fsck")"
(cd "$CARD" && find . -mindepth 1 | sed 's,^\./,,' | sort) > "$T/want"
listing "$T/plain.img" > "$T/got"
cmp -s "$T/want" "$T/got" && ok "holds the repo's card" || bad "listing: $(diff "$T/want" "$T/got")"
mtype -i "$T/plain.img" ::SONGS/HEADLESS.XML > "$T/song" 2> /dev/null
cmp -s "$T/song" "$CARD/SONGS/HEADLESS.XML" && ok "the built-in start song" || bad "SONGS/HEADLESS.XML differs"

# An extra folder and a start song: the extra files beside the repo's, the chosen song as SONGS/HEADLESS.XML.
mkdir -p "$T/extra/SONGS" "$T/extra/KITS/DRUMS" "$T/extra/SAMPLES"
echo '<song name="demo"/>' > "$T/extra/SONGS/DEMO.XML"
echo '<kit/>' > "$T/extra/KITS/DRUMS/KIT001.XML"
echo 'not a wav' > "$T/extra/SAMPLES/KICK.WAV"
if sh "$IMAGE" "$T/extra.img" "$T/extra" SONGS/DEMO.XML > "$T/said" 2>&1; then ok "builds with extra and a start song"; else bad "extra: $(cat "$T/said")"; fi
mtype -i "$T/extra.img" ::SONGS/HEADLESS.XML > "$T/song" 2> /dev/null
cmp -s "$T/song" "$T/extra/SONGS/DEMO.XML" && ok "the start song is SONGS/HEADLESS.XML" || bad "start song: $(cat "$T/song")"
listing "$T/extra.img" > "$T/got"
for f in SONGS/DEMO.XML KITS/DRUMS/KIT001.XML SAMPLES/KICK.WAV SAVED/PRE0003.XML HEADLESS.TXT; do
	grep -qx "$f" "$T/got" && ok "has $f" || bad "missing $f: $(cat "$T/got")"
done
mtype -i "$T/extra.img" ::KITS/DRUMS/KIT001.XML | cmp -s - "$T/extra/KITS/DRUMS/KIT001.XML" && ok "extra file intact" ||
	bad "KIT001.XML differs"

# The extra folder's own SONGS/HEADLESS.XML replaces the built-in one when no start song is named.
echo '<song name="extra own"/>' > "$T/extra/SONGS/HEADLESS.XML"
sh "$IMAGE" "$T/own.img" "$T/extra" > "$T/said" 2>&1 || bad "own: $(cat "$T/said")"
mtype -i "$T/own.img" ::SONGS/HEADLESS.XML | cmp -s - "$T/extra/SONGS/HEADLESS.XML" &&
	ok "the extra folder's HEADLESS.XML beats the built-in" || bad "own HEADLESS.XML not used"
# ...and a named start song beats both.
sh "$IMAGE" "$T/both.img" "$T/extra" SONGS/DEMO.XML > "$T/said" 2>&1 || bad "both: $(cat "$T/said")"
mtype -i "$T/both.img" ::SONGS/HEADLESS.XML | cmp -s - "$T/extra/SONGS/DEMO.XML" &&
	ok "the start song beats the extra folder's HEADLESS.XML" || bad "start song not used over HEADLESS.XML"
rm -f "$T/extra/SONGS/HEADLESS.XML" "$T"/*.img

# Big extra content: the image grows to fit it, with room left for saving songs.
mkdir -p "$T/big/SAMPLES"
for i in 1 2 3 4 5 6 7 8; do head -c 26214400 /dev/zero > "$T/big/SAMPLES/S$i.WAV"; done
if sh "$IMAGE" "$T/big.img" "$T/big" > "$T/said" 2>&1; then ok "builds with 200 MiB of extra"; else bad "big: $(cat "$T/said")"; fi
size=$(kib "$T/big.img")
[ "$size" -gt 196608 ] && ok "grows past 192 MiB ($size KiB)" || bad "did not grow: $size KiB"
[ "$(listing "$T/big.img" | grep -c '^SAMPLES/S.\.WAV$')" = 8 ] && ok "every big file on it" || bad "big files: $(listing "$T/big.img")"
# Room for saving songs: the free bytes on mdir's last line.
freebytes=$(mdir -i "$T/big.img" :: 2> /dev/null | sed -n 's/ bytes free//p' | tr -d ' ')
[ "$(format "$T/big.img")" = "32768 FAT16 sound" ] && ok "32 KiB clusters still" || bad "format: $(format "$T/big.img")"
[ "${freebytes:-0}" -ge 60000000 ] && ok "room left to save songs ($freebytes bytes free)" || bad "free: $freebytes"
rm -f "$T"/*.img

# Many small files: each takes a whole 32 KiB cluster, and there is still room for saving songs.
mkdir -p "$T/small/KITS"
i=0; while [ $i -lt 4500 ]; do echo x > "$T/small/KITS/K$i.XML"; i=$((i + 1)); done
sh "$IMAGE" "$T/small.img" "$T/small" > "$T/said" 2>&1 || bad "small: $(cat "$T/said")"
freebytes=$(mdir -i "$T/small.img" :: 2> /dev/null | sed -n 's/ bytes free//p' | tr -d ' ')
[ "${freebytes:-0}" -ge 60000000 ] && ok "room left beside 4500 small files ($freebytes bytes free)" || bad "small files: $freebytes free"
rm -f "${T:?}/small.img"

# More than FAT16 holds: FAT32, of 32 KiB clusters too. The folder is one sparse file, and nothing is copied (an mcopy
# that does nothing), so it takes no room here.
mkdir -p "$T/huge/SAMPLES" "$T/fake"
truncate -s 2200M "$T/huge/SAMPLES/HUGE.WAV"
printf '#!/bin/sh\nexit 0\n' > "$T/fake/mcopy"; chmod +x "$T/fake/mcopy"
PATH="$T/fake:$PATH" sh "$IMAGE" "$T/huge.img" "$T/huge" > "$T/said" 2>&1 && [ "$(format "$T/huge.img")" = "32768 FAT32 sound" ] &&
	ok "past 2 GiB: FAT32, 32 KiB clusters" || bad "huge: $(cat "$T/said") $(format "$T/huge.img")"
rm -f "${T:?}/huge.img" "${T:?}/huge/SAMPLES/HUGE.WAV"
# An mkfs.fat that makes anything else: no image, and it says what it got.
cat > "$T/fake/mkfs.fat" <<EOF
#!/bin/sh
for out; do case \$out in *.img) break ;; esac; done
PATH="$PATH" exec mkfs.fat -C -F 32 -s 1 -n DELUGE "\$out" 65536
EOF
chmod +x "$T/fake/mkfs.fat"
if PATH="$T/fake:$PATH" sh "$IMAGE" "$T/wrong.img" > "$T/said" 2>&1; then bad "small clusters pass"; else ok "a card of other clusters fails the build"; fi
grep -q "FAT32, 1 sectors a cluster" "$T/said" && [ ! -e "$T/wrong.img" ] && ok "says what it got, leaves no image" || bad "wrong: $(cat "$T/said")"

# A folder holding only dotfiles (a Mac's .DS_Store) adds nothing: the repo's card alone.
mkdir -p "$T/dots"
echo junk > "$T/dots/.DS_Store"
if sh "$IMAGE" "$T/dots.img" "$T/dots" > "$T/said" 2>&1; then ok "builds with a dotfiles-only folder"; else bad "dots: $(cat "$T/said")"; fi
(cd "$CARD" && find . -mindepth 1 | sed 's,^\./,,' | sort) > "$T/want"
listing "$T/dots.img" > "$T/got"
cmp -s "$T/want" "$T/got" && ok "dotfiles stay off the card" || bad "dots listing: $(diff "$T/want" "$T/got")"

# Top-level dotfiles, tools/, __MACOSX/ and ._* files are left off; the rest goes on.
mkdir -p "$T/junk/tools" "$T/junk/__MACOSX" "$T/junk/KITS"
echo x > "$T/junk/tools/fetch.sh"
echo x > "$T/junk/__MACOSX/x"
echo x > "$T/junk/._KITS"
echo x > "$T/junk/.hidden"
echo '<kit/>' > "$T/junk/KITS/K.XML"
sh "$IMAGE" "$T/junk.img" "$T/junk" > "$T/said" 2>&1 || bad "junk: $(cat "$T/said")"
listing "$T/junk.img" > "$T/got"
grep -qx KITS/K.XML "$T/got" && ok "KITS goes on" || bad "KITS missing: $(cat "$T/got")"
grep -Eq '^(tools|__MACOSX|\._KITS|\.hidden)' "$T/got" && bad "junk on the card: $(cat "$T/got")" || ok "tools, __MACOSX, ._* and dotfiles left off"
rm -f "$T"/*.img

# A start song that isn't there fails, says which, and leaves no image.
if sh "$IMAGE" "$T/none.img" "$T/extra" SONGS/NOPE.XML > "$T/said" 2>&1; then bad "a missing start song exits 0"; else ok "a missing start song fails"; fi
grep -q "SONGS/NOPE.XML" "$T/said" && ok "names the missing song" || bad "message: $(cat "$T/said")"
[ ! -e "$T/none.img" ] && ok "leaves no image" || bad "left an image"
# So does an extra folder that isn't there.
if sh "$IMAGE" "$T/none.img" "$T/nowhere" > "$T/said" 2>&1; then bad "a missing extra folder exits 0"; else ok "a missing extra folder fails"; fi
grep -q "$T/nowhere" "$T/said" && ok "names the missing folder" || bad "message: $(cat "$T/said")"

[ $failed = 0 ] && echo "all passed"
exit $failed
