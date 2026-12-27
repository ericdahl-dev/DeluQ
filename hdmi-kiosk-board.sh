#!/bin/sh
# The board's side of hdmi-kiosk.sh: makes the UNO Q boot straight into the HDMI kiosk (HdmiKiosk, the Push 2 display
# mirrored on HDMI), either over the existing lightdm, Xorg and Xfce desktop (install, or desktop) or in an X session
# of its own with the engine started at boot (kiosk-only), or undoes it all (remove). Run on the board as its desktop
# user (arduino), who may use sudo; hdmi-kiosk.sh copies it to ~/deluq-kiosk with the kiosk and runs it.
#   install  lightdm logs KIOSK_USER in at boot, with X's screen saver and DPMS off (50-deluq-hdmi-kiosk.conf); the
#            session turns blanking off again and starts the kiosk (deluq-hdmi-kiosk.desktop, kiosk-session.sh);
#            light-locker, which locks the session when the screen saver starts, and the Arduino App Lab window, which
#            opens over the kiosk and takes the keyboard, are kept from starting with this user's session (App Lab
#            still starts from the menu). The session also turns xfwm4's compositing off, noting what it was.
#            Takes effect at the next boot (or sudo systemctl restart lightdm, which ends the desktop session).
#   kiosk-only  (1eik2uul, ADR 0008) boots into DeluQ, not the desktop: lightdm logs the user into the deluq-kiosk
#            session (deluq-kiosk.desktop in /usr/share/xsessions, kiosk-only-session.sh): X with blanking off and the
#            kiosk alone, started again whenever it ends, and a watch that turns on a monitor plugged in after boot or
#            plugged back (x2wc6nsg); no Xfce, no window manager, no App Lab, no light-locker. The
#            engine starts at boot as a system service (deluq-engine.service: deluq, the engine's own program, from
#            ~/deluq-kiosk, with the Push 2 display and the HDMI mirror, playing until the service is stopped, drxaap06;
#            it holds the board's lock meanwhile, and the run scripts stop the service while they run, board-pause.sh),
#            enabled and started now, after the board's tuning (deluq-tuning.service: board-tuning.sh apply, every
#            core's cpufreq governor at performance; 1bh1qsw7). install's files are written too, so desktop is one
#            step back. sshd is never touched.
#            With a deploy's files in ~/deluq-kiosk/.new (hdmi-kiosk.sh copies them there) it puts them in place too: while
#            the engine plays, card-swap.py looks for what only the old card has; then the engine is stopped, which has it
#            copy its last saves into the share, the new card gets the settings and the share what is only on the old
#            card, the files are swapped and the engine starts. From the stop on it runs by itself, on the board alone: a lost
#            connection doesn't stop it, and the engine is started again whatever happens. deploy.log says how it went.
#   back     the card and engine before this deploy again (card.img.prev, deluq.prev), as carefully; a second back undoes it.
#   desktop  back from kiosk-only, in one command: the engine's service stopped and removed, the tuning reverted and
#            its unit removed, the kiosk-only session
#            removed, and the rest as install leaves it (the desktop with the kiosk over it; Escape shows the desktop).
#   remove   puts xfwm4's compositing back as it was, stops the engine's service, and takes away exactly the files
#            install, kiosk-only and the session wrote (each carries the marker line below), nothing else. The
#            kiosk executable, the engine, the card image and the log stay in ~/deluq-kiosk; hdmi-kiosk.sh remove says
#            how to delete them.
#   status   what is installed and running.
# kiosk-only, desktop and remove take "now" after them: lightdm restarts, so the change shows at once (it ends the
# session on the screen) instead of at the next boot.
# Idempotent: install again rewrites the same files. A file install would write that it didn't write (e.g. the user's
# own light-locker.desktop) is left as it is, and said so.
# Env (for hdmi-kiosk-board-test.sh): KIOSK_ROOT (default /), KIOSK_SUDO (default sudo), KIOSK_USER (default $USER).
set -e
ROOT=${KIOSK_ROOT:-}
SUDO=${KIOSK_SUDO-sudo}
KUSER=${KIOSK_USER:-$USER}
MARK="# Written by DeluQ's hdmi-kiosk-board.sh install; hdmi-kiosk-board.sh remove deletes it."
LIGHTDM=$ROOT/etc/lightdm/lightdm.conf.d/50-deluq-hdmi-kiosk.conf
AUTOSTART=$HOME/.config/autostart
KIOSK=$AUTOSTART/deluq-hdmi-kiosk.desktop
LOCKER=$AUTOSTART/light-locker.desktop
APPLAB=$AUTOSTART/ArduinoAppLab.desktop
DIR=$HOME/deluq-kiosk
SESSION=$DIR/kiosk-session.sh
NOTED=$DIR/compositing-before # xfwm4's compositing before the kiosk, noted by kiosk-session.sh
XSESSION=$ROOT/usr/share/xsessions/deluq-kiosk.desktop
ONLY=$DIR/kiosk-only-session.sh
UNIT=deluq-engine.service
SERVICE=$ROOT/etc/systemd/system/$UNIT
TUNING_UNIT=deluq-tuning.service
TUNING=$ROOT/etc/systemd/system/$TUNING_UNIT
WIFI_UNIT=deluq-wifi-core.service
WIFI=$ROOT/etc/systemd/system/$WIFI_UNIT
TUNING_SH=$ROOT/usr/local/lib/deluq/board-tuning.sh # root's own copy of $DIR/board-tuning.sh, which the unit runs
LOCK=$HOME/deluge-run/.board.lock # the board's lock, which every run script takes
SHARE=$HOME/deluq-share
NEW=$DIR/.new # what a deploy brought, until it is in place
CHANGING=$DIR/.changing.lock # held while the files are swapped: the next deploy waits for it
DEPLOY_LOG=$DIR/deploy.log
case $0 in /*) SELF=$0 ;; *) SELF=$PWD/$0 ;; esac

ours() { [ -f "$1" ] && grep -qF "$MARK" "$1"; }

# put <file> <sudo or ""> <mode>: the text on stdin, unless the file is there and not ours.
put() {
	if [ -e "$1" ] && ! ours "$1"; then
		echo "left $1 as it is: install didn't write it"
		cat > /dev/null
		return 0
	fi
	$2 mkdir -p "$(dirname "$1")"
	$2 tee "$1" > /dev/null
	$2 chmod "$3" "$1"
	echo "wrote $1"
}

# lightdm <session line or "">: the autologin drop-in, into the user's own session (the desktop) or the one named.
lightdm() {
	if [ -n "$1" ]; then
		say="Boot straight into the kiosk-only session (no desktop)"
	else
		say="Boot straight into the desktop session, which starts the HDMI kiosk"
	fi
	put "$LIGHTDM" "$SUDO" 644 <<-CONF
	$MARK
	# $say; X with its screen saver and DPMS off.
	[Seat:*]
	autologin-user=$KUSER
	autologin-user-timeout=0${1:+
$1}
	xserver-command=X -s 0 -dpms
	CONF
}

# The engine's service and the kiosk-only session go: the service stopped first (it holds the sound card and the
# Push 2), only if install wrote it.
drop_kiosk_only() {
	if ours "$SERVICE"; then
		$SUDO systemctl disable --now $UNIT
		$SUDO rm -f "$SERVICE"
		$SUDO systemctl daemon-reload
		echo "stopped and removed $SERVICE"
	elif [ -e "$SERVICE" ]; then
		echo "left $SERVICE as it is: install didn't write it"
	fi
	if ours "$WIFI"; then
		$SUDO systemctl disable --now $WIFI_UNIT
		$SUDO rm -f "$WIFI"
		$SUDO systemctl daemon-reload
		echo "stopped and removed $WIFI"
	elif [ -e "$WIFI" ]; then
		echo "left $WIFI as it is: install didn't write it"
	fi
	# The board's tuning stopped after the engine: its stop runs board-tuning.sh revert (the governor back).
	if ours "$TUNING"; then
		$SUDO systemctl disable --now $TUNING_UNIT
		$SUDO rm -f "$TUNING" "$TUNING_SH"
		$SUDO rmdir "$(dirname "$TUNING_SH")" 2> /dev/null || true
		$SUDO systemctl daemon-reload
		echo "reverted, stopped and removed $TUNING and $TUNING_SH"
	elif [ -e "$TUNING" ]; then
		echo "left $TUNING as it is: install didn't write it"
	fi
	for f in "$XSESSION" "$ONLY"; do
		if ours "$f"; then
			case "$f" in "$XSESSION") $SUDO rm -f "$f" ;; *) rm -f "$f" ;; esac
			echo "removed $f"
		elif [ -e "$f" ]; then
			echo "left $f as it is: install didn't write it"
		fi
	done
}

# The Wi-Fi driver's receive thread on core 3 while the engine runs off it (board-tuning.sh wifi, do48d05c): starts with the
# engine's service and stops with it, a crash too, and then the thread is back on every core. Without it the engine runs as
# well, but a big copy over the network makes it late.
wifi_core() {
	[ -f "$TUNING_SH" ] || return 0
	put "$WIFI" "$SUDO" 644 <<-UNIT
	$MARK
	[Unit]
	Description=DeluQ: the Wi-Fi driver's receive thread kept off the engine's cores
	BindsTo=$UNIT
	After=$UNIT
	[Service]
	Nice=19
	CPUAffinity=3
	ExecStart=/bin/sh $TUNING_SH wifi
	ExecStopPost=/bin/sh $TUNING_SH wifi-off
	[Install]
	WantedBy=$UNIT
	UNIT
	$SUDO systemctl daemon-reload
	$SUDO systemctl enable $WIFI_UNIT ||
		echo "$WIFI_UNIT not enabled: a big copy over the network will make the engine late"
}

# The desktop's files: what install writes.
desktop_files() {
	lightdm ""
	put "$SESSION" "" 755 <<-'SH'
	#!/bin/sh
	# Written by DeluQ's hdmi-kiosk-board.sh install; hdmi-kiosk-board.sh remove deletes it.
	# The desktop session's side of the HDMI kiosk: blanking off (Xorg is started with it off; this covers a session
	# started some other way), then the kiosk, started again if it fails. Escape or Q in the kiosk ends it for this
	# session, leaving the desktop. xfwm4's compositor only copies the fullscreen kiosk again (a quarter of a core at
	# 30 fps), so it is off while the kiosk is installed: what it was before is noted once, in compositing-before, for
	# hdmi-kiosk-board.sh remove to put back.
	xset s off
	xset s noblank
	xset -dpms
	cd "$(dirname "$0")"
	: > kiosk.log
	if [ ! -f compositing-before ]; then
		before=$(xfconf-query -c xfwm4 -p /general/use_compositing 2>> kiosk.log) &&
			printf '%s\n%s\n' "$before" "# Written by DeluQ's hdmi-kiosk-board.sh install; hdmi-kiosk-board.sh remove deletes it." \
				> compositing-before
	fi
	xfconf-query -c xfwm4 -p /general/use_compositing -s false >> kiosk.log 2>&1
	until ./HdmiKiosk >> kiosk.log 2>&1; do
		sleep 2
	done
	SH
	put "$KIOSK" "" 644 <<-DESKTOP
	[Desktop Entry]
	$MARK
	Type=Application
	Name=DeluQ HDMI kiosk
	Comment=The Push 2 display mirrored on HDMI, with the engine's status
	Exec=$SESSION
	X-GNOME-Autostart-enabled=true
	DESKTOP
	put "$APPLAB" "" 644 <<-DESKTOP
	[Desktop Entry]
	$MARK
	# The Arduino App Lab window opens over the kiosk and takes the keyboard; it still starts from the menu.
	Type=Application
	Name=Arduino App Lab
	Hidden=true
	DESKTOP
	put "$LOCKER" "" 644 <<-DESKTOP
	[Desktop Entry]
	$MARK
	# light-locker locks the session when the screen saver starts; the kiosk keeps the screen on, unlocked.
	Type=Application
	Name=Screen Locker
	Hidden=true
	DESKTOP
}

# The shared memory of the layouts before version 6 (3: before the HDMI screen's dashboard; 4: before the WAV take;
# 5: before the tracks' volumes),
# left by an older engine: nothing reads them now. Only those names; an engine still running keeps its mapping. The layouts from
# 6 to 15 (the engine is at 16 now, surface/hdmi_shm.h) are not cleaned: they stay in /dev/shm, which is memory, until the board reboots.
stale_mirror() {
	for old in $ROOT/dev/shm/deluq-hdmi-mirror-3 $ROOT/dev/shm/deluq-hdmi-mirror-4 $ROOT/dev/shm/deluq-hdmi-mirror-5; do
		if [ -e "$old" ]; then
			$SUDO rm -f "$old" && echo "removed $old (an older engine's)" || echo "left $old: couldn't remove it"
		fi
	done
}

# look [<card-swap.py's options>]: what the old card has and nothing else, looked up while the engine plays, slowly.
look() {
	speed=${DELUQ_COPY_SPEED:-1}
	python3 -I "$NEW/card-pace.py" $((16 * speed)) "$NEW" python3 -I "$NEW/card-swap.py" look "$DIR" --share "$SHARE" "$@"
}

# change_over <swap or back>: change below, by itself, with what it says shown here as long as there is a here. Its exit code.
change_over() {
	: > "$DEPLOY_LOG"
	setsid sh "$SELF" change "$1" >> "$DEPLOY_LOG" 2>&1 < /dev/null &
	changing=$!
	tail -n +1 -s 0.2 -f --pid=$changing "$DEPLOY_LOG" || true
	wait $changing
}

# change <swap or back>: the engine stopped, the files swapped, the engine started. Only ours is stopped and started; whatever
# else holds the board's lock, nothing is changed under it.
change() {
	trap '' HUP PIPE
	exec 9> "$CHANGING"
	flock 9
	if ours "$SERVICE"; then
		trap 'rm -rf "$NEW"; $SUDO systemctl start $UNIT && echo "started the engine" || echo "the engine did NOT start: sudo systemctl status $UNIT"' EXIT
		$SUDO systemctl stop $UNIT
	else
		trap 'rm -rf "$NEW"' EXIT
	fi
	echo "$1 at $(date '+%Y-%m-%d %H:%M:%S')"
	no_settings=
	[ "${DELUQ_KEEP_SETTINGS:-1}" != 0 ] || no_settings=--no-settings
	[ "$1" = swap ] || no_settings=
	# It has 2 minutes: it reads little, and the engine is silent.
	if timeout -k 5 "${DELUQ_SWAP_SECONDS:-120}" flock -w 20 "$LOCK" \
		python3 -I "$NEW/card-swap.py" "$1" "$DIR" --share "$SHARE" $no_settings; then
		return 0
	fi
	echo "NOT CHANGED: the card and engine are as they were"
	return 1
}

restart_if_now() {
	if [ "$1" = now ]; then
		$SUDO systemctl restart lightdm
		echo "restarted lightdm"
	else
		echo "takes effect at the next boot (or with now: lightdm restarts)"
	fi
}

case "$1" in
install)
	desktop_files
	stale_mirror
	;;
desktop)
	drop_kiosk_only
	desktop_files
	stale_mirror
	restart_if_now "$2"
	;;
change)
	change "$2"
	exit
	;;
back)
	# Whatever a deploy that was cut off left there; one that swaps its files now is waited for.
	flock -w 180 "$CHANGING" rm -rf "$NEW"
	mkdir "$NEW"
	cp "$DIR/card-swap.py" "$DIR/card-settings.py" "$DIR/card-pace.py" "$NEW/"
	# Not looked at, a card that can't be read say, everything is compared with the engine stopped.
	look --new "$DIR/card.img.prev" || echo "going on without the look beforehand: this takes longer"
	change_over back
	;;
kiosk-only)
	FROM=$DIR
	if [ -f "$NEW/card.img" ]; then
		FROM=$NEW
		look || { rm -rf "$NEW"; echo "The cards couldn't be compared: nothing is changed." >&2; exit 1; }
	fi
	mkdir -p "$(dirname "$LOCK")" # flock makes the lock, not its folder: on a fresh board nothing else does
	desktop_files
	stale_mirror
	lightdm "autologin-session=deluq-kiosk"
	put "$ONLY" "" 755 <<-'SH'
	#!/bin/sh
	# Written by DeluQ's hdmi-kiosk-board.sh install; hdmi-kiosk-board.sh remove deletes it.
	# The kiosk-only X session (1eik2uul, ADR 0008): no desktop and no window manager, only the HDMI kiosk, which sizes
	# its window to the screen. Blanking off (Xorg is started with it off; this covers X started some other way), then
	# the kiosk, started again whenever it ends: Escape or Q only restarts it, as there is no desktop under it.
	# hdmi-kiosk-board.sh desktop brings the desktop back.
	# The monitor watch (x2wc6nsg): X turns no output on by itself for a monitor plugged in after boot, and a monitor
	# plugged back may stay dark. Every DELUQ_WATCH_SECONDS (2) it reads the kernel's status of each connector
	# (DELUQ_DRM, /sys/class/drm: card0-DP-1/status), with no program started, and asks xrandr only when one changes:
	# connected and off -> xrandr --auto (its preferred mode, which sizes the screen to it; the kiosk sees the new size
	# and starts again); plugged back with its mode kept by X -> that mode set afresh (--off, then --auto). Each change
	# is said once in kiosk.log. A failed xrandr is tried again at the next look. It ends with the session.
	xset s off
	xset s noblank
	xset -dpms
	cd "$(dirname "$0")"
	: > kiosk.log
	session=$$
	# has_mode <output> <xrandr's listing>: whether X shows the output on (a mode at a place: 1920x1080+0+0).
	has_mode() {
		while IFS= read -r line; do
			case $line in "$1 connected "*[0-9]x[0-9]*+[0-9]*+[0-9]*) return 0 ;; esac
		done <<-LISTING
		$2
		LISTING
		return 1
	}
	watch_monitors() {
		seen=" " # each connector's status at the last look, " DP-1=connected "
		while kill -0 "$session" 2> /dev/null; do
			now_seen=" "
			for f in "${DELUQ_DRM:-/sys/class/drm}"/card*-*/status; do
				[ -r "$f" ] && read -r status < "$f" || continue
				conn=${f%/status}
				conn=${conn##*/}
				conn=${conn#card*-}
				# The kernel's name to X's (modesetting): HDMI-A-1 is HDMI-1; DP-1 is DP-1.
				case $conn in HDMI-A-*) out=HDMI-${conn#HDMI-A-} ;; *) out=$conn ;; esac
				was=${seen#* "$out"=}
				[ "$was" = "$seen" ] && was= || was=${was%% *}
				if [ "$status" != "$was" ] && [ "$status" = connected ]; then
					if ! listing=$(xrandr --current); then
						echo "monitor watch: xrandr failed: trying $out again"
						continue # not noted: looked at again next time
					fi
					if ! has_mode "$out" "$listing"; then
						echo "monitor watch: $out is plugged in: turning it on"
						xrandr --output "$out" --auto
					elif [ "$was" = disconnected ]; then
						# Its mode kept while it was unplugged: set afresh, so the monitor gets a picture whatever the
						# link did. Between the two the screen may shrink, and the kiosk start again once (behind its
						# 1 s wait).
						echo "monitor watch: $out is plugged back: setting its mode again"
						xrandr --output "$out" --off
						xrandr --output "$out" --auto
					fi
				elif [ "$status" != "$was" ] && [ -n "$was" ]; then
					echo "monitor watch: $out is $status"
				fi
				now_seen="$now_seen$out=$status "
			done
			seen=$now_seen
			sleep "${DELUQ_WATCH_SECONDS:-2}"
		done
	}
	watch_monitors >> kiosk.log 2>&1 &
	while :; do
		./HdmiKiosk >> kiosk.log 2>&1
		sleep 1
	done
	SH
	put "$XSESSION" "$SUDO" 644 <<-DESKTOP
	[Desktop Entry]
	$MARK
	Type=Application
	Name=DeluQ kiosk
	Comment=The HDMI kiosk alone: no desktop, no window manager
	Exec=$ONLY
	DESKTOP
	# The board's tuning (1bh1qsw7, docs/benchmarks/board-tuning.md): board-tuning.sh apply as root before the engine
	# starts (every core's cpufreq governor to performance, Wi-Fi's receive thread to core 3), revert when the unit stops (desktop, remove). Root runs its
	# own copy, not the one in the user's folder. Restarted, so a redeploy applies the new script; if that fails, the
	# deploy goes on and the engine runs untuned (a tuning problem mustn't take the sound away).
	if [ -e "$TUNING" ] && ! ours "$TUNING"; then
		echo "left $TUNING as it is: install didn't write it"
	elif [ ! -f "$FROM/board-tuning.sh" ]; then
		echo "no $FROM/board-tuning.sh (hdmi-kiosk.sh copies it): the board's tuning not installed"
	else
		$SUDO mkdir -p "$(dirname "$TUNING_SH")"
		$SUDO install -m 755 "$FROM/board-tuning.sh" "$TUNING_SH"
		put "$TUNING" "$SUDO" 644 <<-UNIT
		$MARK
		# The board's real-time tuning for the DeluQ engine (Dex 1bh1qsw7): board-tuning.sh apply before the engine
		# starts, revert when this unit stops. sudo systemctl stop $TUNING_UNIT reverts it until the next boot.
		[Unit]
		Description=DeluQ board tuning (cpufreq governor performance)
		Before=$UNIT
		[Service]
		Type=oneshot
		RemainAfterExit=yes
		ExecStart=/bin/sh $TUNING_SH apply
		ExecStop=/bin/sh $TUNING_SH revert
		[Install]
		WantedBy=multi-user.target
		UNIT
		$SUDO systemctl daemon-reload
		$SUDO systemctl enable $TUNING_UNIT && $SUDO systemctl restart $TUNING_UNIT ||
			echo "$TUNING_UNIT didn't start (sudo systemctl status $TUNING_UNIT): the engine runs untuned"
	fi
	if [ -e "$SERVICE" ] && ! ours "$SERVICE"; then
		echo "left $SERVICE as it is: install didn't write it; the engine won't start at boot"
	else
		put "$SERVICE" "$SUDO" 644 <<-UNIT
		$MARK
		# The DeluQ engine at boot (1eik2uul, ADR 0008; drxaap06): the firmware headless, as its own program, deluq,
		# playing the card's song through the EVO 4 with the Push 2 display and the HDMI mirror until the service is
		# stopped (a clean stop: the Push 2 gets its colors back), keeping ~/deluq-share and the card in step (DELUQ_SHARE,
		# xdxkitf0; no folder there: no sync). It holds the board's lock while it runs; the run
		# scripts stop the service while they run. To keep the board: sudo systemctl stop $UNIT (it starts again at the
		# next boot). If it ends by itself (a crash), systemd starts it again 5 s later. After the clock is set where the
		# board waits for it (time-sync.target): the share sync compares the share's file times with now.
		[Unit]
		Description=DeluQ engine (deluq with the Push 2 and the HDMI mirror)
		After=sound.target time-sync.target $TUNING_UNIT
		Wants=time-sync.target $TUNING_UNIT
		[Service]
		User=$KUSER
		WorkingDirectory=$DIR
		Environment=HOME=/tmp
		# The WAV takes (RECORDINGS/) and bounces go in the user's share, on the card: /tmp is in memory on the board; the
		# share sync keeps the share and the card image in step.
		Environment=DELUQ_SHARE=$HOME/deluq-share
		# The Deluge's settings (its flash memory), beside the card image but not in it: a deploy replaces the card image
		# and leaves this file alone (nsapv3zr). Without the file the engine starts with the Deluge's defaults.
		Environment=DELUQ_SETTINGS=$DIR/settings.flash
		# The Push 2's factory colors, learned once and put back at each clean stop (1ju3sf73): no deploy touches it either.
		Environment=DELUQ_PUSH_PALETTE=$DIR/push-palette.txt
		# Any USB interface that can play the engine's mix, the one with the most outputs; hw:EVO4 would force one.
		Environment=HEADLESS_AUDIO=auto
		Environment=HEADLESS_CARD=$DIR/card.img
		Environment=HEADLESS_PUSH2_DISPLAY=1
		Environment=HEADLESS_HDMI_MIRROR=1
		# Off core 3, so that $WIFI_UNIT can keep the Wi-Fi driver's receive thread there: it holds a core for up to 5 ms,
		# and even a real-time thread waits (do48d05c). Here rather than for the real-time threads alone: systemd sets it
		# before the engine starts, and each thread it makes later has it too.
		CPUAffinity=0-2
		LimitRTPRIO=95
		LimitMEMLOCK=infinity
		LimitCORE=0
		ExecStart=/usr/bin/flock $LOCK $DIR/deluq
		Restart=always
		RestartSec=5
		[Install]
		WantedBy=multi-user.target
		UNIT
		$SUDO systemctl daemon-reload
		wifi_core
		$SUDO systemctl enable $UNIT
		# enable --now leaves a running service as it is: restarted, so a redeploy runs the new deluq.
		[ "$FROM" = "$NEW" ] || $SUDO systemctl restart $UNIT
	fi
	if [ "$FROM" = "$NEW" ]; then
		change_over swap || exit 1
		echo "To go back to the card and engine before: sh ~/deluq-kiosk/hdmi-kiosk-board.sh back"
	fi
	restart_if_now "$2"
	;;
remove)
	# xfwm4's compositing back as it was before the kiosk, through the desktop session's bus (systemd's user bus).
	if ours "$NOTED"; then
		before=$(head -n 1 "$NOTED")
		case "$before" in true|false) ;; *) before=true ;; esac
		if DBUS_SESSION_BUS_ADDRESS=${DBUS_SESSION_BUS_ADDRESS:-unix:path=/run/user/$(id -u)/bus} \
			xfconf-query -c xfwm4 -p /general/use_compositing -s "$before"; then
			rm -f "$NOTED"
			echo "set xfwm4's compositing back to $before"
		else
			echo "couldn't set xfwm4's compositing back: in the desktop, run" \
				"xfconf-query -c xfwm4 -p /general/use_compositing -s $before; then rm $NOTED"
		fi
	fi
	drop_kiosk_only
	for f in "$LIGHTDM" "$KIOSK" "$LOCKER" "$APPLAB" "$SESSION"; do
		if ours "$f"; then
			case "$f" in "$LIGHTDM") $SUDO rm -f "$f" ;; *) rm -f "$f" ;; esac
			echo "removed $f"
		elif [ -e "$f" ]; then
			echo "left $f as it is: install didn't write it"
		fi
	done
	restart_if_now "$2"
	;;
status)
	for f in "$LIGHTDM" "$KIOSK" "$LOCKER" "$APPLAB" "$SESSION" "$XSESSION" "$ONLY" "$SERVICE" "$TUNING" "$WIFI"; do
		if ours "$f"; then echo "installed: $f"; elif [ -e "$f" ]; then echo "not ours:  $f"; else echo "absent:    $f"; fi
	done
	pgrep -a HdmiKiosk || echo "HdmiKiosk not running"
	echo "$UNIT: $(systemctl is-enabled $UNIT 2>&1), $(systemctl is-active $UNIT 2>&1)"
	echo "$TUNING_UNIT: $(systemctl is-enabled $TUNING_UNIT 2>&1), $(systemctl is-active $TUNING_UNIT 2>&1)"
	echo "$WIFI_UNIT: $(systemctl is-enabled $WIFI_UNIT 2>&1), $(systemctl is-active $WIFI_UNIT 2>&1)"
	[ ! -f "$TUNING_SH" ] || sh "$TUNING_SH" status
	echo "xfwm4 compositing: $(DBUS_SESSION_BUS_ADDRESS=${DBUS_SESSION_BUS_ADDRESS:-unix:path=/run/user/$(id -u)/bus} \
		xfconf-query -c xfwm4 -p /general/use_compositing 2>&1)"
	# What lightdm will use, after every drop-in and lightdm.conf (a key there would override ours).
	/usr/sbin/lightdm --show-config 2>&1 | grep -E 'autologin-user=|autologin-session=|xserver-command=' || true
	DISPLAY=:0 xset q 2>/dev/null | grep -E 'timeout:|DPMS|Monitor is' || echo "can't read X's blanking settings on :0"
	;;
*)
	echo "usage: $0 install|kiosk-only [now]|back|desktop [now]|remove [now]|status" >&2
	exit 2
	;;
esac
