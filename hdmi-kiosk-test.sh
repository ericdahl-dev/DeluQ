#!/bin/sh
# Checks hdmi-kiosk.sh kiosk-only's own side without the devvm or the board: the card's extra folder and start song
# (DELUQ_CARD_EXTRA, DELUQ_START_SONG) checked before anything is built, the folder's rsync to the devvm, the card
# image's command there, and the board's free space checked before the copy. A copy of the script runs in a scratch
# repo with stand-ins for ssh and rsync on PATH; the devvm's build "succeeds" and the board says how much is free.
# The last deploys put real card images in place, in a scratch home, to check what a deploy keeps. Needs sh, tar, python3,
# rsync, mtools and dosfstools (mkfs.fat): run it in deluge-host, as CI does.
# Usage: sh hdmi-kiosk-test.sh
cd "$(dirname "$0")" || exit 1
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/repo/deluge/build-cross-main" "$T/repo/scripts" "$T/extra/SONGS"
cp hdmi-kiosk.sh hdmi-kiosk-board.sh board-tuning.sh "$T/repo/"
cp scripts/card-settings.py scripts/card-pace.py "$T/repo/scripts/"
for f in HdmiKiosk.stripped deluq.stripped; do echo bin > "$T/repo/deluge/build-cross-main/$f"; done
# The card image the "build" leaves: 2 MiB.
head -c 2097152 /dev/zero > "$T/repo/deluge/build-cross-main/card.img"
echo '<song/>' > "$T/extra/SONGS/MY SONG.XML"
echo 1000000 > "$T/free"

# ssh: logs each call on a line; the board's df answers $T/free KiB; the board's copy reads its tar and succeeds.
cat > "$T/bin/ssh" <<EOF
#!/bin/sh
echo "\$*" >> "$T/ssh.log"
case "\$*" in
*df\ *) cat "$T/free" ;;
arduino@*) cat > /dev/null ;;
esac
exit 0
EOF
# rsync: to the devvm, logged only. To the board, the real one, both ends of it, as if the board had none while
# $T/norsync is there; while $T/moving is there it ends as when the card changed under it twice (23), unless it is to
# send the whole file.
RSYNC=$(command -v rsync) || { echo "FAIL: this test needs rsync"; exit 1; }
cat > "$T/bin/rsync" <<EOF
#!/bin/sh
case "\$*" in
--version*) [ ! -f "$T/norsync" ] || exit 127 ;;
--server*) ;;
*arduino@*)
	echo "\$*" >> "$T/board-rsync.log"
	case "\$*" in *--whole-file*) ;; *) [ ! -f "$T/moving" ] || exit 23 ;; esac ;;
*) echo "\$*" >> "$T/rsync.log"; exit ;;
esac
exec "$RSYNC" "\$@"
EOF
chmod +x "$T/bin/ssh" "$T/bin/rsync"

ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; failed=1; }
# run [VAR=value...]: hdmi-kiosk.sh kiosk-only with those set, its output in $T/said; fresh logs.
run() {
	rm -f "$T/ssh.log" "$T/rsync.log" "$T/board-rsync.log"
	touch "$T/ssh.log" "$T/rsync.log"
	env PATH="$T/bin:$PATH" DELUQ_COPY_SPEED=0 "$@" sh "$T/repo/hdmi-kiosk.sh" kiosk-only > "$T/said" 2>&1
}
# refused <name> [VAR=value...]: fails, says so, and nothing is built, copied or sent.
refused() {
	name=$1; shift
	if run "$@"; then bad "$name: exits 0"; return; fi
	if [ -s "$T/ssh.log" ] || [ -s "$T/rsync.log" ]; then bad "$name: went on ($(cat "$T/ssh.log" "$T/rsync.log"))"; return; fi
	ok "$name: refused before anything ran ($(head -1 "$T/said"))"
}

refused "start song without an extra folder" DELUQ_START_SONG=SONGS/MY\ SONG.XML
refused "a missing extra folder" DELUQ_CARD_EXTRA="$T/nowhere"
refused "a missing start song" DELUQ_CARD_EXTRA="$T/extra" DELUQ_START_SONG=SONGS/NOPE.XML
echo x > "$T/extra/SONGS/it's.XML"
refused "a quote in the start song" DELUQ_CARD_EXTRA="$T/extra" "DELUQ_START_SONG=SONGS/it's.XML"
rm "$T/extra/SONGS/it's.XML"
refused "a start song outside the folder" DELUQ_CARD_EXTRA="$T/extra/SONGS" DELUQ_START_SONG="../SONGS/MY SONG.XML"
refused "an absolute start song" DELUQ_CARD_EXTRA="$T/extra" DELUQ_START_SONG="$T/extra/SONGS/MY SONG.XML"
refused "the root as the extra folder" DELUQ_CARD_EXTRA=/
mkdir -p "$T/repo/inside"
refused "a folder inside the repo" DELUQ_CARD_EXTRA="$T/repo/inside"
refused "the repo itself" DELUQ_CARD_EXTRA="$T/repo/"

# A good run: rsync to the devvm's ~/deluq-card-extra, junk left out, and the start song, spaces and all, in the
# card image's command.
if run DELUQ_CARD_EXTRA="$T/extra/" DELUQ_START_SONG="SONGS/MY SONG.XML"; then ok "a good run succeeds"; else bad "good run: $(cat "$T/said")"; fi
grep -q " $T/extra/ devvm-deluge-port-spike:deluq-card-extra/\$" "$T/rsync.log" &&
	ok "rsyncs the folder's contents to devvm:deluq-card-extra/" || bad "rsync: $(cat "$T/rsync.log")"
for opt in --delete --copy-links "--exclude=__MACOSX/" "--exclude=._*" "--exclude=/tools/" "--exclude=.DS_Store"; do
	grep -qF -- " $opt " "$T/rsync.log" && ok "rsync $opt" || bad "rsync lacks $opt: $(cat "$T/rsync.log")"
done
grep -q "sh scripts/card-image.sh deluge/build-cross-main/card.img ~/deluq-card-extra 'SONGS/MY SONG.XML'" \
	"$T/ssh.log" && ok "the card image's command keeps the song's spaces" || bad "card command: $(cat "$T/ssh.log")"
grep -q -- "cmake -C /src/cross/board-build.cmake " "$T/ssh.log" && ok "builds with the board's optimization" ||
	bad "not the board's build: $(cat "$T/ssh.log")"
grep -q 'deluq-kiosk/.new/card.img' "$T/ssh.log" && ok "copies to the board" || bad "board copy: $(cat "$T/ssh.log")"
grep -q 'deluq-kiosk/.new/board-tuning.sh' "$T/ssh.log" && ok "copies board-tuning.sh beside the engine (1bh1qsw7)" ||
	bad "board-tuning.sh not copied: $(cat "$T/ssh.log")"

# No extra folder: no rsync, today's card command.
if run; then ok "no extra folder succeeds"; else bad "plain: $(cat "$T/said")"; fi
[ -s "$T/rsync.log" ] && bad "rsync with no extra folder" || ok "no rsync without an extra folder"
grep -q "scripts/card-image.sh deluge/build-cross-main/card.img\$" "$T/ssh.log" && ok "plain card command" ||
	bad "plain card command: $(cat "$T/ssh.log")"

# The Deluge's saved settings (nsapv3zr) are beside the card image and the program, and outlive a deploy that replaces
# both. The board's side of the copy runs here for real, in a scratch home, with a board script that does nothing.
mkdir -p "$T/home/deluq-kiosk"
echo "saved settings" > "$T/home/deluq-kiosk/settings.flash"
echo "factory colors" > "$T/home/deluq-kiosk/push-palette.txt" # the Push 2's, learned once (1ju3sf73)
echo "old card" > "$T/home/deluq-kiosk/card.img"
mv "$T/bin/ssh" "$T/ssh.plain"
cat > "$T/bin/ssh" <<EOF
#!/bin/sh
echo "\$*" >> "$T/ssh.log"
case "\$*" in
*df\ *) cat "$T/free" ;;
arduino@*) shift; cd "$T/home" && HOME="$T/home" sh -c "\$*" ;;
"-l arduino "*) # rsync's own connection: the card's cut off after 75 reads (300 kB at most) with $T/cut there; no file over 1 MiB with $T/full there
	shift 3; cd "$T/home" || exit 1
	[ ! -f "$T/full" ] || ulimit -f 2048
	if [ -f "$T/cut" ] && [ "\${*%card.img}" != "\$*" ]; then dd bs=4096 count=75 2> /dev/null | HOME="$T/home" sh -c "\$*"; else HOME="$T/home" sh -c "\$*"; fi ;;
esac
EOF
chmod +x "$T/bin/ssh"
echo ':' > "$T/repo/hdmi-kiosk-board.sh"
if run; then ok "a deploy onto a scratch home succeeds"; else bad "scratch home: $(cat "$T/said")"; fi
[ "$(wc -c < "$T/home/deluq-kiosk/card.img")" = 2097152 ] && ok "it replaces the card image" || bad "card image not replaced"
[ "$(cat "$T/home/deluq-kiosk/settings.flash")" = "saved settings" ] && ok "it keeps the saved settings" ||
	bad "the saved settings changed or gone"
[ "$(cat "$T/home/deluq-kiosk/push-palette.txt")" = "factory colors" ] && ok "it keeps the Push 2's factory colors" ||
	bad "the Push 2's factory colors changed or gone"
[ -z "$(ls -A "$T/home/deluq-kiosk/.new" 2> /dev/null)" ] && ok "nothing half-copied is left" || bad "left: $(ls -A "$T/home/deluq-kiosk/.new")"

# The quiet copy (om6114nb): the card and the programs go by rsync, only what changed, into new files beside the old
# ones, at a limited rate. The cards here are 8 MiB of noise: what is on them doesn't matter to the copy.
K=$T/home/deluq-kiosk
IMAGE=$T/repo/deluge/build-cross-main/card.img
sent() { sed -n 's/^sent \([0-9,.]*\) bytes.*/\1/p' "$T/said" | tr -d ,. | sort -n | tail -1; }
# untouched <name>: the old card, the old engine and the card before it are as they were, nothing half-copied is left,
# and the board's own script (the restart) never ran.
untouched() {
	cmp -s "$K/card.img" "$T/old.img" && cmp -s "$K/card.img.prev" "$T/older.img" && [ "$(cat "$K/deluq")" = "old engine" ] &&
		ok "$1: the old card, its .prev and the engine are as they were" || bad "$1: the old files changed: $(cat "$T/said")"
	[ ! -e "$K/.new" ] && ok "$1: nothing half-copied is left" || bad "$1: left $(ls -A "$K/.new")"
	[ ! -f "$T/restarted" ] && ok "$1: the engine isn't restarted" || bad "$1: restarted"
}
old_board() {
	rm -f "${K:?}/card.img" "${K:?}/card.img.prev" "${T:?}/restarted"
	cp "$T/old.img" "$K/card.img"
	cp "$T/older.img" "$K/card.img.prev"
	echo "old engine" > "$K/deluq"
}
echo "echo x > '$T/restarted'" > "$T/repo/hdmi-kiosk-board.sh"
head -c 8388608 /dev/urandom > "$T/old.img"
head -c 100000 /dev/urandom > "$T/older.img"
cp "$T/old.img" "$IMAGE"
head -c 65536 /dev/urandom | dd of="$IMAGE" bs=65536 seek=50 conv=notrunc 2> /dev/null
chmod +x "$T/repo/deluge/build-cross-main/deluq.stripped"
old_board
if run; then ok "a quiet deploy succeeds"; else bad "quiet deploy: $(cat "$T/said")"; fi
cmp -s "$K/card.img" "$IMAGE" && ok "the new card is as built" || bad "the new card differs: $(cat "$T/said")"
cmp -s "$K/card.img.prev" "$T/old.img" && ok "the old card is whole as card.img.prev" || bad "card.img.prev differs"
[ "$(cat "$K/deluq")" = bin ] && [ -x "$K/deluq" ] && ok "the new engine is in place, executable" || bad "deluq: $(ls -l "$K/deluq")"
[ -f "$T/restarted" ] && ok "the board's script runs after it" || bad "the board's script didn't run"
[ "$(sent)" -lt 200000 ] 2> /dev/null && ok "64 KiB changed of 8 MiB: $(sent) bytes sent" || bad "sent '$(sent)' bytes: $(cat "$T/said")"
[ ! -e "$K/.new" ] && [ ! -e "$K/card-pace.py" ] && ok "it leaves nothing of its own" || bad "left: $(ls -A "$K")"

# The engine saves to its card all the while: what arrives is still the card as built, whole.
old_board
(
	n=0
	while [ ! -f "$T/restarted" ] && [ $n -lt 3000 ]; do
		n=$((n + 1))
		[ ! "$K/card.img" -ef "$K/card.img.prev" ] || break # the copy is over: this card is the old one now
		head -c 4096 /dev/urandom | dd of="$K/card.img" bs=4096 seek=$((n * 37 % 2048)) conv=notrunc 2> /dev/null
	done
	echo $n > "$T/writes"
) &
writer=$!
run DELUQ_COPY_SPEED=1 || bad "with the card written to: $(cat "$T/said")"
touch "$T/restarted"
wait $writer
[ "$(cat "$T/writes")" -gt 5 ] || bad "the card was hardly written to during the copy"
cmp -s "$K/card.img" "$IMAGE" && ok "a card written to during the copy ($(cat "$T/writes") writes): the new one is as built" ||
	bad "the new card isn't as built: $(cat "$T/said")"
old_board
touch "$T/moving"
run && cmp -s "$K/card.img" "$IMAGE" && grep -q -- --whole-file "$T/board-rsync.log" &&
	ok "a card that changed too much to build on: sent whole" || bad "sent whole: $(cat "$T/said")"
rm "${T:?}/moving"

# Cut off, and a full disk: the deploy fails, and the board is as it was.
head -c 8388608 /dev/urandom > "$IMAGE"
for why in cut full; do
	old_board
	touch "$T/$why"
	if run; then bad "$why: exits 0"; else ok "$why: the deploy fails ($(tail -1 "$T/said"))"; fi
	rm "${T:?}/${why:?}"
	untouched "$why"
done
# What a deploy that was itself killed left behind goes at the next one.
old_board
mkdir "$K/.new"
echo half > "$K/.new/.card.img.AbCdEf"
run && [ ! -e "$K/.new" ] && cmp -s "$K/card.img" "$IMAGE" && ok "an earlier deploy's leftovers don't get in the way" ||
	bad "leftovers: $(cat "$T/said")"

# A board without rsync: today's way, and it says so.
old_board
touch "$T/norsync"
run && cmp -s "$K/card.img" "$IMAGE" && cmp -s "$K/card.img.prev" "$T/old.img" && [ ! -s "$T/board-rsync.log" ] &&
	ok "no rsync on the board: copied whole" || bad "no rsync: $(cat "$T/said")"
grep -q "no rsync" "$T/said" && ok "and it says so" || bad "doesn't say so: $(cat "$T/said")"
rm "${T:?}/norsync"

# DELUQ_COPY_SPEED: the limits on the Wi-Fi and the disk, times it; 0 is no limit; anything else stops at once.
old_board
run DELUQ_COPY_SPEED=2 && grep -q -- '--bwlimit=4096 .*card-pace.py 32 ' "$T/board-rsync.log" &&
	ok "DELUQ_COPY_SPEED=2: twice the usual limits" || bad "speed 2: $(cat "$T/board-rsync.log" "$T/said")"
refused "a DELUQ_COPY_SPEED that isn't a number" DELUQ_COPY_SPEED=fast
# card-pace.py: 8 MiB read and written at 16 MiB/s take about a second (a tenth without it); its command's exit code is
# its own. A MiB at a time with a pause, as a copy that is over within the 5 ms between two looks is never slowed.
mkdir "$T/paced"
cat > "$T/copy.py" <<EOF
import sys, time
with open("$T/old.img", "rb") as card, open("$T/paced/out", "wb") as out:
    while piece := card.read(1 << 20):
        out.write(piece)
        time.sleep(0.01)
sys.exit(7)
EOF
started=$(date +%s%N)
python3 -I scripts/card-pace.py 16 "$T/paced" python3 -I "$T/copy.py"
code=$?
ms=$((($(date +%s%N) - started) / 1000000))
[ $code = 7 ] && ok "card-pace.py passes the exit code on" || bad "card-pace.py exits $code, not 7"
[ $ms -ge 500 ] && ok "and holds the rate ($ms ms)" || bad "card-pace.py took $ms ms"
cmp -s "$T/old.img" "$T/paced/out" && ok "and the file is whole" || bad "card-pace.py's file differs"
rm -f "${K:?}/card.img" "${K:?}/card.img.prev" "${K:?}/deluq" "${T:?}/restarted"
echo ':' > "$T/repo/hdmi-kiosk-board.sh"

# The settings on the card (its SETTINGS folder, pbcoalp8) outlive deploys too: real card images from here on.
BUILT=$T/repo/deluge/build-cross-main/card.img
CARD=$T/home/deluq-kiosk/card.img
# built [<extra folder>]: the card image the next deploy brings.
built() { sh scripts/card-image.sh "$BUILT" "$@" || bad "building the card image"; }
deploy() { if run "$@"; then ok "deploys"; else bad "deploy: $(cat "$T/said")"; fi; }
# features <file> <glue>: community features with the master glue's switch, as the engine writes them.
features() {
	printf '<runtimeFeatureSettings\n\tfirmwareVersion="c1.4.0">\n\t<setting name="masterGlue" value="%s"></setting>\n</runtimeFeatureSettings>\n' "$2" > "$1"
}
# kept <file>: whether the board's card has this file as its community features.
kept() { mtype -i "$CARD" ::SETTINGS/CommunityFeatures.XML 2> /dev/null | cmp -s - "$1"; }
features "$T/on.xml" 1
features "$T/off.xml" 0

# A first install: no card on the board.
rm -f "$CARD" "$CARD.prev"
built
deploy
cmp -s "$BUILT" "$CARD" && ok "a first install puts the card in as built" || bad "first install: $(cat "$T/said")"
# The engine saves a changed community features file and a song; two deploys follow.
mmd -i "$CARD" ::SETTINGS
mcopy -i "$CARD" "$T/on.xml" ::SETTINGS/CommunityFeatures.XML
mcopy -i "$CARD" "$T/extra/SONGS/MY SONG.XML" ::SONGS/MINE.XML
built "$T/extra"
deploy
kept "$T/on.xml" && ok "changed community features survive a deploy" || bad "first deploy: $(cat "$T/said")"
mtype -i "$CARD" "::SONGS/MY SONG.XML" 2> /dev/null | cmp -s - "$T/extra/SONGS/MY SONG.XML" && ok "the deploy's songs are on it" || bad "the deploy's song"
mtype -i "$CARD.prev" ::SONGS/MINE.XML 2> /dev/null | cmp -s - "$T/extra/SONGS/MY SONG.XML" && ok "the card before it is kept, songs and all" || bad "card.img.prev"
grep -q "^card:   SONGS/MINE.XML" "$T/said" && ok "a song that is only on the old card is named" || bad "not named: $(cat "$T/said")"
mkdir -p "$T/home/deluq-share/SONGS"
mcopy -i "$CARD" "$T/extra/SONGS/MY SONG.XML" ::SONGS/MINE.XML
cp "$T/extra/SONGS/MY SONG.XML" "$T/home/deluq-share/SONGS/MINE.XML"
deploy
kept "$T/on.xml" && ok "and a second one" || bad "second deploy: $(cat "$T/said")"
grep -q "MINE.XML" "$T/said" && bad "names a song that is in the share" || ok "one in the share isn't"

# A deploy with SETTINGS of its own: the board's stay, unless the deploy is told not to keep them.
mkdir "$T/extra/SETTINGS"
cp "$T/off.xml" "$T/extra/SETTINGS/CommunityFeatures.XML"
built "$T/extra"
deploy
kept "$T/on.xml" && ok "the board's settings beat the extra folder's" || bad "own SETTINGS: $(cat "$T/said")"
deploy DELUQ_KEEP_SETTINGS=0
grep -q "^card settings: kept" "$T/said" && bad "says it kept them"
kept "$T/off.xml" && ok "DELUQ_KEEP_SETTINGS=0: the extra folder's replace them" || bad "DELUQ_KEEP_SETTINGS=0: $(cat "$T/said")"
rm -r "$T/extra/SETTINGS"
built
deploy DELUQ_KEEP_SETTINGS=0
mdir -i "$CARD" ::SETTINGS > /dev/null 2>&1 && bad "settings still there" || ok "DELUQ_KEEP_SETTINGS=0 with none in the folder: the card has none (the defaults)"

# Settings that can't be read never stop a deploy: a cut-short file, a damaged old card, a board without python3.
head -c 60 "$T/on.xml" > "$T/cut.xml"
mmd -i "$CARD" ::SETTINGS
mcopy -i "$CARD" "$T/cut.xml" ::SETTINGS/CommunityFeatures.XML
deploy
cmp -s "$BUILT" "$CARD" && ok "a cut-short file stays behind" || bad "cut short: $(cat "$T/said")"
head -c 100000 /dev/urandom > "$CARD"
deploy
cmp -s "$BUILT" "$CARD" && ok "a damaged old card is replaced all the same" || bad "damaged card: $(cat "$T/said")"
printf '#!/bin/sh\nexit 127\n' > "$T/bin/python3"
chmod +x "$T/bin/python3"
deploy
cmp -s "$BUILT" "$CARD" && grep -q "card settings: NOT kept" "$T/said" && ok "no python3: replaced, and it says so" || bad "no python3: $(cat "$T/said")"
rm "$T/bin/python3"
mv "$T/ssh.plain" "$T/bin/ssh"

# Too little room on the board for the new card image beside the old one: stops before copying, says how much.
echo 1024 > "$T/free"
if run; then bad "too little room: exits 0"; else ok "too little room on the board fails"; fi
grep -q 'tar -xzmf' "$T/ssh.log" && bad "copied anyway" || ok "nothing copied"
grep -qi "free" "$T/said" && ok "says why ($(grep -i free "$T/said" | head -1))" || bad "message: $(cat "$T/said")"

# setup (5zyydb78): board-setup.sh copied and run, each over a connection of its own (a confirm only counts over a new
# one). No other command runs it: it may cut the board's Wi-Fi for a moment. Strange arguments never reach the board.
rm "${T:?}/ssh.log"
PATH="$T/bin:$PATH" sh ./hdmi-kiosk.sh setup --dry-run wifi tie 5 > "$T/said" 2>&1 && ok "setup runs" || bad "setup: $(cat "$T/said")"
grep 'board-setup.sh --dry-run wifi tie 5$' "$T/ssh.log" | grep -q 'ControlPath=none' &&
	ok "setup passes its arguments on, over a new connection" || bad "setup: $(cat "$T/ssh.log")"
rm "${T:?}/ssh.log"
PATH="$T/bin:$PATH" sh ./hdmi-kiosk.sh setup 'status; x' > "$T/said" 2>&1 && bad "setup took '; x'" || ok "setup turns down '; x'"
[ ! -s "$T/ssh.log" ] && ok "and connects to nothing" || bad "setup: $(cat "$T/ssh.log")"
[ "$(grep -v '^#' hdmi-kiosk.sh hdmi-kiosk-board.sh | grep -c 'sh ~/deluq-kiosk/board-setup.sh')" = 1 ] && ok "no deploy runs board-setup.sh" ||
	bad "board-setup.sh is run by more than setup"

[ $failed = 0 ] && echo "all passed"
exit $failed
