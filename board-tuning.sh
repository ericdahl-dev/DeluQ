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
	# Always 0, even when a policy can't be set: a oneshot unit whose start fails is never stopped, so its revert would
	# never run for the policies that were set. What couldn't be set is said, for the journal.
	mkdir -p "$NOTES" || exit 0
	for p in "$CPUFREQ"/policy*; do
		[ -d "$p" ] || continue
		name=${p##*/}
		if ! grep -qw performance "$p/scaling_available_governors" 2>/dev/null; then
			echo "$name: no performance governor in this kernel; left at $(cat "$p/scaling_governor")" >&2
			continue
		fi
		if [ ! -f "$NOTES/$name" ]; then
			was=$(cat "$p/scaling_governor") && [ -n "$was" ] || { echo "$name: can't read its governor; left" >&2; continue; }
			echo "$was" > "$NOTES/$name"
		fi
		if echo performance > "$p/scaling_governor"; then
			echo "$name: performance (was $(cat "$NOTES/$name"))"
		else
			echo "$name: couldn't set performance" >&2
		fi
	done
	exit 0
	;;
revert)
	for p in "$CPUFREQ"/policy*; do
		name=${p##*/}
		[ -f "$NOTES/$name" ] || continue
		if cat "$NOTES/$name" > "$p/scaling_governor"; then
			rm -f "$NOTES/$name"
			echo "$name: $(cat "$p/scaling_governor") again"
		else
			echo "$name: couldn't put $(cat "$NOTES/$name") back; still noted in $NOTES" >&2
		fi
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
