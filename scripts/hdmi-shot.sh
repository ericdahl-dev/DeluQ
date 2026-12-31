#!/bin/sh
# A picture of the board's HDMI screen, as a PNG on this machine.
# Usage: scripts/hdmi-shot.sh [-o PATH]
#   Without -o, the picture is hdmi-YYYYMMDD-HHMMSS.png in the current folder.
#   BOARD=user@host picks another board (else the first line of ~/.config/deluq/board, as hdmi-kiosk.sh).
# hdmi-grab.py goes to the board on ssh's stdin (nothing is left there) and reads the X screen with libX11, niced, as
# a PPM: read-only, it doesn't stop the sound or take the board's lock. The PNG is made here, with python3's standard
# library. Tests: scripts/hdmi-shot-test.sh.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
. "$here/../board-env.sh"
usage() { sed -n 3,5p "$0" | sed 's/^# //'; }
out=
while [ $# -gt 0 ]; do
	case $1 in
	-o)
		[ $# -ge 2 ] || { usage >&2; exit 2; }
		out=$2
		shift 2
		;;
	-h | --help) usage; exit 0 ;;
	*) usage >&2; exit 2 ;;
	esac
done
[ -n "$out" ] || out=hdmi-$(date +%Y%m%d-%H%M%S).png
ppm=$(mktemp)
trap 'rm -f "$ppm"' EXIT
trap 'exit 130' INT TERM HUP
if ! ssh "$BOARD" 'DISPLAY=:0 XAUTHORITY=$HOME/.Xauthority nice python3 -' < "$here/hdmi-grab.py" > "$ppm"; then
	echo "hdmi-shot: the grab on $BOARD failed" >&2
	exit 1
fi
python3 "$here/hdmi-grab.py" png "$ppm" "$out"
echo "$out"
