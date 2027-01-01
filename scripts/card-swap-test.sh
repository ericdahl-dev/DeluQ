#!/bin/sh
# Checks card-swap.py, which puts a deploy's new card and engine in place on the board (Dex xntj4eqj), on real images made
# here with mkfs.fat and mtools: that no file of the old card is lost, whatever was saved between the look and the engine's
# stop, that the card before it is only let go when all of it is elsewhere, that a failure changes nothing, and that things
# are on the disk before they are named. hdmi-kiosk-test.sh runs whole deploys. Needs sh, python3, mtools and dosfstools: run it
# in deluge-host, as CI does.
# Usage: scripts/card-swap-test.sh
cd "$(dirname "$0")" || exit 1
TOOL=$PWD/card-swap.py
failed=0
T=$(mktemp -d) && [ -d "$T" ] || exit 1
trap 'rm -rf "$T"' EXIT
K=$T/kiosk
S=$T/share
ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; failed=1; }
# card <image>: an empty one, 16 MiB, FAT16, its entries' clusters 2 KiB.
card() { rm -f "${1:?}"; mkfs.fat -C -F 16 -s 4 -n DELUGE "$1" 16384 > /dev/null || bad "making $1"; }
# put <image> <text> <path>: as the engine would save it there.
put() {
	d=$(dirname "$3")
	while [ "$d" != . ]; do echo "$d"; d=$(dirname "$d"); done | sort | while read -r d; do mmd -D s -i "$1" "::$d" > /dev/null 2>&1; done
	printf '%s' "$2" > "$T/text"
	mcopy -D o -i "$1" "$T/text" "::$3" || bad "putting $3 on $1"
}
on_card() { mtype -i "$1" "::$2" 2> /dev/null; }
is() { [ "$(cat "$1" 2> /dev/null)" = "$2" ]; }
# board: a board with an old card and engine, a share, and what a deploy brought.
board() {
	rm -rf "${K:?}" "${S:?}"
	mkdir -p "$K/.new" "$S/SONGS"
	card "$K/card.img"; card "$K/.new/card.img"
	for c in "$K/card.img" "$K/.new/card.img"; do put "$c" "<start/>" SONGS/HEADLESS.XML; done
	put "$K/card.img" '<a x="1"/>' SETTINGS/MidiDevices.XML
	echo old > "$K/deluq"; echo new > "$K/.new/deluq"
	echo old > "$K/HdmiKiosk"; echo new > "$K/.new/HdmiKiosk"
	echo old > "$K/deluq-bounce"; echo new > "$K/.new/deluq-bounce"
}
look() { python3 -I "$TOOL" look "$K" --share "$S" "$@" > "$T/looked" 2>&1; }
swap() { python3 -I "$TOOL" swap "$K" --share "$S" "$@" > "$T/said" 2>&1; }
keeps() { ls "$K" | grep -c 'card.img.keep-'; }
# unchanged <name>: the old card, engine and the card before are as they were.
unchanged() {
	is "$K/deluq" old && [ "$(cksum < "$K/card.img")" = "$(cat "$T/sum")" ] && [ ! -e "$K/deluq.prev" ] && ok "$1: nothing in place has changed" ||
		bad "$1: changed: $(ls "$K") $(cat "$T/said")"
}

# A plain deploy: all in place, the old ones kept.
board
look && swap && ok "a deploy" || bad "plain: $(cat "$T/looked" "$T/said")"
is "$K/deluq" new && is "$K/deluq.prev" old && is "$K/HdmiKiosk.prev" old && ok "the new engine, and the old one kept" || bad "engines: $(ls "$K")"
is "$K/deluq-bounce" new && is "$K/deluq-bounce.prev" old && ok "the new exporter, and the old one kept" || bad "exporter: $(ls "$K")"
[ "$(on_card "$K/card.img" SETTINGS/MidiDevices.XML)" = '<a x="1"/>' ] && ok "the settings came along" || bad "settings: $(cat "$T/said")"
fsck.fat -n "$K/card.img" > "$T/fsck" 2>&1 && ok "the card is sound" || bad "fsck.fat: $(cat "$T/fsck")"

# What is only on the old card: into the share, wherever it lies, and by its contents, not its size.
board
put "$K/card.img" mine SONGS/MINE.XML
put "$K/card.img" riff PATTERNS/MELODIC/RIFF.XML
put "$K/card.img" notes "Odd stuff/notes.txt"
put "$K/card.img" take SAMPLES/CLIPS/TEMP/REC1.WAV
put "$K/card.img" junk SONGS/.deluq-sync.tmp
put "$K/card.img" new1 SONGS/SAME.XML # as big as the share's
mkdir "$S/kits"; printf kit > "$S/kits/one.xml"; put "$K/card.img" kit KITS/ONE.XML
printf old1 > "$S/SONGS/SAME.XML"; touch -d "1 hour ago" "$S/SONGS/SAME.XML"
put "$K/card.img" ours SONGS/THEIRS.XML; printf edit > "$S/SONGS/THEIRS.XML"; touch -d "1 hour" "$S/SONGS/THEIRS.XML"
put "$K/card.img" was1 SONGS/BOTH.XML; put "$K/.new/card.img" now1 SONGS/BOTH.XML
look && swap || bad "carrying: $(cat "$T/looked" "$T/said")"
is "$S/SONGS/MINE.XML" mine && is "$S/PATTERNS/MELODIC/RIFF.XML" riff && is "$S/Odd stuff/notes.txt" notes &&
	is "$S/SAMPLES/CLIPS/TEMP/REC1.WAV" take && ok "every file that was only there is in the share, a recording of an unsaved song too" || bad "$(find "$S")"
is "$S/SONGS/SAME.XML" new1 && is "$S/SONGS/SAME.XML.bak" old1 && ok "the same size is not the same file: the newer one has the name" || bad "same size: $(cat "$T/said")"
is "$S/SONGS/THEIRS.XML" edit && is "$S/SONGS/THEIRS.XML.bak" ours && ok "one changed in the share since keeps its name" || bad "theirs: $(cat "$T/said")"
is "$S/SONGS/BOTH.XML.bak" was1 && [ ! -e "$S/SONGS/BOTH.XML" ] && ok "the deploy's version of a file wins, the old one is a .bak" || bad "both: $(cat "$T/said")"
[ ! -e "$S/KITS" ] && [ -z "$(find "$S" -name '.*' -type f)" ] && ok "one the share has in another case isn't copied, nor anything temporary" || bad "$(find "$S")"
grep -q "SONGS/MINE.XML" "$T/said" && ok "and it is said" || bad "said: $(cat "$T/said")"

# The race: saved after the look, before the engine stopped. Then the look must not be believed.
board
printf v1v1 > "$S/SONGS/WORK.XML"; touch -d "1 hour ago" "$S/SONGS/WORK.XML"
put "$K/card.img" v1v1 SONGS/WORK.XML
look || bad "race: $(cat "$T/looked")"
sleep 2.1 # FAT's times: the engine's save is not in the same two seconds as the one before it
put "$K/card.img" v2v2 SONGS/WORK.XML
put "$K/card.img" late SONGS/LATE.XML
put "$K/card.img" '<a x="2"/>' SETTINGS/MidiDevices.XML
swap || bad "race: $(cat "$T/said")"
is "$S/SONGS/LATE.XML" late && is "$S/SONGS/WORK.XML" v2v2 && ok "saves made after the look are in the share" || bad "race: $(cat "$T/said")"
[ "$(on_card "$K/card.img" SETTINGS/MidiDevices.XML)" = '<a x="2"/>' ] && ok "and the last settings on the new card" || bad "late settings"
# Saved again right after the look, as big, in the same place and in the same two seconds of FAT's clock: the same entry.
board
printf v1v1 > "$S/SONGS/WORK.XML"
put "$K/card.img" v1v1 SONGS/WORK.XML
look
python3 -c 'import sys; f = open(sys.argv[1], "r+b"); d = f.read(); at = d.index(b"v1v1"); f.seek(at); f.write(b"v2v2")' "$K/card.img"
swap
is "$S/SONGS/WORK.XML" v2v2 && ok "even one that left the file's entry as it was" || bad "same entry: $(cat "$T/said")"
# The share's copy went after the look: then it isn't there.
board
put "$K/card.img" gone SONGS/GONE.XML; printf gone > "$S/SONGS/GONE.XML"
look; rm "$S/SONGS/GONE.XML"; swap
is "$S/SONGS/GONE.XML" gone && ok "a copy that went meanwhile is made again" || bad "gone: $(cat "$T/said")"

# The card before the old one goes when all of it is elsewhere, and only then.
board
cp "$K/card.img" "$K/card.img.prev"
look && swap; [ "$(keeps)" = 0 ] && ok "a card with nothing of its own is let go" || bad "kept: $(cat "$T/said")"
board
cp "$K/card.img" "$K/card.img.prev"
put "$K/card.img.prev" alone SONGS/ALONE.XML; cp "$K/card.img.prev" "$T/alone.img"
look && swap; cmp -s "$K"/card.img.keep-* "$T/alone.img" && grep -q "SONGS/ALONE.XML" "$T/said" && ok "one that alone has a file is set aside, and that file named" ||
	bad "alone: $(ls "$K") $(cat "$T/said")"
board
head -c 100000 /dev/urandom > "$K/card.img.prev"
look && swap; [ "$(keeps)" = 1 ] && ok "one that can't be read is set aside" || bad "unreadable: $(cat "$T/said")"
# No share: the next deploy keeps the card that a song was left on; and it isn't read in full again for that.
board
rm -r "$S"
put "$K/card.img" mine SONGS/MINE.XML
look && swap && grep -q "couldn't be put into the shared folder" "$T/said" && ok "no share: said" || bad "no share: $(cat "$T/said")"
mkdir -p "$K/.new"; card "$K/.new/card.img"; echo newer > "$K/.new/deluq"
look && swap; [ "$(on_card "$(ls "$K"/card.img.keep-*)" SONGS/MINE.XML)" = mine ] && ok "and the next deploy sets that card aside" || bad "no share, twice: $(cat "$T/said")"
# The share is full (a file system of its own can't be had here: a folder that can't be written).
board
put "$K/card.img" mine SONGS/MINE.XML
python3 -I - "$TOOL" "$K" "$S" > "$T/said" 2>&1 <<'PY'
import importlib.util, sys
spec = importlib.util.spec_from_file_location("t", sys.argv[1]); t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
def full(*_): raise OSError(28, "No space left on device")
t.os.link = lambda a, b, link=t.os.link: full() if b.startswith(sys.argv[3]) else link(a, b)
t.look(sys.argv[2], sys.argv[2] + "/.new/card.img", t.Share(sys.argv[3]))
sys.exit(t.swap(sys.argv[2], t.Share(sys.argv[3]), True))
PY
[ $? = 0 ] && grep -q "SONGS/MINE.XML.*No space" "$T/said" && grep -q '"only": \["SONGS/MINE.XML' "$K/card.img.prev.only" && [ -z "$(find "$S" -type f)" ] &&
	ok "a full share: named, noted for the next deploy, nothing half-copied" || bad "full share: $(cat "$T/said")"

# Failures before the swap change nothing.
board; cksum < "$K/card.img" > "$T/sum"
swap && bad "no look: exits 0" || unchanged "never compared"
board; head -c 3000000 /dev/zero > "$K/.new/card.img"
look && bad "a new card that is no card: looked at" || ok "a new card that can't be read stops the deploy at the look"
# The settings can't be written to the new card, nor what was there put back.
board; cksum < "$K/card.img" > "$T/sum"
look
python3 -I - "$TOOL" "$K" > "$T/said" 2>&1 <<'PY'
import importlib.util, sys
spec = importlib.util.spec_from_file_location("t", sys.argv[1]); t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
write, count = t.settings.Card.write_file, 0
def broken(card, at, data):
    global count
    count += 1
    if count > 3: raise OSError(5, "Input/output error")
    write(card, at, data)
t.settings.Card.write_file = broken
sys.exit(t.swap(sys.argv[2], t.Share(None), True))
PY
[ $? = 1 ] && unchanged "a half-written new card" || bad "half-written: exits 0"
# The new card can't be put in place, the last thing done: the old engine is put back.
board; cksum < "$K/card.img" > "$T/sum"
look
python3 -I - "$TOOL" "$K" > "$T/said" 2>&1 <<'PY'
import importlib.util, os, sys
spec = importlib.util.spec_from_file_location("t", sys.argv[1]); t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
replace = os.replace
def failing(a, b):
    if b.endswith("/card.img"): raise OSError(5, "Input/output error")
    replace(a, b)
os.replace = failing
sys.exit(t.swap(sys.argv[2], t.Share(None), True))
PY
code=$?
[ $code = 1 ] && is "$K/deluq" old && is "$K/HdmiKiosk" old && [ "$(cksum < "$K/card.img")" = "$(cat "$T/sum")" ] && ok "a swap that fails at the last step: the old engine and card" ||
	bad "last step: exits $code: $(ls "$K") $(cat "$T/said")"
# An old card that can't be read doesn't stop a deploy; it is kept, and the next deploy sets it aside.
board; head -c 100000 /dev/urandom > "$K/card.img"
look && swap && is "$K/deluq" new && grep -q "can't be read" "$K/card.img.prev.only" && ok "a damaged old card: replaced, and noted" || bad "damaged: $(cat "$T/said")"

# On the disk before it is named: every file and folder flushed before the rename that counts on it.
board
put "$K/card.img" mine SONGS/MINE.XML
python3 -I - "$TOOL" "$K" "$S" > "$T/order" 2>&1 <<'PY'
import importlib.util, os, sys
spec = importlib.util.spec_from_file_location("t", sys.argv[1]); t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
sync, replace = os.fsync, os.replace
os.fsync = lambda fd: (print("flushed", os.path.relpath(os.readlink("/proc/self/fd/%d" % fd), sys.argv[2])), sync(fd))
os.replace = lambda a, b: (print("named", os.path.relpath(a, sys.argv[2]), os.path.relpath(b, sys.argv[2])), replace(a, b))
sys.argv = [sys.argv[1], "look", sys.argv[2], "--share", sys.argv[3]]
t.main()
sys.argv[1] = "swap"
t.main()
PY
line() { grep -nx "$1" "$T/order" | tail -1 | cut -d: -f1; }
[ "$(line 'flushed .new/card.img')" -lt "$(line 'named .new/card.img card.img')" ] && [ "$(line 'flushed .new/deluq')" -lt "$(line 'named .new/deluq deluq')" ] &&
	ok "the new card and engine are on the disk before they are in place" || bad "order: $(cat "$T/order")"
prev=$(line 'named .card.img.prev.tmp card.img.prev')
new=$(line 'named .new/card.img card.img')
[ "$(sed -n "$((prev + 1))p" "$T/order")" = "flushed ." ] && [ "$prev" -lt "$new" ] && [ "$(sed -n "$((new + 1))p" "$T/order")" = "flushed ." ] &&
	[ "$(line 'named .new/deluq deluq')" -lt "$new" ] && ok "and the old card's second name before the new one takes its first, the last of all" || bad "order: $(cat "$T/order")"

# back: the ones before in place, what only today's has in the share; back again: today's.
board
look && swap
put "$K/card.img" since SONGS/SINCE.XML
cp "$K/card.img" "$T/today.img"; cp "$K/card.img.prev" "$T/before.img"
mkdir -p "$K/.new"
python3 -I "$TOOL" look "$K" --new "$K/card.img.prev" --share "$S" > "$T/looked" 2>&1 && python3 -I "$TOOL" back "$K" --share "$S" > "$T/said" 2>&1 ||
	bad "back: $(cat "$T/looked" "$T/said")"
cmp -s "$K/card.img" "$T/before.img" && is "$K/deluq" old && is "$K/HdmiKiosk" old && cmp -s "$K/card.img.prev" "$T/today.img" && ok "back" || bad "back: $(ls "$K")"
is "$K/deluq-bounce" old && is "$K/deluq-bounce.prev" new && ok "back: the exporter before, with its engine" || bad "back, exporter: $(ls "$K")"
is "$S/SONGS/SINCE.XML" since && ok "with what was saved since in the share" || bad "back: $(cat "$T/said")"
python3 -I "$TOOL" back "$K" --share "$S" > "$T/said" 2>&1
cmp -s "$K/card.img" "$T/today.img" && is "$K/deluq" new && ok "and back again" || bad "back twice: $(cat "$T/said")"

[ $failed = 0 ] && echo "all passed"
exit $failed
