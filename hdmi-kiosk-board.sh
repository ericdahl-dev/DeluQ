#!/bin/sh
# The board's side of hdmi-kiosk.sh: makes the UNO Q boot straight into the HDMI kiosk (HdmiKiosk, the Push 2 display
# mirrored on HDMI) under the existing lightdm, Xorg and Xfce desktop, or undoes that. Run on the board as its desktop
# user (arduino), who may use sudo; hdmi-kiosk.sh copies it to ~/deluq-kiosk with the kiosk and runs it.
#   install  lightdm logs KIOSK_USER in at boot, with X's screen saver and DPMS off (50-deluq-hdmi-kiosk.conf); the
#            session turns blanking off again and starts the kiosk (deluq-hdmi-kiosk.desktop, kiosk-session.sh);
#            light-locker, which locks the session when the screen saver starts, and the Arduino App Lab window, which
#            opens over the kiosk and takes the keyboard, are kept from starting with this user's session (App Lab
#            still starts from the menu). The session also turns xfwm4's compositing off, noting what it was.
#            Takes effect at the next boot (or sudo systemctl restart lightdm, which ends the desktop session).
#   remove   puts xfwm4's compositing back as it was, and takes away exactly the files install and the session wrote
#            (each carries the marker line below), nothing else. The
#            kiosk executable and its log stay in ~/deluq-kiosk; hdmi-kiosk.sh remove says how to delete them.
#   status   what is installed and running.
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

case "$1" in
install)
	put "$LIGHTDM" "$SUDO" 644 <<-CONF
	$MARK
	# Boot straight into the desktop session, which starts the HDMI kiosk; X with its screen saver and DPMS off.
	[Seat:*]
	autologin-user=$KUSER
	autologin-user-timeout=0
	xserver-command=X -s 0 -dpms
	CONF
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
	for f in "$LIGHTDM" "$KIOSK" "$LOCKER" "$APPLAB" "$SESSION"; do
		if ours "$f"; then
			case "$f" in "$LIGHTDM") $SUDO rm -f "$f" ;; *) rm -f "$f" ;; esac
			echo "removed $f"
		elif [ -e "$f" ]; then
			echo "left $f as it is: install didn't write it"
		fi
	done
	;;
status)
	for f in "$LIGHTDM" "$KIOSK" "$LOCKER" "$APPLAB" "$SESSION"; do
		if ours "$f"; then echo "installed: $f"; elif [ -e "$f" ]; then echo "not ours:  $f"; else echo "absent:    $f"; fi
	done
	pgrep -a HdmiKiosk || echo "HdmiKiosk not running"
	echo "xfwm4 compositing: $(DBUS_SESSION_BUS_ADDRESS=${DBUS_SESSION_BUS_ADDRESS:-unix:path=/run/user/$(id -u)/bus} \
		xfconf-query -c xfwm4 -p /general/use_compositing 2>&1)"
	# What lightdm will use, after every drop-in and lightdm.conf (a key there would override ours).
	/usr/sbin/lightdm --show-config 2>&1 | grep -E 'autologin-user=|xserver-command=' || true
	DISPLAY=:0 xset q 2>/dev/null | grep -E 'timeout:|DPMS|Monitor is' || echo "can't read X's blanking settings on :0"
	;;
*)
	echo "usage: $0 install|remove|status" >&2
	exit 2
	;;
esac
