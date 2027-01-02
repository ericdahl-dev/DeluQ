#!/bin/sh
# Cross-build HeadlessTests (the firmware's start-up and scheduler, headless, cross/board-build.cmake) in the devvm, copy it (stripped) to
# the UNO Q with the card image (the folder deluge/tests/unit/headless/card made into a FAT32 disk image), and run it
# there through the sound card, under the board's lock (~/deluge-run/.board.lock: the board is shared). The devvm needs
# dosfstools and mtools (mkfs.fat, mcopy).
# Usage: ./headless-run.sh [CppUTest args, e.g. -sg HeadlessBoot]   Env: HEADLESS_AUDIO (the sound card, default auto; auto: any USB interface), HEADLESS_SECONDS, HEADLESS_PLAY_SECONDS, HEADLESS_TIMEOUT, HOST_AUDIO_TAP (e.g. tap.raw:
#   ~/deluge-run/tap.raw; /run/tap.raw with DELUGE_DOCKER=1), DELUGE_DOCKER (1: run in deluge-armhf),
#   HEADLESS_PUSH2_DISPLAY (1: the song plays with the firmware's OLED on the Push 2 display; natively only, the
#   container has no USB device), HEADLESS_PUSH2_REFRESH_FPS (with it: send the last frame again at this rate),
#   HEADLESS_HDMI_MIRROR (default 1: the same frames and the card's levels go to the HDMI kiosk, hdmi-kiosk.sh; 0: off;
#   natively only)
#   HEADLESS_PUSH2_MIDI (default 1: with HEADLESS_PUSH2_DISPLAY=1 the Push 2 is the surface over its User Port too, pads,
#   buttons and encoders in, pad colors and LEDs out; 0: display only), HEADLESS_PUSH2_LOG (1: print each message
#   from the Push 2 but channel pressure), HEADLESS_TAIL (lines of the run's output shown, default 40),
#   HEADLESS_REALTIME (default 1: the firmware's thread is real-time while the main loop runs, ADR 0009; 0: ordinary)
set -e
cd "$(dirname "$0")"
# HEADLESS_TAIL goes into the board's command line: a number only.
case "${HEADLESS_TAIL:-40}" in '' | *[!0-9]*) echo "HEADLESS_TAIL must be a number of lines, not '$HEADLESS_TAIL'" >&2; exit 2 ;; esac
. ./board-env.sh
. ./board-pause.sh
ssh devvm-deluge-port-spike 'cd '"$PWD"' && docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -v $PWD:/src -w /src/deluge deluge-cross sh -c "cmake -C /src/cross/board-build.cmake -S tests -B build-cross-main -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON > /src/build-main.log 2>&1 && ninja -C build-cross-main -j12 HeadlessTests >> /src/build-main.log 2>&1 && arm-linux-gnueabihf-strip --strip-debug -o build-cross-main/HeadlessTests.stripped build-cross-main/unit/headless/HeadlessTests" || { grep -m12 "error:\|undefined reference\|multiple definition" build-main.log | cut -c1-260; exit 1; }
cd deluge && rm -f build-cross-main/card.img && mkfs.fat -C -F 32 -n DELUGE build-cross-main/card.img 65536 > /dev/null && mcopy -s -i build-cross-main/card.img tests/unit/headless/card/* ::'
# The board is shared: the copy and the run take its lock, ~/deluge-run/.board.lock, waiting for whoever has
# it. One ssh carries HeadlessTests and the card image as a tar. The run's output goes to ~/deluge-run/headless-out.txt
# (removed after) so the script exits with HeadlessTests' status, not tail's: a failing or killed run exits nonzero.
# It runs directly on the board (its armhf libraries, real-time rights from /etc/security/limits.d), in ~/deluge-run, so
# a relative HOST_AUDIO_TAP lands there; DELUGE_DOCKER=1 runs it in deluge-armhf instead, ~/deluge-run at /run.
H="HEADLESS_AUDIO=$HEADLESS_AUDIO HEADLESS_SECONDS=${HEADLESS_SECONDS:-10} HEADLESS_PLAY_SECONDS=${HEADLESS_PLAY_SECONDS:-60} HOST_AUDIO_TAP=${HOST_AUDIO_TAP:-} HEADLESS_PUSH2_DISPLAY=${HEADLESS_PUSH2_DISPLAY:-0} HEADLESS_PUSH2_REFRESH_FPS=${HEADLESS_PUSH2_REFRESH_FPS:-0} HEADLESS_HDMI_MIRROR=${HEADLESS_HDMI_MIRROR:-1} HEADLESS_PUSH2_MIDI=${HEADLESS_PUSH2_MIDI:-1} HEADLESS_PUSH2_LOG=${HEADLESS_PUSH2_LOG:-0} HEADLESS_REALTIME=${HEADLESS_REALTIME:-1}"
if [ "${DELUGE_DOCKER:-0}" = 1 ]; then
	RUN="G=\$(getent group audio | cut -d: -f3) && docker run --rm --init -u 1000:1000 --group-add \$G --device /dev/snd \
		--cap-add SYS_NICE --cap-add IPC_LOCK --ulimit rtprio=95 --ulimit memlock=-1 -e HOME=/tmp -e HEADLESS_CARD=/run/card.img \
		$(for v in $H; do printf -- '-e %s ' "$v"; done)-v ~/deluge-run:/run -w /run deluge-armhf timeout -s KILL ${HEADLESS_TIMEOUT:-150} /run/HeadlessTests"
else
	# Without real-time rights (rtprio 80, what the audio thread asks for) the run falls back to SCHED_OTHER and still
	# passes: stop if limits.d isn't applied.
	RUN="ulimit -c 0 && r=\$(ulimit -r) && { [ \"\$r\" = unlimited ] || [ \"\$r\" -ge 80 ] || { echo \"no rtprio: limits.d not applied\" >&2; exit 1; }; } &&
		env HOME=/tmp HEADLESS_CARD=\$HOME/deluge-run/card.img $H timeout -s KILL ${HEADLESS_TIMEOUT:-150} ./HeadlessTests"
fi
# deluq-engine.service, if active, steps aside until this ends (board-pause.sh).
board_pause
tar -czf - -C deluge/build-cross-main --transform 's,^HeadlessTests\.stripped$,HeadlessTests,' HeadlessTests.stripped card.img |
ssh $BOARD "flock -n ~/deluge-run/.board.lock true || echo \"waiting for the board's lock (~/deluge-run/.board.lock)\" >&2; ${BOARD_RUN_GUARD}board_run_guard flock ~/deluge-run/.board.lock sh -c 'cd ~/deluge-run && tar -xzmf - &&
	$RUN -v $* > ~/deluge-run/headless-out.txt 2>&1
	rc=\$?; grep -vE \"^\\\$\" ~/deluge-run/headless-out.txt | tail -${HEADLESS_TAIL:-40}; rm -f ~/deluge-run/headless-out.txt; exit \$rc'" &
board_wait
