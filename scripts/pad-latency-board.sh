#!/bin/sh
# How long a pad hit takes to be heard, measured on the board with nobody there (docs/benchmarks/pad-latency.md). Runs ON
# the board: deluq with a pretend pad (DELUQ_PAD_LATENCY) and a song and card of its own, through the real sound card, once
# for each arm. The engine's service is stopped first and started again however this ends: done, failed, Ctrl-C, or the
# connection lost. It changes no setting and never opens the user's card, share or settings.
# It makes sound: a quiet repeating chord on the left and ticks on the right (about -40 dBFS). HEADLESS_AUDIO=null: none,
# but then the sound card's part isn't measured.
# Usage: sh pad-latency-board.sh <deluq> <pad-latency.img> <folder for the results> [hits: 3000]
#   the image: scripts/card-image.sh pad-latency.img deluge/tests/unit/headless/pad_latency
# Env: ARMS (default "today once both"): today, once (DELUQ_NOTES_AT_ONCE), whole (DELUQ_WHOLE_PERIODS), both.
#   3000 hits take about 6 minutes an arm.
# In the folder, for each arm: <arm>.txt, the engine's log and report, and <arm>.csv, each hit's steps.
# Checked by scripts/pad-latency-board-test.sh.
set -u
bin=${1:-}; card=${2:-}; out=${3:-}; hits=${4:-3000}
UNIT=deluq-engine
LOCK=${LOCK:-$HOME/deluge-run/.board.lock}
[ -x "$bin" ] && [ -r "$card" ] && [ -n "$out" ] || { echo "Usage: pad-latency-board.sh <deluq> <pad-latency.img> <folder> [hits]" >&2; exit 2; }
case $hits in '' | *[!0-9]* | 0) echo "pad-latency-board.sh: hits must be a number, not '$hits'" >&2; exit 2 ;; esac
for arm in ${ARMS:=today once both}; do
	case $arm in today | once | whole | both) ;; *) echo "pad-latency-board.sh: no arm '$arm'" >&2; exit 2 ;; esac
done
mkdir -p "$out" || exit 1
bin=$(realpath "$bin"); card=$(realpath "$card"); out=$(realpath "$out")

stopped=0
run=
finish() {
	trap '' INT TERM HUP PIPE
	if [ -n "$run" ]; then # it stops cleanly, the Push 2 handed back, within about 2 s
		kill -TERM "$run" 2> /dev/null
		wait "$run"
		flock -w 5 "$LOCK" true # flock ends at once, and deluq still holds the lock until it has stopped
	fi
	if [ $stopped = 1 ]; then
		sudo -n systemctl start $UNIT && echo "started $UNIT again" 2> /dev/null ||
			echo "couldn't start $UNIT again: sudo systemctl start $UNIT" >&2
	fi
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP
case $(systemctl is-active $UNIT 2> /dev/null) in active | activating)
	stopped=1 # first, so a stop cut short is undone too
	sudo -n systemctl stop $UNIT || { echo "pad-latency-board.sh: couldn't stop $UNIT" >&2; exit 1; }
	echo "stopped $UNIT for the measurement"
	;;
esac
{ uname -a; date -u; cat /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; ulimit -r; sha256sum "$bin" "$card"; } > "$out/machine.txt" 2>&1

failed=0
for arm in $ARMS; do
	once=0; whole=0
	case $arm in once | both) once=1 ;; esac
	case $arm in whole | both) whole=1 ;; esac
	echo "$arm: $hits hits"
	# As the service runs it (hdmi-kiosk-board.sh), less the share, the settings and the user's card. The time is a limit: a hit
	# takes a quarter of a second at most, and one that is lost half a second more.
	# timeout outside, as it passes a TERM on to all it runs, and flock doesn't.
	env HOME=/tmp HEADLESS_AUDIO="${HEADLESS_AUDIO:-hw:EVO4}" HEADLESS_CARD="$card" HEADLESS_PUSH2_DISPLAY=1 \
		HEADLESS_HDMI_MIRROR=1 DELUQ_PUSH_PALETTE="$HOME/deluq-kiosk/push-palette.txt" DELUQ_NOTES_AT_ONCE=$once \
		DELUQ_WHOLE_PERIODS=$whole DELUQ_PAD_LATENCY="$hits" DELUQ_PAD_LATENCY_CSV="$out/$arm.csv" \
		timeout -k 10 $((hits / 2 + 120)) flock "$LOCK" "$bin" > "$out/$arm.txt" 2>&1 &
	run=$!
	wait $run
	code=$?
	run=
	if [ $code != 0 ] || ! grep -q '^pad to sound' "$out/$arm.txt"; then
		echo "$arm: it failed ($code)"; tail -5 "$out/$arm.txt" | sed 's/^/  /'
		failed=1
		continue
	fi
	grep -E '^(firmware thread|audio routine|engine late|surface pump)' "$out/$arm.txt" | sed 's/^/  /'
	sed -n '/^pad latency:/,/^each hit:/p' "$out/$arm.txt" | sed 's/^/  /'
done
echo "results: $out"
exit $failed
