#!/bin/sh
# Checks card-settings.py, which carries the card's SETTINGS folder from the board's old card image to a deploy's new
# one (Dex pbcoalp8), on real FAT32 images made here with card-image.sh, mkfs.fat and mtools: what arrives, which file
# wins, what a damaged file or image does (never an error, never a changed new card), and that nothing else on the card
# moves. hdmi-kiosk-test.sh runs whole deploys. Needs sh, python3, mtools and dosfstools: run it in deluge-host, as CI
# does.
# Usage: scripts/card-settings-test.sh
cd "$(dirname "$0")" || exit 1
TOOL=$PWD/card-settings.py
IMAGE=$PWD/card-image.sh
failed=0
T=$(mktemp -d) && [ -d "$T" ] || exit 1
trap 'rm -rf "$T"' EXIT

ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; failed=1; }
listing() { mdir -/ -b -i "$1" :: 2> /dev/null | sed 's,^::/,,; s,/$,,' | sort; }
# card <image> [<extra folder>]: a card image as a deploy builds it.
card() { sh "$IMAGE" "$@" || bad "building $1"; }
# put <image> <file> <path on the card>: as the engine would save it there (folders made as needed).
put() {
	d=$(dirname "$3")
	while [ "$d" != . ]; do echo "$d"; d=$(dirname "$d"); done | sort | while read -r d; do mmd -D s -i "$1" "::$d" > /dev/null 2>&1; done
	mcopy -D o -i "$1" "$2" "::$3" || bad "putting $3 on $1"
}
# holds <image> <path> <file>: whether the card's file is that file.
holds() { mtype -i "$1" "::$2" 2> /dev/null | cmp -s - "$3"; }
# carry <old> <new>: the tool, its output in $T/said. It must exit 0 whatever it finds, and leave a sound card.
carry() {
	python3 -I "$TOOL" "$1" "$2" > "$T/said" 2>&1 || bad "exits $? ($(cat "$T/said"))"
	[ ! -f "$2" ] || [ "${3:-}" = unchecked ] || fsck.fat -n "$2" > "$T/fsck" 2>&1 || bad "fsck.fat: $(cat "$T/fsck")"
}
# features <file> <glue> [<limiter>]: a community features file as the engine writes it, with the master glue's switch.
features() {
	printf '<?xml version="1.0" encoding="UTF-8"?>\n<runtimeFeatureSettings\n\tfirmwareVersion="c1.4.0"\n\tearliestCompatibleFirmware="4.1.3"\n\tstartupSong="SONGS/A > B.XML">\n\t<setting name="masterGlue" value="%s"></setting>\n\t<setting name="masterLimiter" value="%s"></setting>\n</runtimeFeatureSettings>\n' "$2" "${3:-0}" > "$1"
}

# The settings arrive, names and bytes, folders in the folder too (the firmware keeps its favorites in one), and nothing else on the new card changes.
features "$T/on.xml" 1 1
echo '<midiDevices firmwareVersion="c1.4.0"></midiDevices>' > "$T/midi.xml"
echo '<list><item position="1"/></list>' > "$T/fav.xml"
card "$T/old.img"
put "$T/old.img" "$T/on.xml" SETTINGS/CommunityFeatures.XML
put "$T/old.img" "$T/midi.xml" SETTINGS/MIDIDevices.XML
put "$T/old.img" "$T/fav.xml" SETTINGS/LISTS/SONG_Bank0.xml
card "$T/new.img"
cksum < "$T/old.img" > "$T/oldsum"
listing "$T/new.img" > "$T/before"
carry "$T/old.img" "$T/new.img"
holds "$T/new.img" SETTINGS/CommunityFeatures.XML "$T/on.xml" && ok "the community features arrive" || bad "community features: $(cat "$T/said")"
holds "$T/new.img" SETTINGS/MIDIDevices.XML "$T/midi.xml" && ok "the MIDI devices arrive" || bad "MIDI devices"
holds "$T/new.img" SETTINGS/LISTS/SONG_Bank0.xml "$T/fav.xml" && ok "a folder in SETTINGS arrives" || bad "favorites"
listing "$T/new.img" | grep -v '^SETTINGS' | cmp -s - "$T/before" && ok "nothing else is added or gone" || bad "listing: $(listing "$T/new.img")"
holds "$T/new.img" SONGS/HEADLESS.XML ../deluge/tests/unit/headless/card/SONGS/HEADLESS.XML && ok "the start song is untouched" || bad "start song"
[ "$(cksum < "$T/old.img")" = "$(cat "$T/oldsum")" ] && ok "the old card is only read" || bad "the old card changed"

# A deploy that has SETTINGS files of its own (the extra folder's): the board's win, the rest of the deploy's stay.
features "$T/off.xml" 0
echo '<defaults></defaults>' > "$T/perf.xml"
mkdir -p "$T/extra/SETTINGS/LISTS"
cp "$T/off.xml" "$T/extra/SETTINGS/communityfeatures.xml"
cp "$T/perf.xml" "$T/extra/SETTINGS/PerformanceView.XML"
echo '<list></list>' > "$T/extra/SETTINGS/LISTS/KITS_Bank0.xml"
card "$T/own.img" "$T/extra"
carry "$T/old.img" "$T/own.img"
holds "$T/own.img" SETTINGS/CommunityFeatures.XML "$T/on.xml" && ok "the board's file beats the deploy's" || bad "conflict: $(cat "$T/said")"
[ "$(listing "$T/own.img" | grep -ci 'communityfeatures')" = 1 ] && ok "one file of that name, whatever its case" || bad "$(listing "$T/own.img")"
holds "$T/own.img" SETTINGS/PerformanceView.XML "$T/perf.xml" && ok "the deploy's other files stay" || bad "PerformanceView.XML"
holds "$T/own.img" SETTINGS/LISTS/SONG_Bank0.xml "$T/fav.xml" &&
	holds "$T/own.img" SETTINGS/LISTS/KITS_Bank0.xml "$T/extra/SETTINGS/LISTS/KITS_Bank0.xml" &&
	ok "folders in both are merged" || bad "favorites: $(listing "$T/own.img")"
rm "$T/own.img"

# Different long names whose 8.3 names are the same on the two cards: both files, each its own.
echo '<a></a>' > "$T/a.xml"
echo '<b></b>' > "$T/b.xml"
card "$T/o.img"; put "$T/o.img" "$T/a.xml" "SETTINGS/Performance One.XML"
card "$T/n.img"; put "$T/n.img" "$T/b.xml" "SETTINGS/Performance Two.XML"
carry "$T/o.img" "$T/n.img"
holds "$T/n.img" "SETTINGS/Performance One.XML" "$T/a.xml" && holds "$T/n.img" "SETTINGS/Performance Two.XML" "$T/b.xml" &&
	ok "names alike in 8.3 stay apart" || bad "8.3 names: $(listing "$T/n.img")"

# A file over many clusters, 4 KiB clusters (the size of a card with the factory sounds), and a folder of many files.
{ echo '<midiDevices>'; i=0; while [ $i -lt 3000 ]; do echo "<device n=\"$i\"/>"; i=$((i + 1)); done; echo '</midiDevices>'; } > "$T/long.xml"
for i in o n; do
	rm -f "$T/$i.img"; mkfs.fat -C -F 32 -s 8 -n DELUGE "$T/$i.img" 400000 > /dev/null
	mcopy -s -i "$T/$i.img" ../deluge/tests/unit/headless/card/SONGS ::
done
put "$T/o.img" "$T/long.xml" SETTINGS/MIDIDevices.XML
mkdir "$T/many"; i=0; while [ $i -lt 90 ]; do echo "<f n=\"$i\"/>" > "$T/many/Favorite of songs $i.xml"; i=$((i + 1)); done
mcopy -s -i "$T/o.img" "$T/many" ::SETTINGS/LISTS
carry "$T/o.img" "$T/n.img"
holds "$T/n.img" SETTINGS/MIDIDevices.XML "$T/long.xml" && ok "a file over many clusters" || bad "long file: $(cat "$T/said")"
holds "$T/n.img" "SETTINGS/LISTS/Favorite of songs 89.xml" "$T/many/Favorite of songs 89.xml" && ok "a folder over many clusters" || bad "many files"
rm "$T/o.img" "$T/n.img"

# A root folder with no room for one more entry (512-byte clusters: 16 a cluster).
card "$T/n.img"
# The label, HEADLESS.TXT, SAVED and SONGS are four of them.
i=0; while [ $i -lt 12 ]; do put "$T/n.img" "$T/a.xml" "F$i.TXT"; i=$((i + 1)); done
listing "$T/n.img" > "$T/before"
carry "$T/old.img" "$T/n.img"
holds "$T/n.img" SETTINGS/CommunityFeatures.XML "$T/on.xml" && ok "a full root folder grows" || bad "full root: $(cat "$T/said")"
listing "$T/n.img" | grep -v '^SETTINGS' | cmp -s - "$T/before" && ok "its other entries stay" || bad "root listing"

# Files cut short or empty are left behind, by name; the whole ones still arrive.
card "$T/o.img"
head -c 200 "$T/on.xml" > "$T/cut.xml"
: > "$T/empty.xml"
head -c 700 /dev/zero > "$T/zeros.xml"
put "$T/o.img" "$T/cut.xml" SETTINGS/CommunityFeatures.XML
put "$T/o.img" "$T/empty.xml" SETTINGS/MIDIFollow.XML
put "$T/o.img" "$T/zeros.xml" SETTINGS/MicVelocity.XML
put "$T/o.img" "$T/midi.xml" SETTINGS/MIDIDevices.XML
card "$T/n.img"
carry "$T/o.img" "$T/n.img"
[ "$(listing "$T/n.img" | grep '^SETTINGS/')" = SETTINGS/MIDIDevices.XML ] && ok "damaged files stay behind, whole ones arrive" || bad "damaged files: $(listing "$T/n.img")"
for f in CommunityFeatures MIDIFollow MicVelocity; do
	grep -q "left behind.*SETTINGS/$f.XML" "$T/said" && ok "names $f.XML" || bad "message: $(cat "$T/said")"
done

# A file caught while the engine writes it: read again a moment later.
card "$T/n.img"
(sleep 0.2; mcopy -D o -i "$T/o.img" "$T/on.xml" ::SETTINGS/CommunityFeatures.XML
	mdel -i "$T/o.img" ::SETTINGS/MIDIFollow.XML ::SETTINGS/MicVelocity.XML) &
carry "$T/o.img" "$T/n.img"
wait
holds "$T/n.img" SETTINGS/CommunityFeatures.XML "$T/on.xml" && ok "a file being written is waited for" || bad "half-written: $(cat "$T/said")"

# Nothing to keep, or nothing that can be read: said, exit 0, and the new card stays as it was built.
untouched() {
	card "$T/n.img"; cp "$T/n.img" "$T/built.img"
	carry "$1" "$T/n.img"
	cmp -s "$T/n.img" "$T/built.img" && ok "$2: the new card is as built ($(head -1 "$T/said"))" || bad "$2: the new card changed"
	[ -s "$T/said" ] || bad "$2: says nothing"
}
untouched "$T/nowhere.img" "no old card (a first install)"
card "$T/o.img"
untouched "$T/o.img" "an old card with no SETTINGS"
: > "$T/o.img"
untouched "$T/o.img" "an empty old image"
head -c 3000000 /dev/urandom > "$T/o.img"
untouched "$T/o.img" "an old image of noise"
head -c 600000 "$T/old.img" > "$T/o.img"
untouched "$T/o.img" "an old image cut short"
# The first FAT all pointing at cluster 5: every chain is damaged (32 reserved sectors come before it).
cp "$T/old.img" "$T/o.img"
python3 -c 'import sys; f = open(sys.argv[1], "r+b"); f.seek(32 * 512); f.write(b"\5\0\0\0" * 5000)' "$T/o.img"
untouched "$T/o.img" "an old image with a damaged table"

# A new image that isn't a card: said, exit 0, unchanged.
head -c 2097152 /dev/zero > "$T/zero.img"
cp "$T/zero.img" "$T/n.img"
carry "$T/old.img" "$T/n.img" unchecked
cmp -s "$T/zero.img" "$T/n.img" && grep -q "NOT kept" "$T/said" && ok "a new image that isn't a card is left alone" || bad "zero image: $(cat "$T/said")"

# What a deploy takes off the card that is nowhere else is named before it goes: not in the share, not on the new card.
# dropped <old> <new> [<option>...]: what the tool lists, one path a line.
dropped() {
	python3 -I "$TOOL" "$@" > "$T/said" 2>&1 || bad "exits $? ($(cat "$T/said"))"
	sed -n 's/^card:   //p' "$T/said"
}
S=$T/share
mkdir -p "$S/Songs" "$S/DX7"
card "$T/o.img"; card "$T/n.img"
for f in SONGS/MINE.XML SONGS/LOST.XML DX7/ROM1A.SYX PATTERNS/MELODIC/RIFF.XML "Odd stuff/notes.txt" SETTINGS/MIDIDevices.XML \
	SAMPLES/CLIPS/TEMP/REC1.WAV SONGS/.deluq-sync.tmp; do
	put "$T/o.img" "$T/midi.xml" "$f"
done
cp "$T/midi.xml" "$S/Songs/mine.xml" # the share's, in another case
cp "$T/midi.xml" "$S/DX7/ROM1A.SYX"
printf 'Odd stuff/notes.txt\nPATTERNS/MELODIC/RIFF.XML\nSONGS/LOST.XML\n' > "$T/want"
dropped "$T/o.img" "$T/n.img" --share "$S" > "$T/got"
cmp -s "$T/want" "$T/got" && ok "names the files that are nowhere else, and only those" || bad "dropped: $(cat "$T/said")"
grep -q "card.img.prev" "$T/said" && ok "says where they still are" || bad "message: $(cat "$T/said")"
listing "$T/n.img" | grep -q MIDIDevices.XML && ok "the settings are carried all the same" || bad "settings: $(cat "$T/said")"
# A file in the share or on the new card, but not the same one: the old card's is the only copy of it.
echo "changed since" >> "$S/DX7/ROM1A.SYX"
put "$T/n.img" "$T/on.xml" SONGS/LOST.XML
dropped "$T/o.img" "$T/n.img" --share "$S" > "$T/got"
grep -qx DX7/ROM1A.SYX "$T/got" && grep -qx SONGS/LOST.XML "$T/got" && ok "a different file of the same name is no copy" || bad "changed: $(cat "$T/said")"
# No share folder: all that the new card lacks.
dropped "$T/o.img" "$T/n.img" --share "$T/nowhere" > "$T/got"
grep -qx SONGS/MINE.XML "$T/got" && ok "with no share, everything not on the new card" || bad "no share: $(cat "$T/said")"
# Nothing lost: nothing said of it.
card "$T/o.img"
[ -z "$(dropped "$T/o.img" "$T/n.img" --share "$S")" ] && ! grep -q '^card: ' "$T/said" && ok "nothing to lose, nothing listed" || bad "none: $(cat "$T/said")"
# Many: the first 40, and how many more.
i=0; rm -rf "$T/many"; mkdir "$T/many"; while [ $i -lt 60 ]; do echo x > "$T/many/M$i.XML"; i=$((i + 1)); done
mcopy -s -i "$T/o.img" "$T/many" ::PATTERNS
dropped "$T/o.img" "$T/n.img" --share "$S" > "$T/got"
[ "$(grep -c '^PATTERNS/M' "$T/got")" = 40 ] && grep -q "20 more" "$T/said" && ok "a long list is cut short" || bad "many: $(cat "$T/said")"
# The settings left behind on purpose: the list all the same, the settings not carried and not in it.
put "$T/o.img" "$T/midi.xml" SETTINGS/MIDIDevices.XML
card "$T/n.img"
dropped "$T/o.img" "$T/n.img" --share "$S" --no-settings > "$T/got"
grep -q '^PATTERNS/M0.XML$' "$T/got" && ! grep -q SETTINGS "$T/got" && ! listing "$T/n.img" | grep -q SETTINGS &&
	ok "--no-settings: the list only" || bad "--no-settings: $(cat "$T/said")"
# A damaged old card: said, exit 0 (dropped() checks), the new card as built.
head -c 600000 "$T/old.img" > "$T/o.img"
dropped "$T/o.img" "$T/n.img" --share "$S" > /dev/null
grep -q "^card: can't list" "$T/said" && ok "a damaged old card: says it can't list" || bad "damaged: $(cat "$T/said")"

[ $failed = 0 ] && echo "all passed"
exit $failed
