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
# Cost while it runs. Every command but report first puts itself on PROBE_OWN_CORE (3, the Wi-Fi's core, where the
# engine never is) at nice 19, the snapshot too, which reads the memory map and the journal. snapshot: one read of the
# engine's memory map, which holds the map's lock for a few milliseconds against a thread of the engine that maps or
# unmaps memory then (not against the audio routine, which doesn't). watch: one awk a second, and no other process but
# the sleep, that reads some 2 small files a thread and 6 tables; each row starts with the kernel's own clock
# (/proc/uptime), so a slow sample moves no time. Timed on a PC (x86, gawk, 115 threads watched, 100 samples
# without the sleep, the start included): under 40 ms a sample, against 570 ms for the sed and cut a thread that it
# replaced. A PC's time says nothing of the board's: there it is not measured; the first rows' times will show it.
# timerlat: one kernel thread on each of the engine's cores, above every thread of the engine, that wakes every
# millisecond for a few microseconds: under 1 % of a core, but it can itself cost a late period, so it is a switch.
# Everything is written to memory (/run), never to the eMMC, whose writes are one of the suspects.
#
# What the watch can't say. Its rows are sums over a second: one wait of 2500 us and fifty of 50 us read the same. The
# report ties its seconds by the wall clock to the engine's own late-moment lines (late.txt, the journal's), but only
# timerlat times a single wake. Without --change the causes 1 (lock-out by softirqs or kernel threads), 2 (a 305 s job)
# and 6 (below the kernel) stay undecided, and causes 3 (our pipes to journald) and 4 (the shared L2) aren't covered by
# this probe at all.
#
# After a kill -9 of a timerlat run nothing puts the tracer back (the trap can't run). By hand, as root:
#   cd /sys/kernel/tracing; echo 0 > tracing_on; echo nop > current_tracer; echo 0 > osnoise/stop_tracing_total_us
#   echo 0 > osnoise/print_stack; echo 0 > events/osnoise/enable; echo 1 > tracing_on
# and osnoise/cpus as it was: every value the run found is in <folder>/timerlat-before.txt, written before the first
# change. A reboot clears it all as well.
#
# Env: PROBE_ROOT stands in for / (stall-probe-test.sh); PROBE_CORES the engine's cores (0-2); PROBE_OWN_CORE (3);
# PROBE_EVERY seconds between samples (1); PROBE_BETWEEN a command to run in place of the sleep (the test's);
# PROBE_STOP_US (1500); PROBE_UNIT the engine's service (deluq-engine.service); PROBE_SUSPECTS the services sampled as
# first suspects; PROBE_WAIT_US the wait in one second that counts as a stall (1000); PROBE_TASKSET stands in for taskset.
ROOT=${PROBE_ROOT:-}
CORES=${PROBE_CORES:-0-2}
OWN=${PROBE_OWN_CORE:-3}
EVERY=${PROBE_EVERY:-1}
STOP_US=${PROBE_STOP_US:-1500}
UNIT=${PROBE_UNIT:-deluq-engine.service}
SUSPECTS=${PROBE_SUSPECTS:-tailscaled.service ssh.service systemd-journald.service wpa_supplicant.service}
WAIT_US=${PROBE_WAIT_US:-1000}
TRACING=$ROOT/sys/kernel/tracing
# On the Wi-Fi's core at nice 19, before anything is read.
pin() {
	${PROBE_TASKSET:-taskset} -pc "$OWN" $$ > /dev/null 2>&1
	renice 19 $$ > /dev/null 2>&1
}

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
# The threads worth a line a second, as "tid comm kind": the engine's all, every thread of the first suspects
# (tailscaled, sshd, journald, wpa_supplicant), every real-time thread of the board (the kernel's threaded interrupts
# are FIFO 50, above the firmware's thread), and the kernel's packet, softirq and RCU threads. Run once, before the watch.
threads() {
	for p in $(engine_pids); do
		for t in "$ROOT/proc/$p"/task/[0-9]*; do
			[ -r "$t/stat" ] && echo "${t##*/} $(tr ' ' '_' < "$t/comm") engine"
		done
	done
	for u in $SUSPECTS; do
		for p in $(cat "$ROOT/sys/fs/cgroup/system.slice/$u/cgroup.procs" 2> /dev/null); do
			for t in "$ROOT/proc/$p"/task/[0-9]*; do
				[ -r "$t/stat" ] && echo "${t##*/} $(tr ' ' '_' < "$t/comm") suspect"
			done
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

# One sample, by one awk and nothing else: rows of "time kind key values...", time being the kernel's /proc/uptime
# (the count of samples where there is none). thr rows: minor faults, major faults, the core it last ran on, ns run,
# ns waited for a core, real-time priority.
sample() {
	awk -v n="$1" -v root="$ROOT" -v watched="$WATCHED" 'BEGIN {
		t = n; f = root "/proc/uptime"
		if ((getline line < f) > 0) { split(line, u, " "); t = u[1] }
		close(f)
		m = split(watched, w, " ")
		for (i = 1; i <= m; i++) {
			split(w[i], id, ":"); f = root "/proc/" id[1] "/stat"
			if ((getline line < f) <= 0) { close(f); continue }
			close(f); sub(/^.*\) /, "", line); split(line, s, " ")
			run = 0; wait = 0; f = root "/proc/" id[1] "/schedstat"
			if ((getline line < f) > 0) { split(line, q, " "); run = q[1]; wait = q[2] }
			close(f)
			print t, "thr", w[i], s[8], s[10], s[37], run, wait, s[38]
		}
		f = root "/proc/softirqs"; r = 0
		while ((getline line < f) > 0) {
			c = split(line, s, " ")
			if (++r > 1 && c > 1) { sub(":", "", s[1]); printf "%s softirq %s", t, s[1]; for (i = 2; i <= c; i++) printf " %s", s[i]; print "" }
		}
		close(f); f = root "/proc/interrupts"; r = 0
		while ((getline line < f) > 0) {
			c = split(line, s, " ")
			if (++r == 1) { cores = c; continue }
			if (s[2] !~ /^[0-9]+$/) continue
			sub(":", "", s[1]); printf "%s irq %s:%s", t, s[1], s[c]; for (i = 2; i <= cores + 1; i++) printf " %s", s[i]; print ""
		}
		close(f); f = root "/proc/vmstat"
		while ((getline line < f) > 0) {
			split(line, s, " ")
			if (s[1] ~ /^(pgmajfault|pgpgout|pgpgin|nr_dirty|nr_writeback|allocstall_normal|allocstall_movable|compact_stall|pgscan_kswapd|pgscan_direct|pswpin|pswpout|thp_fault_alloc|thp_collapse_alloc|nr_tlb_remote_flush|nr_tlb_remote_flush_received)$/) print t, "vm", s[1], s[2]
		}
		close(f); f = root "/proc/stat"
		while ((getline line < f) > 0) { split(line, s, " "); if (s[1] ~ /^cpu[0-9]/) print t, "cpu", s[1], s[7], s[8] }
		close(f); f = root "/proc/net/dev"; r = 0
		while ((getline line < f) > 0) {
			if (++r <= 2) continue
			sub(":", " ", line); split(line, s, " "); print t, "net", s[1], s[3] + s[11]
		}
		close(f)
	}'
}
watch() {
	seconds=$1
	WATCHED=$(threads | awk '{ print $1 ":" $2 ":" $3 }' | tr '\n' ' ')
	[ -n "$WATCHED" ] || echo "watch: no thread of $UNIT found; the kernel's threads only" >&2
	n=0
	# The wall clock once, beside the kernel's: every row's time is laid against the journal's by this pair.
	echo "0 wall $(date -u +%s) $(cut -d' ' -f1 "$ROOT/proc/uptime" 2> /dev/null || echo 0)" > "$OUT/samples.txt"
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
	for v in $SAVED; do echo "$v"; done > "$OUT/timerlat-before.txt"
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
# is the largest rise between two samples. A second is a sum: see the header for what that can't say.
report() {
	[ -r "$1/samples.txt" ] || { echo "report: no $1/samples.txt" >&2; return 1; }
	awk -v cores="$CORES" -v stall="$WAIT_US" -v late="$1/late.txt" -v lat="$([ -r "$1/timerlat.txt" ] && echo 1)" '
	function engine_core(i) { return i >= lo && i <= hi }
	function wall(ts) { return wall0 + ts - up0 }
	function clock(ts,   e) { if (wall0 == 0) return ""; e = int(wall(ts)) % 86400; return sprintf(" (%02d:%02d:%02d UTC)", e / 3600, e % 3600 / 60, e % 60) }
	# near: the rise in the samples whose stretch of time comes within 1 s of the stretch that ends at ts: its own and,
	# at a sample a second, the one before and the one after.
	function near(ts,   i, j, from, sum) {
		j = idx[ts]; from = (j > 1 ? T[j - 1] : ts) - 1; sum = 0
		for (i = 1; i <= nT; i++) if (T[i] > from && (i > 1 ? T[i - 1] : T[i]) < ts + 1) sum += netAt[T[i]]
		return sum
	}
	BEGIN { split(cores, c, "-"); lo = c[1]; hi = (c[2] == "" ? c[1] : c[2]) }
	{ t = $1; kind = $2; key = $3 }
	kind == "wall" { wall0 = $3; up0 = $4; next }
	t != lastT { T[++nT] = t; idx[t] = nT; lastT = t }
	kind == "thr" {
		split(key, id, ":"); name[key] = id[2] "(" id[1] ")"; what[key] = id[3]; if ($9 > 0) rt[key] = 1
		if (key in major) {
			if ($5 > major[key]) { majors[key] += $5 - major[key]; if (majorAt[key] == "") majorAt[key] = t }
			w = ($8 - waited[key]) / 1000; if (w > worstWait[key]) { worstWait[key] = w; worstWaitAt[key] = t }
			r = ($7 - ran[key]) / 1000; if (r > worstRun[key]) { worstRun[key] = r; worstRunAt[key] = t; worstRunOn[key] = $6 }
			minors[key] += $4 - minor[key]
			waitAt[key, t] = w; runAt[key, t] = r; coreAt[key, t] = $6
		}
		minor[key] = $4; major[key] = $5; ran[key] = $7; waited[key] = $8; seen[key] = 1
	}
	kind == "softirq" || kind == "irq" {
		for (i = 4; i <= NF; i++) {
			k = kind SUBSEP key SUBSEP (i - 4)
			if (k in last && engine_core(i - 4)) {
				onEngine[kind, key] += $i - last[k]
				if (kind == "softirq" && key ~ /^NET_/) { netAt[t] += $i - last[k]; netAll += $i - last[k] }
			}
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
		worst = ""; rts = 0
		for (k in seen) if (what[k] == "engine") {
			if (rt[k]) { rts++; if (worst == "" || worstWait[k] > worstWait[worst]) worst = k }
			if (worstWait[k] > 0) printf "  %s%s: worst second %d us of waiting, at %s s%s\n", name[k], (rt[k] ? " real-time" : ""), worstWait[k], worstWaitAt[k], clock(worstWaitAt[k])
		}
		print "  A second is a sum: one wait of 2500 us and fifty of 50 us read the same here. Only timerlat times one wake."
		print "== CPU time of the threads that outrank or lock out the engine, worst second, and the core each was last on"
		for (k in seen) if (what[k] != "engine" && worstRun[k] >= 1000)
			printf "  %s %s: %d us at %s s on core %s\n", what[k], name[k], worstRun[k], worstRunAt[k], worstRunOn[k]
		print "== The first suspects (tailscaled, sshd, journald, wpa_supplicant) in the second of the engine'"'"'s worst wait"
		if (worst == "" || worstWait[worst] <= 0) print "  no real-time thread of the engine waited"
		else {
			tw = worstWaitAt[worst]; any = 0
			printf "  %s waited %d us at %s s%s, last on core %s\n", name[worst], worstWait[worst], tw, clock(tw), coreAt[worst, tw]
			for (k in seen) if (what[k] == "suspect" && runAt[k, tw] > 0) { printf "  %s: ran %d us, last on core %s\n", name[k], runAt[k, tw], coreAt[k, tw]; any = 1 }
			if (!any) print "  none of them ran in that second"
		}
		print "== Softirqs taken on the engine'"'"'s cores " cores " (each runs with the engine locked out of that core)"
		for (k in onEngine) { split(k, p, SUBSEP); if (p[1] == "softirq" && onEngine[k] > 0) printf "  %s %d\n", p[2], onEngine[k] }
		most = 0; mostAt = ""
		for (i = 1; i <= nT; i++) if (netAt[T[i]] > most) { most = netAt[T[i]]; mostAt = T[i] }
		printf "  NET_* on the engine'"'"'s cores: %d in all, most in one second %d%s\n", netAll, most, (most ? " at " mostAt " s" clock(mostAt) : "")
		hit = 0; hitKey = ""
		for (k in seen) if (what[k] == "engine" && rt[k] && worstWait[k] >= stall) { n = near(worstWaitAt[k]); if (n > hit) { hit = n; hitKey = k } }
		if (rts == 0) print "  VERDICT network-softirqs-on-engine-cores: undecided, no real-time thread of the engine was sampled."
		else if (hit > 0) printf "  VERDICT network-softirqs-on-engine-cores: YES, %d within 1 s of the worst wait of %s (%d us at %s s).\n", hit, name[hitKey], worstWait[hitKey], worstWaitAt[hitKey]
		else printf "  VERDICT network-softirqs-on-engine-cores: no, none within 1 s of a real-time thread'"'"'s worst wait of %d us or more (%d in all).\n", stall, netAll
		print "== Interrupts taken on the engine'"'"'s cores"
		for (k in onEngine) { split(k, p, SUBSEP); if (p[1] == "irq" && onEngine[k] > 0) printf "  %s %d\n", p[2], onEngine[k] }
		print "== Packets, busiest second of each interface (compare its second with the worst seconds of waiting above)"
		for (k in busiest) if (busiest[k] > 0) printf "  %s: %d at %s s\n", k, busiest[k], busiestAt[k]
		print "== Storage and memory pressure"
		for (k in vmLast) printf "  %s: +%d (highest %d)\n", k, vmLast[k] - vmFirst[k], vmMax[k]
		pressure = (vmLast["allocstall_normal"] - vmFirst["allocstall_normal"]) + (vmLast["allocstall_movable"] - vmFirst["allocstall_movable"]) + (vmLast["compact_stall"] - vmFirst["compact_stall"]) + (vmLast["pswpout"] - vmFirst["pswpout"])
		print (pressure > 0 ? "  VERDICT memory-pressure: YES." : "  VERDICT memory-pressure: no.")
		print "== The engine'"'"'s own late-moment lines (late.txt: the journal with -o short-unix), each against its second of the watch"
		lines = 0
		while ((getline line < late) > 0) {
			split(line, p, " "); e = p[1] + 0; if (e <= 0) continue
			lines++; best = 0
			for (i = 1; i <= nT; i++) if (wall(T[i]) >= e - 0.001 && (best == 0 || T[i] < T[best])) best = i
			if (best == 0 || wall(T[best]) - e > 1.5) { printf "  late at %s: outside the watch\n", p[1]; continue }
			ts = T[best]
			printf "  late at %s: sample at %s s: %s waited %d us, NET_* on the engine'"'"'s cores %d\n", p[1], ts, (worst == "" ? "(no real-time thread)" : name[worst]), (worst == "" ? 0 : waitAt[worst, ts]), netAt[ts]
		}
		if (!lines) print "  none given: lay the wall times above against the journal by hand"
		print "== Not decided here"
		if (!lat) print "  No timerlat (--change): causes 1, 2 and 6 stay undecided; the watch shows what rose in the same second, not what ran during the late wake."
		print "  Causes 3 (our pipes to journald) and 4 (the shared L2) are not covered by this probe."
	}' "$1/samples.txt"
	[ -r "$1/timerlat.txt" ] && { echo "== timerlat"; head -2 "$1/timerlat.txt"; }
	return 0
}

case "$cmd" in
snapshot) pin; folder "${2:-}"; snapshot ;;
watch) pin; folder "${3:-}"; watch "${2:?seconds}" ;;
timerlat) pin; folder "${3:-}"; timerlat "${2:?seconds}" ;;
report) report "${2:?folder}" ;;
all)
	pin
	folder "${2:-}"
	began=$(date -u +%s)
	snapshot
	watch 330
	# The engine's own word on its late moments, with the journal's wall time, for the report to lay against the samples.
	[ -n "$ROOT" ] || journalctl -u "$UNIT" -o short-unix --no-pager --since "@$began" 2> /dev/null | grep -i 'late' > "$OUT/late.txt"
	[ "$change" = 1 ] && timerlat 330
	report "$OUT" | tee "$OUT/report.txt"
	echo "copy $OUT off the board in one piece (tar to stdout over ssh), not while the next test runs"
	;;
*)
	sed -n '2,19p' "$0" | sed 's/^# \{0,1\}//' >&2
	exit 2
	;;
esac
