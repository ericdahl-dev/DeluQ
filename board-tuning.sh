#!/bin/sh
# The board's real-time tuning for the DeluQ engine (Dex 1bh1qsw7; results in docs/benchmarks/board-tuning.md). Run as
# root by deluq-tuning.service, which hdmi-kiosk-board.sh kiosk-only installs and desktop and remove take away.
#   apply   every cpufreq policy's governor set to performance, so the cores stay at their top clock (2016 MHz on
#           the UNO Q). What each was before is noted in /run/deluq-tuning first, once: applying again keeps the
#           first note. Measured on the board with DEMO.XML: the engine's mean audio load fell from about 27 % to
#           about 5 %, the firmware's thread from about 56 % of a core to about 27 %.
#           Then the Wi-Fi driver's receive thread is kept on core 3, which the engine's service keeps off (CPUAffinity= in
#           hdmi-kiosk-board.sh). It takes packets for up to 5 ms at a time without letting even a real-time thread in,
#           so on the engine's core a copy over the network made it late (Dex do48d05c). At boot the thread comes about
#           20 s in, after this script: it is waited for in the background.
#   revert  the thread on every core again; each noted governor put back (schedutil on the stock board), the notes
#           dropped. Nothing noted: no governor changes. /run is emptied at boot, when the governor is the kernel's default again anyway.
#   status  each policy's governor and clock, and the thread's cores.
# Env (for board-tuning-test.sh): TUNING_ROOT (default /) stands in for the root, TASKSET for taskset, WIFI_WAIT the
# seconds to wait for the thread (120).
ROOT=${TUNING_ROOT:-}
CPUFREQ=$ROOT/sys/devices/system/cpu/cpufreq
NOTES=$ROOT/run/deluq-tuning
WIFI_CORE=3
TASKSET=${TASKSET:-taskset}

# The network drivers' receive threads, by pid. The kernel names each napi/<device>-<number>, whatever the driver; the
# UNO Q has one, its Wi-Fi's (ath10k), today napi/dummy#-0. None is good to have on the engine's core. Only the kernel's
# own: a child of kthreadd, 2.
packet_threads() {
	for c in "$ROOT"/proc/[0-9]*/comm; do
		case "$(cat "$c" 2> /dev/null)" in
		napi/*)
			c=${c%/comm}
			! grep -q '^PPid:[[:space:]]*2$' "$c/status" 2> /dev/null || echo "${c##*/}"
			;;
		esac
	done
}
# cores <list>: every packet thread on these cores; fails if there is none.
cores() {
	found=1
	for pid in $(packet_threads); do
		found=0
		if $TASKSET -pc "$1" "$pid" > /dev/null; then
			echo "Wi-Fi's receive thread ($pid): on core $1"
		else
			echo "couldn't put Wi-Fi's receive thread ($pid) on core $1" >&2
		fi
	done
	return $found
}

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
	if [ ! -d "$ROOT/sys/devices/system/cpu/cpu$WIFI_CORE" ]; then
		echo "no core $WIFI_CORE: Wi-Fi's receive thread left where it is" >&2
	elif ! cores $WIFI_CORE; then
		(
			left=${WIFI_WAIT:-120}
			while [ "$left" -gt 0 ]; do
				sleep 1
				left=$((left - 1))
				cores $WIFI_CORE && exit 0
			done
			echo "no Wi-Fi receive thread found: none moved; a fast copy over the network may be heard" >&2
		) &
	fi
	exit 0
	;;
revert)
	[ ! -d "$ROOT/sys/devices/system/cpu/cpu$WIFI_CORE" ] || cores 0-$WIFI_CORE || true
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
	for pid in $(packet_threads); do
		echo "Wi-Fi's receive thread ($pid): on core $(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$ROOT/proc/$pid/status")"
	done
	;;
*)
	echo "usage: $0 apply|revert|status" >&2
	exit 2
	;;
esac
