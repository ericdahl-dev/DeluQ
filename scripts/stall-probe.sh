#!/bin/sh
# One session on the board, 15 minutes at most, that decides between the causes of the engine's 2 to 3 ms stalls (Dex
# ea1nswib, 5iefgla6, do48d05c; the causes and what each predicts are in the stall analysis of 2026-12-31). Run as root
# on the board while a song plays, and only with Eric's yes for that very run.
#
#   stall-probe.sh snapshot [folder]        what the board is: kernel, its options and tracers, where interrupts and
#                                           real-time threads live, whether the engine's memory is locked. Reads only.
#   stall-probe.sh watch <seconds> [folder] once a second: for every real-time thread, the kernel's packet and softirq
#                                           threads and every thread of the engine, its page faults, CPU time and time
#                                           spent waiting for a core; interrupts and softirqs by core; writeback. Reads only.
#   stall-probe.sh timerlat <seconds> [folder] --change
#                                           the kernel's timerlat tracer on the engine's cores, stopping at the first wake
#                                           that is over PROBE_STOP_US (1500) late, with what ran meanwhile. Changes the
#                                           tracer's settings and puts every one back, also when interrupted.
#   stall-probe.sh report <folder>          what the samples say, cause by cause. Runs anywhere (a PC too).
#   stall-probe.sh all [folder] [--change]  snapshot, watch 330 s, with --change timerlat 330 s, report: under 12 minutes.
#                                           330 s each, because the card's periods bunched every 305 s on the board
#                                           (docs/audits/hardware-timing.md, item 6): each half sees one such event.
#
# Cost while it runs. snapshot: one read of the engine's memory map, which holds the map's lock for a few milliseconds
# against a thread of the engine that maps or unmaps memory then (not against the audio routine, which doesn't). watch:
# one awk a second over some 60 small files, at nice 19 on PROBE_OWN_CORE (3, the Wi-Fi's core, where the engine never
# is). timerlat: one kernel thread on each of the engine's cores, above every thread of the engine, that wakes every
# millisecond for a few microseconds: under 1 % of a core, but it can itself cost a late period, so it is a switch.
# Everything is written to memory (/run), never to the eMMC, whose writes are one of the suspects.
#
# Env: PROBE_ROOT stands in for / (stall-probe-test.sh); PROBE_CORES the engine's cores (0-2); PROBE_OWN_CORE (3);
# PROBE_EVERY seconds between samples (1); PROBE_BETWEEN a command to run in place of the sleep (the test's);
# PROBE_STOP_US (1500); PROBE_UNIT the engine's service (deluq-engine.service).
ROOT=${PROBE_ROOT:-}
CORES=${PROBE_CORES:-0-2}
OWN=${PROBE_OWN_CORE:-3}
EVERY=${PROBE_EVERY:-1}
STOP_US=${PROBE_STOP_US:-1500}
UNIT=${PROBE_UNIT:-deluq-engine.service}
TRACING=$ROOT/sys/kernel/tracing

change=0
args=""
for a in "$@"; do
	if [ "$a" = --change ]; then change=1; else args="$args $a"; fi
done
# shellcheck disable=SC2086
set -- $args
cmd=${1:-}

folder() {
	OUT=${1:-$ROOT/run/deluq-stall-probe/$(date -u +%Y%m%d-%H%M%S)}
	mkdir -p "$OUT" || exit 1
}
engine_pids() { cat "$ROOT/sys/fs/cgroup/system.slice/$UNIT/cgroup.procs" 2> /dev/null; }
# The threads worth a line a second, as "tid comm kind": the engine's all, every real-time thread of the board (the
# kernel's threaded interrupts are FIFO 50, above the firmware's thread), and the kernel's packet, softirq and RCU threads.
threads() {
	for p in $(engine_pids); do
		for t in "$ROOT/proc/$p"/task/[0-9]*; do
			[ -r "$t/stat" ] && echo "${t##*/} $(tr ' ' '_' < "$t/comm") engine"
		done
	done
	for t in "$ROOT"/proc/[0-9]*; do
		[ -r "$t/stat" ] || continue
		name=$(tr ' ' '_' < "$t/comm" 2> /dev/null) || continue
		prio=$(sed 's/^.*) //' "$t/stat" 2> /dev/null | cut -d' ' -f38)
		case "$name" in
		napi/* | ksoftirqd/* | rcu_* | rcuc/* | rcub/* | kswapd* | kcompactd* | jbd2/* | mmc* | kworker/*H*) echo "${t##*/} $name kernel" ;;
		*) [ "${prio:-0}" -gt 0 ] 2> /dev/null && echo "${t##*/} $name realtime" ;;
		esac
	done
}

snapshot() {
	{
		echo "## when"; date -u +%Y-%m-%dT%H:%M:%SZ
		echo "## kernel"; cat "$ROOT/proc/version" "$ROOT/proc/cmdline" 2> /dev/null
		echo "## kernel options that matter"
		{ zcat "$ROOT/proc/config.gz" 2> /dev/null || cat "$ROOT/boot/config-$(uname -r)" 2> /dev/null; } |
			grep -E '^(# )?CONFIG_(PREEMPT[A-Z_]*|HZ|HZ_[0-9]+|NO_HZ[A-Z_]*|RCU_[A-Z_]*|IRQ_FORCED_THREADING|[A-Z_]*TRACER|HIST_TRIGGERS|SCHED_INFO|SCHEDSTATS|TRANSPARENT_HUGEPAGE[A-Z_]*|COMPACTION|ZRAM|SWAP|CPU_IDLE|ARM_PSCI_CPUIDLE|QCOM_[A-Z_]*BWMON|RT_GROUP_SCHED|DEBUG_PREEMPT|LOCKDEP|PROVE_LOCKING|KASAN|DEBUG_[A-Z_]*)[= ]' ||
			echo "(no /proc/config.gz and no /boot/config)"
		echo "## tracers"; cat "$TRACING/available_tracers" 2> /dev/null || echo "(no tracefs: mount -t tracefs nodev /sys/kernel/tracing)"
		echo "## real-time limits"
		for f in sched_rt_runtime_us sched_rt_period_us timer_migration; do
			echo "$f $(cat "$ROOT/proc/sys/kernel/$f" 2> /dev/null)"
		done
		echo "## memory settings"
		for f in swappiness dirty_ratio dirty_background_ratio dirty_expire_centisecs dirty_writeback_centisecs compaction_proactiveness stat_interval; do
			echo "$f $(cat "$ROOT/proc/sys/vm/$f" 2> /dev/null)"
		done
		for f in enabled defrag; do
			echo "transparent_hugepage/$f $(cat "$ROOT/sys/kernel/mm/transparent_hugepage/$f" 2> /dev/null)"
		done
		cat "$ROOT/proc/swaps" 2> /dev/null
		grep -E '^(MemTotal|MemAvailable|Dirty|Writeback|SwapTotal|SwapFree|Mlocked|Unevictable):' "$ROOT/proc/meminfo" 2> /dev/null
		echo "## clock source and idle"
		cat "$ROOT/sys/devices/system/clocksource/clocksource0/current_clocksource" 2> /dev/null
		echo "cpuidle driver: $(cat "$ROOT/sys/devices/system/cpu/cpuidle/current_driver" 2> /dev/null || echo none)"
		for p in "$ROOT"/sys/devices/system/cpu/cpufreq/policy*; do
			[ -d "$p" ] && echo "${p##*/} $(cat "$p/scaling_governor") $(cat "$p/scaling_cur_freq" 2> /dev/null)"
		done
		echo "## interrupts: number, cores allowed, name"
		for i in "$ROOT"/proc/irq/[0-9]*; do
			echo "${i##*/} $(cat "$i/smp_affinity_list" 2> /dev/null) $(ls "$i" | grep -vE '^(affinity_hint|effective_affinity|effective_affinity_list|node|smp_affinity|smp_affinity_list|spurious)$' | tr '\n' ' ')"
		done
		echo "## the engine's memory"
		for p in $(engine_pids); do
			echo "pid $p $(cat "$ROOT/proc/$p/comm" 2> /dev/null)"
			grep -E '^(VmRSS|VmLck|VmSwap|VmData|RssFile|RssAnon|Threads|Cpus_allowed_list):' "$ROOT/proc/$p/status" 2> /dev/null
			grep -E '^(Rss|Locked|Swap|Pss_File|Pss_Anon):' "$ROOT/proc/$p/smaps_rollup" 2> /dev/null
			grep -E 'Max (locked memory|realtime priority|realtime timeout)' "$ROOT/proc/$p/limits" 2> /dev/null
		done
		echo "## threads watched: tid, name, kind, real-time priority, cores allowed"
		threads | while read -r tid name kind; do
			echo "$tid $name $kind $(sed 's/^.*) //' "$ROOT/proc/$tid/stat" 2> /dev/null | cut -d' ' -f38) $(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$ROOT/proc/$tid/status" 2> /dev/null)"
		done
		echo "## Wi-Fi: scans asked for and the link (a scan every 300 s is a suspect)"
		cat "$ROOT/proc/net/wireless" 2> /dev/null
		grep -rhs -E 'bgscan|autoscan|scan_interval' "$ROOT/etc/wpa_supplicant" "$ROOT/etc/NetworkManager" 2> /dev/null
		[ -n "$ROOT" ] || journalctl -b --no-pager -o short-precise -n 40 -u wpa_supplicant -u NetworkManager 2> /dev/null | grep -iE 'scan|roam|bgscan|CTRL-EVENT' | tail -20
		echo "## what the kernel said of its own lateness"
		{ dmesg 2> /dev/null || cat "$ROOT/var/log/dmesg" 2> /dev/null; } |
			grep -iE 'hrtimer: interrupt took|RT throttling|rcu.*(stall|detected)|soft lockup|clocksource.*unstable|xhci.*(error|died)|retire_capture|delay: estimated' | tail -20
	} > "$OUT/snapshot.txt" 2>&1
	echo "snapshot: $OUT/snapshot.txt"
}

# One sample: rows of "second kind key values..." (see report for the kinds).
sample() {
	now=$1
	for row in $WATCHED; do
		tid=${row%%:*}
		[ -r "$ROOT/proc/$tid/stat" ] || continue
		echo "$now thr $row $(sed 's/^.*) //' "$ROOT/proc/$tid/stat" | cut -d' ' -f8,10,37) $(cut -d' ' -f1,2 "$ROOT/proc/$tid/schedstat" 2> /dev/null)"
	done
	awk -v t="$now" 'NR > 1 && NF > 1 { sub(":", "", $1); printf "%s softirq %s", t, $1; for (i = 2; i <= NF; i++) printf " %s", $i; print "" }' "$ROOT/proc/softirqs" 2> /dev/null
	awk -v t="$now" 'NR == 1 { n = NF; next } $2 ~ /^[0-9]+$/ { k = $1; sub(":", "", k); name = $NF; printf "%s irq %s:%s", t, k, name; for (i = 2; i <= n + 1; i++) printf " %s", $i; print "" }' "$ROOT/proc/interrupts" 2> /dev/null
	awk -v t="$now" '$1 ~ /^(pgmajfault|pgpgout|pgpgin|nr_dirty|nr_writeback|allocstall_normal|allocstall_movable|compact_stall|pgscan_kswapd|pgscan_direct|pswpin|pswpout|thp_fault_alloc|thp_collapse_alloc|nr_tlb_remote_flush|nr_tlb_remote_flush_received)$/ { print t, "vm", $1, $2 }' "$ROOT/proc/vmstat" 2> /dev/null
	awk -v t="$now" '$1 ~ /^cpu[0-9]/ { print t, "cpu", $1, $7, $8 }' "$ROOT/proc/stat" 2> /dev/null
	awk -v t="$now" 'NR > 2 { sub(":", " "); print t, "net", $1, $3 + $11 }' "$ROOT/proc/net/dev" 2> /dev/null
}
watch() {
	seconds=$1
	WATCHED=$(threads | awk '{ print $1 ":" $2 ":" $3 }')
	[ -n "$WATCHED" ] || echo "watch: no thread of $UNIT found; the kernel's threads only" >&2
	taskset -pc "$OWN" $$ > /dev/null 2>&1
	renice 19 $$ > /dev/null 2>&1
	n=0
	: > "$OUT/samples.txt"
	while [ "$n" -le "$seconds" ]; do
		sample "$n" >> "$OUT/samples.txt"
		n=$((n + EVERY))
		if [ -n "${PROBE_BETWEEN:-}" ]; then $PROBE_BETWEEN "$n"; else sleep "$EVERY"; fi
	done
	echo "watch: $OUT/samples.txt ($seconds s)"
}

# timerlat: every setting it touches is read first and put back by restore, which the trap also runs.
SAVED=""
keep() { [ -e "$TRACING/$1" ] && SAVED="$SAVED $1=$(cat "$TRACING/$1" | tr ' ' ',')"; }
put() { echo "$2" > "$TRACING/$1" 2> /dev/null || echo "timerlat: couldn't set $1 to $2" >&2; }
restore() {
	put tracing_on 0
	# The tracer first: the kernel refuses some of the settings while timerlat runs.
	for s in $SAVED; do [ "${s%%=*}" = current_tracer ] && put current_tracer "${s#*=}"; done
	for s in $SAVED; do
		[ "${s%%=*}" = current_tracer ] || [ "${s%%=*}" = tracing_on ] || put "${s%%=*}" "$(echo "${s#*=}" | tr ',' ' ')"
	done
	for s in $SAVED; do [ "${s%%=*}" = tracing_on ] && put tracing_on "${s#*=}"; done
	SAVED=""
	echo "timerlat: the tracer's settings are as they were"
}
timerlat() {
	seconds=$1
	if [ "$change" != 1 ]; then
		echo "timerlat changes the kernel's tracer for its run (and puts it back): say --change" >&2
		return 2
	fi
	if ! grep -qw timerlat "$TRACING/available_tracers" 2> /dev/null; then
		echo "timerlat: this kernel has no timerlat tracer (see snapshot.txt); nothing changed" | tee "$OUT/timerlat.txt" >&2
		return 3
	fi
	for f in tracing_on current_tracer osnoise/cpus osnoise/stop_tracing_total_us osnoise/print_stack osnoise/timerlat_period_us events/osnoise/enable; do keep "$f"; done
	trap 'restore; exit 130' INT TERM HUP
	put tracing_on 0
	put osnoise/cpus "$CORES"
	put current_tracer timerlat
	put osnoise/timerlat_period_us 1000
	put osnoise/stop_tracing_total_us "$STOP_US"
	put osnoise/print_stack "$STOP_US"
	put events/osnoise/enable 1
	put tracing_on 1
	n=0
	while [ "$n" -lt "$seconds" ] && [ "$(cat "$TRACING/tracing_on" 2> /dev/null)" = 1 ]; do
		n=$((n + 1))
		if [ -n "${PROBE_BETWEEN:-}" ]; then $PROBE_BETWEEN "$n"; else sleep 1; fi
	done
	{
		if [ "$n" -lt "$seconds" ]; then
			echo "STOPPED after $n s: a wake over $STOP_US us late. The last lines say what ran on that core meanwhile."
		else
			echo "RAN $seconds s: no wake over $STOP_US us late on cores $CORES."
		fi
		echo "longest seen: $(cat "$TRACING/tracing_max_latency" 2> /dev/null) us"
		tail -n 400 "$TRACING/trace" 2> /dev/null
	} > "$OUT/timerlat.txt"
	restore
	trap - INT TERM HUP
	head -2 "$OUT/timerlat.txt"
}

# report: per cause, what the samples show. Counters only rise, so every figure is last minus first, and "worst second"
# is the largest rise between two samples.
report() {
	[ -r "$1/samples.txt" ] || { echo "report: no $1/samples.txt" >&2; return 1; }
	awk -v cores="$CORES" '
	function engine_core(i) { return i >= lo && i <= hi }
	BEGIN { split(cores, c, "-"); lo = c[1]; hi = (c[2] == "" ? c[1] : c[2]) }
	{ t = $1; kind = $2; key = $3 }
	kind == "thr" {
		split(key, id, ":"); name[key] = id[2] "(" id[1] ")"; what[key] = id[3]
		if (key in major) {
			if ($5 > major[key]) { majors[key] += $5 - major[key]; if (majorAt[key] == "") majorAt[key] = t }
			w = ($8 - waited[key]) / 1000; if (w > worstWait[key]) { worstWait[key] = w; worstWaitAt[key] = t }
			r = ($7 - ran[key]) / 1000; if (r > worstRun[key]) { worstRun[key] = r; worstRunAt[key] = t }
			minors[key] += $4 - minor[key]
		}
		minor[key] = $4; major[key] = $5; ran[key] = $7; waited[key] = $8; seen[key] = 1
	}
	kind == "softirq" || kind == "irq" {
		for (i = 4; i <= NF; i++) {
			k = kind SUBSEP key SUBSEP (i - 4)
			if (k in last && engine_core(i - 4)) onEngine[kind, key] += $i - last[k]
			last[k] = $i
		}
	}
	kind == "net" {
		if (key in packets) { n = $4 - packets[key]; if (n > busiest[key]) { busiest[key] = n; busiestAt[key] = t } }
		packets[key] = $4
	}
	kind == "vm" { if (!(key in vmFirst)) vmFirst[key] = $4; vmLast[key] = $4; if ($4 > vmMax[key]) vmMax[key] = $4 }
	END {
		print "== Page faults on the engine (memory not locked, or first touched in the audio routine)"
		any = 0
		for (k in seen) if (what[k] == "engine" && (majors[k] > 0 || minors[k] > 0)) {
			printf "  %s: %d from storage%s, %d others\n", name[k], majors[k], (majors[k] ? " (first at " majorAt[k] " s)" : ""), minors[k]
			if (majors[k] > 0) any = 1
		}
		print (any ? "  VERDICT faults-from-storage: YES. Lock the memory (DELUQ_LOCK_MEMORY) and run again." : "  VERDICT faults-from-storage: no.")
		print "== Waiting for a core while ready (a thread or a stretch of kernel work that the engine could not interrupt)"
		for (k in seen) if (what[k] == "engine" && worstWait[k] > 0)
			printf "  %s: worst second %d us of waiting, at %s s\n", name[k], worstWait[k], worstWaitAt[k]
		print "== CPU time of the threads that outrank or lock out the engine, worst second"
		for (k in seen) if (what[k] != "engine" && worstRun[k] >= 1000)
			printf "  %s %s: %d us at %s s\n", what[k], name[k], worstRun[k], worstRunAt[k]
		print "== Softirqs taken on the engine'"'"'s cores " cores " (each runs with the engine locked out of that core)"
		any = 0
		for (k in onEngine) { split(k, p, SUBSEP); if (p[1] == "softirq" && onEngine[k] > 0) { printf "  %s %d\n", p[2], onEngine[k]; if (p[2] ~ /^NET_/) any += onEngine[k] } }
		print (any ? "  VERDICT network-softirqs-on-engine-cores: YES, " any "." : "  VERDICT network-softirqs-on-engine-cores: no.")
		print "== Interrupts taken on the engine'"'"'s cores"
		for (k in onEngine) { split(k, p, SUBSEP); if (p[1] == "irq" && onEngine[k] > 0) printf "  %s %d\n", p[2], onEngine[k] }
		print "== Packets, busiest second of each interface (compare its second with the worst seconds of waiting above)"
		for (k in busiest) if (busiest[k] > 0) printf "  %s: %d at %s s\n", k, busiest[k], busiestAt[k]
		print "== Storage and memory pressure"
		for (k in vmLast) printf "  %s: +%d (highest %d)\n", k, vmLast[k] - vmFirst[k], vmMax[k]
		pressure = (vmLast["allocstall_normal"] - vmFirst["allocstall_normal"]) + (vmLast["allocstall_movable"] - vmFirst["allocstall_movable"]) + (vmLast["compact_stall"] - vmFirst["compact_stall"]) + (vmLast["pswpout"] - vmFirst["pswpout"])
		print (pressure > 0 ? "  VERDICT memory-pressure: YES." : "  VERDICT memory-pressure: no.")
	}' "$1/samples.txt"
	[ -r "$1/timerlat.txt" ] && { echo "== timerlat"; head -2 "$1/timerlat.txt"; }
	return 0
}

case "$cmd" in
snapshot) folder "${2:-}"; snapshot ;;
watch) folder "${3:-}"; watch "${2:?seconds}" ;;
timerlat) folder "${3:-}"; timerlat "${2:?seconds}" ;;
report) report "${2:?folder}" ;;
all)
	folder "${2:-}"
	snapshot
	watch 330
	[ "$change" = 1 ] && timerlat 330
	report "$OUT" | tee "$OUT/report.txt"
	echo "copy $OUT off the board in one piece (tar to stdout over ssh), not while the next test runs"
	;;
*)
	sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//' >&2
	exit 2
	;;
esac
