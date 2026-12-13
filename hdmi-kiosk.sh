#!/bin/sh
# The HDMI kiosk on the UNO Q (Dex ticket fz63lskj, ADR 0007): the Push 2 display's frames scaled up on the board's
# HDMI output, with a status line, in a fullscreen X11 window under the board's lightdm, Xorg and Xfce desktop.
#   ./hdmi-kiosk.sh install  cross-builds HdmiKiosk in the devvm (deluge-cross, build-cross-main, as headless-run.sh),
#                            copies it and hdmi-kiosk-board.sh to the board's ~/deluq-kiosk, and runs
#                            hdmi-kiosk-board.sh install there: autologin, blanking off, the kiosk started with the
#                            session, light-locker kept from starting. A kiosk already running restarts on the new
#                            executable; the rest takes effect at the next boot. Run it again after a change: it is
#                            idempotent.
#   ./hdmi-kiosk.sh remove   hdmi-kiosk-board.sh remove on the board: the files install wrote are taken away, and
#                            the board boots to the login screen with its old blanking again. ~/deluq-kiosk (the
#                            executable, the board script, the log) stays; it says how to delete it.
#   ./hdmi-kiosk.sh status   what is installed and running on the board.
# The kiosk only reads the engine's shared memory (/dev/shm/deluq-hdmi-mirror) and /proc: it never takes the board's
# lock or opens the Push 2 or the sound card, so it needn't wait for the lock, and the suites run while it shows.
# The engine publishes only when asked: HEADLESS_HDMI_MIRROR=1 ./headless-run.sh -sg HeadlessPlayback.
# The board needs libx11-6:armhf (apt, once).
set -e
cd "$(dirname "$0")"
BOARD=arduino@192.168.3.74
case "$1" in
install)
	ssh devvm-deluge-port-spike 'cd '"$PWD"' && docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -v $PWD:/src -w /src/deluge deluge-cross sh -c "cmake -S tests -B build-cross-main -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_OPT=-O2 -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON > /src/build-main.log 2>&1 && ninja -C build-cross-main HdmiKiosk >> /src/build-main.log 2>&1 && arm-linux-gnueabihf-strip -o build-cross-main/HdmiKiosk.stripped build-cross-main/unit/surface/HdmiKiosk" || { grep -m12 "error:\|undefined reference\|Xlib\|HdmiKiosk" build-main.log | cut -c1-260; echo "No HdmiKiosk target? The deluge-cross image needs libx11-dev:armhf: docker build -t deluge-cross -f cross/Dockerfile cross"; exit 1; }'
	# Unpacked beside, then renamed into place: a running kiosk keeps its old executable until it restarts.
	tar -czf - -C deluge/build-cross-main --transform 's,^HdmiKiosk\.stripped$,HdmiKiosk,' HdmiKiosk.stripped \
		-C "$PWD" hdmi-kiosk-board.sh |
		ssh $BOARD 'mkdir -p ~/deluq-kiosk/.new && tar -xzmf - -C ~/deluq-kiosk/.new &&
			mv -f ~/deluq-kiosk/.new/HdmiKiosk ~/deluq-kiosk/.new/hdmi-kiosk-board.sh ~/deluq-kiosk/ && rmdir ~/deluq-kiosk/.new &&
			sh ~/deluq-kiosk/hdmi-kiosk-board.sh install && { pkill -x HdmiKiosk && echo "restarted the running kiosk" || true; }'
	;;
remove)
	# The session's loop first (it would start the kiosk again), then the kiosk. The [k] keeps pkill -f from matching
	# this very command line.
	ssh $BOARD 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh remove && { pkill -f "deluq-kiosk/[k]iosk-session.sh"; pkill -x HdmiKiosk; true; }'
	echo "Left on the board: ~/deluq-kiosk (HdmiKiosk, hdmi-kiosk-board.sh, kiosk.log). To delete them:"
	echo "  ssh $BOARD 'rm ~/deluq-kiosk/HdmiKiosk ~/deluq-kiosk/hdmi-kiosk-board.sh ~/deluq-kiosk/kiosk.log && rmdir ~/deluq-kiosk'"
	;;
status)
	ssh $BOARD 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh status'
	;;
*)
	echo "usage: $0 install|remove|status" >&2
	exit 2
	;;
esac
