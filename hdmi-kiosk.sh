#!/bin/sh
# The HDMI kiosk on the UNO Q (Dex ticket fz63lskj, ADR 0007): the Push 2 display's frames scaled up on the board's
# HDMI output, with a dashboard, in a fullscreen X11 window under the board's lightdm, Xorg and Xfce desktop.
#   ./hdmi-kiosk.sh install  cross-builds HdmiKiosk in the devvm (deluge-cross, build-cross-main, as headless-run.sh),
#                            copies it and hdmi-kiosk-board.sh to the board's ~/deluq-kiosk, and runs
#                            hdmi-kiosk-board.sh install there: autologin, blanking off, the kiosk started with the
#                            session, light-locker kept from starting. A kiosk already running restarts on the new
#                            executable; the rest takes effect at the next boot. Run it again after a change: it is
#                            idempotent.
#   ./hdmi-kiosk.sh remove   hdmi-kiosk-board.sh remove on the board: the files install wrote are taken away, and
#                            the board boots to the login screen with its old blanking again. ~/deluq-kiosk (the
#                            executable, the board script, the log) stays; it says how to delete it.
#   ./hdmi-kiosk.sh kiosk-only  (1eik2uul, ADR 0008) boots into DeluQ, not the desktop: as install, and deluq (the
#                            engine's program, drxaap06) and the card image built and copied too, then hdmi-kiosk-board.sh
#                            kiosk-only now: a kiosk-only X session (no Xfce, no window manager) and the engine as a
#                            system service (deluq-engine.service), shown at once (lightdm restarts). sshd is untouched.
#                            The board's tuning goes with it (board-tuning.sh, deluq-tuning.service, 1bh1qsw7): every
#                            core's cpufreq governor at performance while the engine's service is installed.
#                            DELUQ_CARD_EXTRA=<folder> adds a folder's contents to the card (factory sounds, songs), and
#                            DELUQ_START_SONG=<path in it> picks the song played at start: see extra_card below.
#                            Nothing on the board's card is lost by it (scripts/card-swap.py, xntj4eqj): with the engine
#                            stopped, what is neither on the new card nor in the share goes into the share, and the
#                            card before stays, as card.img.prev. The settings (the card's SETTINGS folder: community
#                            features, MIDI devices, MIDI Follow...) are carried over to the new card
#                            (scripts/card-settings.py, pbcoalp8), over any the extra folder has. DELUQ_KEEP_SETTINGS=0 leaves them behind: the extra folder's SETTINGS,
#                            or with none there the Deluge's defaults.
#                            The engine plays on while the card is copied (om6114nb): only what changed is sent, slowly.
#                            DELUQ_COPY_SPEED=<n> copies n times as fast, 0 as fast as it goes: see quiet below.
#   ./hdmi-kiosk.sh back     the card and engine before the last kiosk-only again. On the board itself, over ssh alone:
#                            sh ~/deluq-kiosk/hdmi-kiosk-board.sh back
#   ./hdmi-kiosk.sh desktop  one command back from kiosk-only: the engine's service stopped and removed, the desktop
#                            with the kiosk over it (as install leaves it), shown at once. On the board itself:
#                            sh ~/deluq-kiosk/hdmi-kiosk-board.sh desktop now
#   ./hdmi-kiosk.sh status   what is installed and running on the board.
#   ./hdmi-kiosk.sh share    (xdxkitf0) a Samba share of the board's ~/deluq-share for the LAN (share-board.sh):
#                            copies share-board.sh to ~/deluq-kiosk and runs its install. No password by default
#                            (guest access, for a trusted home network; DELUQ_SHARE_GUEST=1). DELUQ_SHARE_GUEST=0 turns
#                            the password on: it is piped from Doppler (DELUQ_SMB_PASSWORD, read on SECRETS_HOST) on
#                            stdin only; if that fetch fails or is empty, install stops with nothing changed. Leaves
#                            the kiosk, lightdm and the engine as they are. Idempotent.
#   ./hdmi-kiosk.sh share-remove  share-board.sh remove on the board: the share off, ~/deluq-share and the packages kept.
#   ./hdmi-kiosk.sh setup <arguments>  (5zyydb78) copies board-setup.sh to ~/deluq-kiosk and runs it there with those
#                            arguments: the board set up only for DeluQ (Wi-Fi tied to its access point, power saving and
#                            unattended updates off, "update" on purpose). No other command runs it: the tie reconnects the Wi-Fi.
#                            setup all, then within 5 minutes setup wifi confirm; setup status. See docs/board-setup.md.
# The kiosk only reads the engine's shared memory (/dev/shm/deluq-hdmi-mirror-20) and /proc: it never takes the board's
# lock or opens the Push 2 or the sound card, so it needn't wait for the lock, and the suites run while it shows.
# The engine publishes to it unless told not to (HEADLESS_HDMI_MIRROR=0): ./headless-run.sh -sg HeadlessPlayback.
# The board needs libx11-6:armhf (apt, once).
set -e
cd "$(dirname "$0")"
. ./board-env.sh
CARD_TOOLS="card-settings.py card-swap.py card-pace.py"
# build <targets...>: cross-builds them in the devvm (deluge-cross, build-cross-main, as headless-run.sh), stripped, and
# for deluq the card image too.
build() {
	strip="arm-linux-gnueabihf-strip -o build-cross-main/HdmiKiosk.stripped build-cross-main/unit/surface/HdmiKiosk"
	card=true
	case "$*" in *deluq*)
		strip="$strip && arm-linux-gnueabihf-strip --strip-debug -o build-cross-main/deluq.stripped build-cross-main/unit/headless/deluq"
		# deluq-bounce: the exporter that EXPORT on the Push runs, beside deluq, which finds it there (6fqh5r4o)
		strip="$strip && arm-linux-gnueabihf-strip --strip-debug -o build-cross-main/deluq-bounce.stripped build-cross-main/unit/bounce/deluq-bounce"
		card="sh scripts/card-image.sh deluge/build-cross-main/card.img"
		[ -z "$DELUQ_CARD_EXTRA" ] || card="$card ~/deluq-card-extra '$DELUQ_START_SONG'"
		;;
	esac
	# The commit, for the start screen: from git here, as the container can't read a worktree's (build_version.cmake)
	version=$(git rev-parse --short=8 HEAD 2> /dev/null) || version=
	[ -z "$version" ] || [ -z "$(git status --porcelain --untracked-files=no 2> /dev/null)" ] || version=$version+
	ssh devvm-deluge-port-spike 'cd '"$PWD"' && docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -e DELUQ_BUILD='"$version"' -v $PWD:/src -w /src/deluge deluge-cross sh -c "cmake -C /src/cross/board-build.cmake -S tests -B build-cross-main -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON > /src/build-main.log 2>&1 && ninja -C build-cross-main -j12 '"$*"' >> /src/build-main.log 2>&1 && '"$strip"'" || { grep -m12 "error:\|undefined reference\|Xlib\|HdmiKiosk" build-main.log | cut -c1-260; echo "No HdmiKiosk target? The deluge-cross image needs libx11-dev:armhf: docker build -t deluge-cross -f cross/Dockerfile cross"; exit 1; }
	'"$card"
}

# copy <files beside HdmiKiosk...>: into ~/deluq-kiosk/.new on the board, beside what runs. A failed copy (a full disk) takes
# it away again.
copy() {
	if [ -n "$quiet" ]; then
		quiet_copy "$@"
	else
		# The ~ in the paths is the board's home: the board's shell expands it.
		# shellcheck disable=SC2088
		tar -czf - -C deluge/build-cross-main --transform 's,^\(HdmiKiosk\|deluq\|deluq-bounce\)\.stripped$,\1,' HdmiKiosk.stripped "$@" \
			-C "$PWD" hdmi-kiosk-board.sh board-tuning.sh -C "$PWD/scripts" $CARD_TOOLS |
			ssh $BOARD "mkdir -p ~/deluq-kiosk/.new && { tar -xzmf - -C ~/deluq-kiosk/.new || { rm -rf ~/deluq-kiosk/.new; exit 1; }; }"
	fi
}

# quiet_copy <files beside HdmiKiosk...>: the same files into ~/deluq-kiosk/.new, without the engine that is playing
# hearing it (om6114nb; copying all of a 516 MB card at full speed cost 126 cut voices and 90 late periods in 87 s).
# - Only what changed: rsync, with the file of that name in ~/deluq-kiosk to build on (--compare-dest). It never writes
#   to that one, only to a new file. The engine may write to its card meanwhile: rsync checks the whole new file's
#   checksum, tries again if it is wrong, and ends with 23 if it is wrong again; then the file is sent whole.
#   --ignore-times: a card of the same size is never taken as unchanged.
# - Gently: over the Wi-Fi at most 2 MiB/s, and on the board (card-pace.py) at the lowest priority, at most 16 MiB/s read
#   and written, flushed every 4 MiB. A 516 MB card of which 20 MB changed took 160 s
#   at these limits on a PC. Both limits are chosen, not measured: the old copy did about 6 MB/s of both, with no limit.
#   Not yet tried on the board.
# DELUQ_COPY_SPEED (1) times both limits; 0: none.
# Cut off or out of room, it takes .new away again and the deploy ends there: the old card and engine play on.
quiet_copy() {
	started=$(date +%s)
	tar -czf - hdmi-kiosk-board.sh board-tuning.sh -C "$PWD/scripts" $CARD_TOOLS |
		ssh $BOARD 'mkdir -p ~/deluq-kiosk/.new && tar -xzmf - -C ~/deluq-kiosk/.new' || copy_failed
	for f in HdmiKiosk.stripped "$@"; do
		echo "copying ${f%.stripped} to the board: what changed"
		code=0
		quiet_rsync "$f" || code=$?
		if [ $code = 23 ]; then
			echo "${f%.stripped} on the board changed during the copy: sending it whole"
			code=0
			quiet_rsync "$f" --whole-file || code=$?
		fi
		[ $code = 0 ] || copy_failed
	done
	echo "copied in $(($(date +%s) - started)) s; the engine played on"
}

# quiet_rsync <file beside HdmiKiosk> [<rsync option>]. --timeout: longer than the board takes to put a card together
# after the last byte is sent, during which nothing crosses the network.
quiet_rsync() {
	rsync -z --perms --ignore-times --compare-dest=.. --timeout=600 --info=stats1 --bwlimit=$((2048 * speed)) ${2:+"$2"} \
		--rsync-path="python3 -I ~/deluq-kiosk/.new/card-pace.py $((16 * speed)) ~/deluq-kiosk/.new rsync" \
		"deluge/build-cross-main/$1" "$BOARD:deluq-kiosk/.new/${1%.stripped}"
}

copy_failed() {
	ssh $BOARD 'rm -rf ~/deluq-kiosk/.new' < /dev/null || echo "~/deluq-kiosk/.new is left on the board: the next deploy removes it" >&2
	echo "The copy to the board failed. Its card and engine are as they were." >&2
	exit 1
}

# board_tools: takes away what a deploy that was cut off left, once one that still swaps its files is done; stops with no
# python3 on the board; and sets quiet if the board has what quiet_copy needs.
board_tools() {
	# shellcheck disable=SC2088
	ssh $BOARD 'mkdir -p ~/deluq-kiosk && flock -w 180 ~/deluq-kiosk/.changing.lock rm -rf ~/deluq-kiosk/.new' < /dev/null ||
		{ echo "Another deploy is swapping the card on the board. Nothing copied." >&2; exit 1; }
	ssh $BOARD 'python3 -I -c ""' < /dev/null > /dev/null 2>&1 ||
		{ echo "The board has no python3 (sudo apt install python3): without it a deploy can't see what only the old card has. Nothing copied." >&2; exit 1; }
	quiet=$(ssh $BOARD 'rsync --version > /dev/null 2>&1 && echo yes || true' < /dev/null)
	[ -n "$quiet" ] || echo "The board has no rsync (sudo apt install rsync): the whole card is copied, at full speed. The music may stutter."
}

# extra_card: with DELUQ_CARD_EXTRA=<folder>, its contents go on the card image after the repo's card folder (a file in
# both: the folder's wins), and with DELUQ_START_SONG=<path in that folder, e.g. SONGS/DEMO.XML> that song is the card's
# SONGS/HEADLESS.XML, the one the engine plays at start. Checked here first, then the folder is copied (rsync, only what
# changed) to the devvm's ~/deluq-card-extra, where scripts/card-image.sh builds the image. The folder never enters the
# repo.
extra_card() {
	if [ -z "$DELUQ_CARD_EXTRA" ]; then
		[ -z "$DELUQ_START_SONG" ] || { echo "DELUQ_START_SONG needs DELUQ_CARD_EXTRA, the folder it is in" >&2; exit 1; }
		return
	fi
	[ -d "$DELUQ_CARD_EXTRA" ] || { echo "DELUQ_CARD_EXTRA: the folder $DELUQ_CARD_EXTRA isn't there" >&2; exit 1; }
	extra=$(cd "$DELUQ_CARD_EXTRA" && pwd -P)
	repo=$(pwd -P)
	case $extra/ in
	//) echo "DELUQ_CARD_EXTRA: not the root folder" >&2; exit 1 ;;
	"$repo"/*) echo "DELUQ_CARD_EXTRA: $extra is inside the repo; keep card content outside it" >&2; exit 1 ;;
	esac
	if [ -n "$DELUQ_START_SONG" ]; then
		case $DELUQ_START_SONG in
		/* | ../* | */../* | *"'"*)
			echo "DELUQ_START_SONG: a path inside the folder, no leading /, no ../, no quotes: $DELUQ_START_SONG" >&2
			exit 1 ;;
		esac
		[ -f "$DELUQ_CARD_EXTRA/$DELUQ_START_SONG" ] ||
			{ echo "DELUQ_START_SONG: $DELUQ_START_SONG isn't in $DELUQ_CARD_EXTRA" >&2; exit 1; }
	fi
	# --copy-links: a link in the folder goes on the card as the file it points to. Left out: a Mac's .DS_Store, ._*
	# and __MACOSX/ anywhere, and the folder's own tools/ at the top.
	echo "copying $DELUQ_CARD_EXTRA to the devvm's ~/deluq-card-extra"
	rsync -a --copy-links --delete --exclude=.DS_Store '--exclude=._*' --exclude=__MACOSX/ --exclude=/tools/ \
		"$extra/" devvm-deluge-port-spike:deluq-card-extra/
}

# board_room: stops unless the board has room for the new files beside the old ones (they are unpacked in
# ~/deluq-kiosk/.new, then moved over the old), with 100 MiB to spare.
board_room() {
	need=$((($(cat deluge/build-cross-main/HdmiKiosk.stripped deluge/build-cross-main/deluq.stripped deluge/build-cross-main/deluq-bounce.stripped \
		deluge/build-cross-main/card.img | wc -c) / 1024) + 102400))
	free=$(ssh $BOARD 'df -Pk ~ | awk "NR == 2 { print \$4 }"')
	[ "${free:-0}" -ge $need ] || {
		echo "The board has ${free:-?} KiB free in its home folder; the copy needs $need KiB. Nothing copied." >&2
		exit 1
	}
}

quiet=
speed=${DELUQ_COPY_SPEED:-1}
case $speed in *[!0-9]* | 0[0-9]* | ?????*) echo "DELUQ_COPY_SPEED: a whole number, 0 for no limit: $speed" >&2; exit 1 ;; esac

case "$1" in
install)
	build HdmiKiosk
	copy
	# shellcheck disable=SC2088
	ssh $BOARD '{ mv -f ~/deluq-kiosk/.new/* ~/deluq-kiosk/ && rmdir ~/deluq-kiosk/.new || { rm -rf ~/deluq-kiosk/.new; exit 1; }; } &&
		sh ~/deluq-kiosk/hdmi-kiosk-board.sh install && { pkill -x HdmiKiosk && echo "restarted the running kiosk" || true; }' < /dev/null
	;;
kiosk-only)
	extra_card
	build HdmiKiosk deluq deluq-bounce
	board_tools
	board_room
	copy deluq.stripped deluq-bounce.stripped card.img
	# The board does the rest, and once the engine is stopped by itself: hdmi-kiosk-board.sh, change_over.
	ssh $BOARD "DELUQ_KEEP_SETTINGS=${DELUQ_KEEP_SETTINGS:-1} DELUQ_COPY_SPEED=$speed sh ~/deluq-kiosk/.new/hdmi-kiosk-board.sh kiosk-only now" < /dev/null || {
		echo "The deploy didn't finish. If the connection was lost the board goes on by itself: ssh $BOARD cat deluq-kiosk/deploy.log" >&2
		exit 1
	}
	;;
back)
	ssh $BOARD 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh back' < /dev/null
	;;
desktop)
	ssh $BOARD 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh desktop now'
	;;
remove)
	# The session's loop first (it would start the kiosk again), then the kiosk. The [k] keeps pkill -f from matching
	# this very command line.
	ssh $BOARD 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh remove && { pkill -f "deluq-kiosk/[k]iosk-session.sh"; pkill -x HdmiKiosk; true; }'
	echo "Left on the board: ~/deluq-kiosk (HdmiKiosk, hdmi-kiosk-board.sh, kiosk.log; after kiosk-only deluq, deluq-bounce, card.img"
	echo "and the Deluge's saved settings, settings.flash, and the Push 2's colors, push-palette.txt, too, and HeadlessTests from before deluq was the engine's program). To delete them:"
	echo "  ssh $BOARD 'cd ~/deluq-kiosk && rm -f HdmiKiosk HdmiKiosk.prev hdmi-kiosk-board.sh board-tuning.sh share-board.sh board-setup.sh card-settings.py card-swap.py card-pace.py kiosk.log deploy.log deluq deluq.prev deluq-bounce deluq-bounce.prev HeadlessTests card.img card.img.prev card.img.prev.only .changing.lock settings.flash push-palette.txt && cd && rmdir ~/deluq-kiosk'"
	;;
status)
	ssh $BOARD 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh status; [ ! -f ~/deluq-kiosk/share-board.sh ] || sh ~/deluq-kiosk/share-board.sh status'
	;;
share)
	# share-board.sh alone, renamed into place: nothing else in ~/deluq-kiosk changes, nothing is stopped or restarted
	# but smbd and wsdd2. The password goes from Doppler to the board's stdin, never into a file or a command line.
	# shellcheck disable=SC2088
	ssh $BOARD 'mkdir -p ~/deluq-kiosk && cat > ~/deluq-kiosk/.share-board.sh.new &&
		mv -f ~/deluq-kiosk/.share-board.sh.new ~/deluq-kiosk/share-board.sh' < share-board.sh
	if [ "${DELUQ_SHARE_GUEST:-1}" = 1 ]; then
		ssh $BOARD 'DELUQ_SHARE_GUEST=1 sh ~/deluq-kiosk/share-board.sh install' < /dev/null
	else
		[ -n "${SECRETS_HOST:-}" ] || { [ ! -r "$HOME/.config/deluq/secrets-host" ] || IFS= read -r SECRETS_HOST < "$HOME/.config/deluq/secrets-host"; }
		[ -n "${SECRETS_HOST:-}" ] || { echo "SECRETS_HOST isn't set: put the machine that has Doppler as user@host in the environment (SECRETS_HOST=user@host), or on one line in ~/.config/deluq/secrets-host" >&2; exit 1; }
		ssh "$SECRETS_HOST" \
			'bash -lc "doppler secrets get DELUQ_SMB_PASSWORD --project ericdahl-dev --config dev_personal --plain"' |
			ssh $BOARD 'DELUQ_SHARE_GUEST=0 sh ~/deluq-kiosk/share-board.sh install --password-stdin'
	fi
	;;
setup)
	shift
	case "$*" in "" | *[!a-z0-9\ -]*) echo "usage: $0 setup <board-setup.sh's arguments: all, status...>" >&2; exit 2 ;; esac
	# shellcheck disable=SC2088
	ssh $BOARD 'mkdir -p ~/deluq-kiosk && cat > ~/deluq-kiosk/.board-setup.sh.new &&
		mv -f ~/deluq-kiosk/.board-setup.sh.new ~/deluq-kiosk/board-setup.sh' < board-setup.sh
	# A connection of its own, never a shared one: "wifi confirm" counts only over a new one.
	ssh -o ControlPath=none $BOARD "sh ~/deluq-kiosk/board-setup.sh $*" < /dev/null
	;;
share-remove)
	ssh $BOARD 'sh ~/deluq-kiosk/share-board.sh remove' < /dev/null
	;;
*)
	echo "usage: $0 install|kiosk-only|back|desktop|remove|status|share|share-remove|setup" >&2
	exit 2
	;;
esac
