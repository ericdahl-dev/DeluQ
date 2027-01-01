#!/bin/sh
# The board's real-time tuning for the DeluQ engine (Dex 1bh1qsw7; results in docs/benchmarks/board-tuning.md). Run as
# root by deluq-tuning.service, which hdmi-kiosk-board.sh kiosk-only installs and desktop and remove take away.
#   apply   every cpufreq policy's governor set to performance, so the cores stay at their top clock (2016 MHz on
#           the UNO Q). What each was before is noted in /run/deluq-tuning first, once: applying again keeps the
#           first note. Measured on the board with DEMO.XML: the engine's mean audio load fell from about 27 % to
#           about 5 %, the firmware's thread from about 56 % of a core to about 27 %.
#   revert  each noted governor put back (schedutil on the stock board), the notes dropped. Nothing noted: nothing
#           changes. /run is emptied at boot, when the governor is the kernel's default again anyway.
#   status  each policy's governor and clock, and the cores of the Wi-Fi driver's receive thread.
#   wifi    keeps the Wi-Fi driver's receive thread on core 3 while the engine keeps off it (deluq-wifi-core.service, which
#           runs and stops with the engine's; Dex do48d05c). The thread takes packets for up to 5 ms at a time and lets no
#           other thread on its core meanwhile, not even a real-time one: on the engine's core, a copy over the network makes
#           the engine late. But on core 3 with the engine still free to go there, it is late far more often still. So the
#           thread is moved only once every thread of the engine's service is seen to be off core 3 (CPUAffinity= in that
#           service), and goes back to every core if that no longer holds. Looked at every 10 s: a thread that comes late,
#           as at boot, or anew, as when the driver is loaded again, is found then. Each change is said, for the journal.
#           An export's process (deluq-bounce, which the engine starts on core 3) is passed over: it isn't the engine.
#   wifi-off  the thread on every core again.
#   beside  the services that carry the network and the logs (BESIDE_UNITS: tailscaled, ssh, the journal, wpa_supplicant,
#           smbd) put on core 3 with all their threads, once, and only while the engine is kept off that core. What they
#           start later stays there too: every session opened over ssh from then on, with all it runs (a shell, the far
#           end of an scp or rsync, a build), has core 3 alone, so a copy to or from the board shares one core with the
#           Wi-Fi's thread and gets slower. A session that was open before keeps every core. Their packets pass the
#           kernel's network code on the core they run on, with every other thread locked out of it meanwhile, as with
#           the Wi-Fi's thread. A switch, by hand and as root (sudo: taskset on another user's process is refused
#           otherwise, and each refusal is said): no service runs it, nothing is written down, and a restart of a
#           service or of the board undoes it. Not yet tried on the board.
#   beside-off  those services on every core again, as root too, and with them every process of a user's session that
#           has core 3 alone (the sessions opened over ssh after beside; no need to log out and in again). A process
#           pinned elsewhere by hand is left as it is.
# Env (for board-tuning-test.sh): TUNING_ROOT (default /) stands in for the root, TASKSET for taskset, WIFI_EVERY the
# seconds between two looks (10), WIFI_LOOKS how many (no end).
ROOT=${TUNING_ROOT:-}
CPUFREQ=$ROOT/sys/devices/system/cpu/cpufreq
NOTES=$ROOT/run/deluq-tuning
WIFI_CORE=3
TASKSET=${TASKSET:-taskset}

# The network drivers' receive threads, by pid. The kernel names each napi/<device>-<number>, whatever the driver; the
# UNO Q has one, its Wi-Fi's (ath10k), today napi/dummy#-0. None is good to have on the engine's core. Only the kernel's
# own: a child of kthreadd, 2.
packet_threads() {
	for c in $(grep -ls '^napi/' "$ROOT"/proc/[0-9]*/comm); do
		c=${c%/comm}
		! grep -q '^PPid:[[:space:]]*2$' "$c/status" 2> /dev/null || echo "${c##*/}"
	done
}
# cores <list>: every packet thread that isn't yet on these cores put there, and said.
cores() {
	for pid in $(packet_threads); do
		[ "$(cores_of "$pid")" != "$1" ] || continue
		if $TASKSET -pc "$1" "$pid" > /dev/null; then
			echo "Wi-Fi's receive thread ($pid): on core $1"
		else
			echo "couldn't put Wi-Fi's receive thread ($pid) on core $1" >&2
		fi
	done
}
cores_of() { sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$ROOT/proc/$1/status" 2> /dev/null; }
# exporter <pid> <pids>: true for the export's own process (export_job.cpp), which the engine starts on the Wi-Fi's core: one
# of that name, or the shell it begins as, started by a process of the service (pids).
exporter() {
	case $(cat "$ROOT/proc/$1/comm" 2> /dev/null) in deluq-bounce | sh) ;; *) return 1 ;; esac
	parent=$(sed -n 's/^PPid:[[:space:]]*//p' "$ROOT/proc/$1/status" 2> /dev/null)
	for other in $2; do
		[ "$other" != "$parent" ] || return 0
	done
	return 1
}
# engine_off_wifi_core: true if the engine's service runs, and none of its threads may go on the Wi-Fi's core. An export's
# process may: it is not the engine.
engine_off_wifi_core() {
	seen=1
	pids=$(cat "$ROOT/sys/fs/cgroup/system.slice/deluq-engine.service/cgroup.procs" 2> /dev/null)
	for p in $pids; do
		! exporter "$p" "$pids" || continue
		for mask in $(sed -n 's/^Cpus_allowed:[[:space:]]*//p' "$ROOT/proc/$p"/task/*/status 2> /dev/null); do
			[ $((0x$mask >> WIFI_CORE & 1)) = 0 ] || return 1
			seen=0
		done
	done
	return $seen
}

# beside <cores>: every thread of each of the services put on these cores, and said. One that isn't there is passed over.
beside() {
	for unit in ${BESIDE_UNITS:-tailscaled.service ssh.service systemd-journald.service wpa_supplicant.service smbd.service}; do
		for pid in $(cat "$ROOT/sys/fs/cgroup/system.slice/$unit/cgroup.procs" 2> /dev/null); do
			if $TASKSET -apc "$1" "$pid" > /dev/null; then
				echo "$unit ($pid): on core $1"
			else
				echo "couldn't put $unit ($pid) on core $1" >&2
			fi
		done
	done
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
	for pid in $(packet_threads); do
		echo "Wi-Fi's receive thread ($pid): on core $(cores_of "$pid")"
	done
	;;
wifi)
	said=""
	looks=0
	while :; do
		if engine_off_wifi_core; then
			cores $WIFI_CORE
			now=moved
			[ -n "$(packet_threads)" ] || now="no Wi-Fi receive thread found: a fast copy over the network may make the engine late"
		else
			cores 0-$WIFI_CORE
			now="the engine isn't kept off core $WIFI_CORE: Wi-Fi's receive thread left on every core"
		fi
		[ "$now" = "$said" ] || [ "$now" = moved ] || echo "$now"
		said=$now
		looks=$((looks + 1))
		[ "$looks" != "${WIFI_LOOKS:-}" ] || exit 0
		sleep "${WIFI_EVERY:-10}"
	done
	;;
wifi-off)
	cores 0-$WIFI_CORE
	;;
beside)
	if engine_off_wifi_core; then
		beside $WIFI_CORE
	else
		echo "the engine isn't kept off core $WIFI_CORE: nothing moved"
	fi
	;;
beside-off)
	beside 0-$WIFI_CORE
	# Sessions opened over ssh after beside live in scopes of their own under user.slice, not in ssh.service, and took
	# core 3 from sshd. Only what may run on that core alone is given the others back: a pin made by hand stays.
	for procs in $(find "$ROOT/sys/fs/cgroup/user.slice" -name cgroup.procs 2> /dev/null | sort); do
		for pid in $(cat "$procs" 2> /dev/null); do
			[ "$(cores_of "$pid")" = "$WIFI_CORE" ] || continue
			if $TASKSET -apc 0-$WIFI_CORE "$pid" > /dev/null; then
				echo "session of a user ($pid): on core 0-$WIFI_CORE"
			else
				echo "couldn't put the session's $pid on core 0-$WIFI_CORE" >&2
			fi
		done
	done
	;;
*)
	echo "usage: $0 apply|revert|status|wifi|wifi-off|beside|beside-off" >&2
	exit 2
	;;
esac
