#!/bin/sh
# The board's real-time tuning for the DeluQ engine (Dex 1bh1qsw7; results in docs/benchmarks/board-tuning.md). Run as
# root by deluq-tuning.service, which hdmi-kiosk-board.sh kiosk-only installs and desktop and remove take away.
#   apply   every cpufreq policy's governor set to performance, so the cores stay at their top clock (2016 MHz on
#           the UNO Q). What each was before is noted in /run/deluq-tuning first, once: applying again keeps the
#           first note. Measured on the board with DEMO.XML: the engine's mean audio load fell from about 27 % to
#           about 5 %, the firmware's thread from about 56 % of a core to about 27 %.
#   revert  each noted governor put back (schedutil on the stock board), the notes dropped. Nothing noted: nothing
#           changes. /run is emptied at boot, when the governor is the kernel's default again anyway.
#   status  each policy's governor and clock.
# Env (for board-tuning-test.sh): TUNING_ROOT (default /) stands in for the root.
ROOT=${TUNING_ROOT:-}
CPUFREQ=$ROOT/sys/devices/system/cpu/cpufreq
NOTES=$ROOT/run/deluq-tuning

case "$1" in
apply)
	mkdir -p "$NOTES" || exit 1
	rc=0
	for p in "$CPUFREQ"/policy*; do
		[ -d "$p" ] || continue
		name=${p##*/}
		if ! grep -qw performance "$p/scaling_available_governors" 2>/dev/null; then
			echo "$name: no performance governor in this kernel; left at $(cat "$p/scaling_governor")" >&2
			rc=1
			continue
		fi
		[ -f "$NOTES/$name" ] || cat "$p/scaling_governor" > "$NOTES/$name"
		echo performance > "$p/scaling_governor" || rc=1
		echo "$name: performance (was $(cat "$NOTES/$name"))"
	done
	exit $rc
	;;
revert)
	for p in "$CPUFREQ"/policy*; do
		name=${p##*/}
		[ -f "$NOTES/$name" ] || continue
		cat "$NOTES/$name" > "$p/scaling_governor" && rm -f "$NOTES/$name"
		echo "$name: $(cat "$p/scaling_governor") again"
	done
	exit 0
	;;
status)
	for p in "$CPUFREQ"/policy*; do
		[ -d "$p" ] || continue
		echo "${p##*/}: $(cat "$p/scaling_governor") at $(cat "$p/scaling_cur_freq" 2>/dev/null || echo '?') kHz"
	done
	;;
*)
	echo "usage: $0 apply|revert|status" >&2
	exit 2
	;;
esac
