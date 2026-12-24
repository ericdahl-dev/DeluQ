#!/bin/sh
# Checks hdmi-kiosk.sh kiosk-only's own side without the devvm or the board: the card's extra folder and start song
# (DELUQ_CARD_EXTRA, DELUQ_START_SONG) checked before anything is built, the folder's rsync to the devvm, the card
# image's command there, and the board's free space checked before the copy. A copy of the script runs in a scratch
# repo with stand-ins for ssh and rsync on PATH; the devvm's build "succeeds" and the board says how much is free.
# The last deploys put real card images in place, in a scratch home, to check what a deploy keeps. Needs sh, tar, python3,
# mtools and dosfstools (mkfs.fat): run it in deluge-host, as CI does.
# Usage: sh hdmi-kiosk-test.sh
cd "$(dirname "$0")" || exit 1
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/repo/deluge/build-cross-main" "$T/repo/scripts" "$T/extra/SONGS"
cp hdmi-kiosk.sh hdmi-kiosk-board.sh board-tuning.sh "$T/repo/"
cp scripts/card-settings.py "$T/repo/scripts/"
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
cat > "$T/bin/rsync" <<EOF
#!/bin/sh
echo "\$*" >> "$T/rsync.log"
EOF
chmod +x "$T/bin/ssh" "$T/bin/rsync"

ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; failed=1; }
# run [VAR=value...]: hdmi-kiosk.sh kiosk-only with those set, its output in $T/said; fresh logs.
run() {
	rm -f "$T/ssh.log" "$T/rsync.log"
	touch "$T/ssh.log" "$T/rsync.log"
	env PATH="$T/bin:$PATH" "$@" sh "$T/repo/hdmi-kiosk.sh" kiosk-only > "$T/said" 2>&1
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
arduino@*) shift; HOME="$T/home" sh -c "\$*" ;;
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
