#!/bin/sh
# Checks stall-probe.sh on a PC: PROBE_ROOT stands in for /, with a made-up engine of two threads, one interrupt, the
# softirq table and a tracefs. watch reads only; report names page faults from storage and network softirqs on the
# engine's cores when the counters say so and not otherwise; timerlat refuses without --change, and with it leaves every
# tracer setting as it found it, also when a late wake stops the trace.
cd "$(dirname "$0")" || exit 1
SELF=./$(basename "$0")
failed=0
T=$(mktemp -d) && [ -d "$T" ] || exit 1
trap 'rm -rf "$T"' EXIT
check() { if [ -z "$2" ]; then echo "PASS $1"; else echo "FAIL $1: ${2#; }"; failed=1; fi; }
probe() { PROBE_ROOT=$T/root PROBE_BETWEEN="sh $T/between.sh" sh ./stall-probe.sh "$@" > "$T/out.txt" 2>&1; }
R=$T/root
# thread <tid> <name> <rtprio> <major faults> <ns run> <ns waited>: /proc/<tid> as the kernel writes it.
thread() {
	mkdir -p "$R/proc/$1" "$R/proc/100/task"
	echo "$2" > "$R/proc/$1/comm"
	echo "$1 ($2) S 1 1 1 0 -1 4194560 500 0 $4 0 10 10 0 0 -41 0 2 0 100 1000 100 1 1 1 1 1 1 0 0 0 0 0 0 0 17 1 $3 1 0 0 0" > "$R/proc/$1/stat"
	echo "$5 $6 77" > "$R/proc/$1/schedstat"
	echo "Cpus_allowed_list:	0-2" > "$R/proc/$1/status"
}
world() { # world <major faults of the firmware thread> <NET_RX on core 1> <ns waited>
	thread 100 deluq 0 0 1000 1000
	thread 101 "deluq fw" 40 "$1" 5000000 "$3"
	thread 60 "irq/55-mmc0" 50 0 1000 0
	for t in 100 101; do mkdir -p "$R/proc/100/task/$t"; cp "$R/proc/$t/comm" "$R/proc/$t/stat" "$R/proc/$t/schedstat" "$R/proc/$t/status" "$R/proc/100/task/$t/"; done
	printf '                    CPU0       CPU1       CPU2       CPU3\n      NET_RX:          5 %10s          0        900\n       TIMER:        100        100        100        100\n' "$2" > "$R/proc/softirqs"
	printf '           CPU0       CPU1       CPU2       CPU3\n 55:        %s          0          0          0     GICv3 115 Level     xhci-hcd:usb1\n' "$((100 + $2))" > "$R/proc/interrupts"
	printf 'pgmajfault %s\nnr_dirty 3\ncompact_stall 0\n' "$1" > "$R/proc/vmstat"
	printf 'cpu0 1 2 3 4 5 6 7\n' > "$R/proc/stat"
	mkdir -p "$R/proc/net"
	printf 'Inter-|   Receive                                                |  Transmit\n face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n wlan0: 1000 %s 0 0 0 0 0 0 1000 10 0 0 0 0 0 0\n' "$2" > "$R/proc/net/dev"
}
mkdir -p "$R/sys/fs/cgroup/system.slice/deluq-engine.service" "$R/sys/kernel/tracing/osnoise" "$R/sys/kernel/tracing/events/osnoise" "$R/run"
echo 100 > "$R/sys/fs/cgroup/system.slice/deluq-engine.service/cgroup.procs"
TR=$R/sys/kernel/tracing
tracefs() {
	echo "$1" > "$TR/available_tracers"; echo nop > "$TR/current_tracer"; echo 1 > "$TR/tracing_on"
	echo 0-3 > "$TR/osnoise/cpus"; echo 0 > "$TR/osnoise/stop_tracing_total_us"; echo 0 > "$TR/osnoise/print_stack"
	echo 1000 > "$TR/osnoise/timerlat_period_us"; echo 0 > "$TR/events/osnoise/enable"; echo "irq_noise: napi 2300" > "$TR/trace"
}
state() { cat "$TR/current_tracer" "$TR/tracing_on" "$TR/osnoise/cpus" "$TR/osnoise/stop_tracing_total_us" "$TR/osnoise/print_stack" "$TR/osnoise/timerlat_period_us" "$TR/events/osnoise/enable" | tr '\n' ' '; }

# A quiet board: nothing rises between the samples.
world 0 7 2000; echo ':' > "$T/between.sh"; tracefs "timerlat nop"
before=$(find "$R" -type f | sort | xargs cat | cksum)
bad=""
probe watch 2 "$T/quiet" || bad="$bad; watch failed ($(tail -1 "$T/out.txt"))"
probe snapshot "$T/quiet" || bad="$bad; snapshot failed"
[ "$(find "$R" -type f | sort | xargs cat | cksum)" = "$before" ] || bad="$bad; watch or snapshot changed something under the root"
probe report "$T/quiet" || bad="$bad; report failed"
grep -q "VERDICT faults-from-storage: no" "$T/out.txt" || bad="$bad; a quiet board has faults from storage"
grep -q "VERDICT network-softirqs-on-engine-cores: no" "$T/out.txt" || bad="$bad; a quiet board has network softirqs"
grep -q "irq/55-mmc0 realtime 50 0-2" "$T/quiet/snapshot.txt" || bad="$bad; the snapshot doesn't list the real-time interrupt thread"
check quiet-board-reads-only-and-finds-nothing "$bad"

# The firmware's thread takes 3 faults from storage, waits 2.5 ms, and 40 packets arrive on core 1, after the first sample.
world 0 7 2000
cat > "$T/between.sh" <<EOT
$(sed -n '/^thread() {/,/^}/p;/^world() {/,/^}/p' "$SELF")
R=$R
[ "\$1" = 1 ] && world 3 47 2502000
:
EOT
bad=""
probe watch 2 "$T/loud" || bad="$bad; watch failed ($(tail -1 "$T/out.txt"))"
probe report "$T/loud" || bad="$bad; report failed"
grep -q "deluq_fw(101): 3 from storage (first at 1 s)" "$T/out.txt" || bad="$bad; the 3 faults aren't named: $(grep storage "$T/out.txt" | tr '\n' ' ')"
grep -q "VERDICT faults-from-storage: YES" "$T/out.txt" || bad="$bad; no verdict on faults"
grep -q "deluq_fw(101): worst second 2500 us of waiting, at 1 s" "$T/out.txt" || bad="$bad; the 2.5 ms wait isn't found: $(grep waiting "$T/out.txt" | tr '\n' ' ')"
grep -q "VERDICT network-softirqs-on-engine-cores: YES, 40" "$T/out.txt" || bad="$bad; the 40 packets on core 1 aren't found: $(grep NET "$T/out.txt" | tr '\n' ' ')"
grep -q "wlan0: 40 at 1 s" "$T/out.txt" || bad="$bad; the busiest second of wlan0 isn't found: $(grep wlan0 "$T/out.txt")"
grep -q "55:xhci-hcd:usb1 40" "$T/out.txt" || bad="$bad; the interrupt's 40 on core 0 aren't found"
check faults-waits-and-packets-on-engine-cores-are-named "$bad"

# timerlat: not without --change; with it, a trace that the kernel stops, and every setting back.
echo ':' > "$T/between.sh"; tracefs "timerlat nop"; was=$(state)
bad=""
probe timerlat 3 "$T/lat"; [ $? = 2 ] || bad="$bad; ran without --change"
[ "$(state)" = "$was" ] || bad="$bad; changed the tracer without --change"
echo "echo 0 > $TR/tracing_on" > "$T/between.sh" # the kernel stops the trace at the first late wake
probe timerlat 30 "$T/lat" --change || bad="$bad; failed with --change ($(tail -1 "$T/out.txt"))"
[ "$(state)" = "$was" ] || bad="$bad; settings not put back: $(state), were $was"
grep -q "^STOPPED after 1 s" "$T/lat/timerlat.txt" || bad="$bad; the stop isn't said: $(head -1 "$T/lat/timerlat.txt")"
grep -q "napi 2300" "$T/lat/timerlat.txt" || bad="$bad; the trace isn't kept"
tracefs "nop"; was=$(state)
probe timerlat 3 "$T/lat" --change; [ $? = 3 ] || bad="$bad; no word that the kernel lacks timerlat"
[ "$(state)" = "$was" ] || bad="$bad; changed a tracer that has no timerlat"
check timerlat-needs-change-and-restores "$bad"
exit $failed
