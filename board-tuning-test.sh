#!/bin/sh
# Checks board-tuning.sh (Dex 1bh1qsw7) in a scratch folder: TUNING_ROOT stands in for /, with a fake cpufreq tree of
# two policies. apply sets every policy's governor to performance and notes what it was; apply again keeps the first
# note; revert puts each noted governor back and drops the notes; revert with nothing noted changes nothing.
# Run on the devvm: ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -v \$PWD:/src -w /src deluge-host sh board-tuning-test.sh"
cd "$(dirname "$0")" || exit 1
failed=0
T=$(mktemp -d) && [ -d "$T" ] || exit 1
trap 'rm -rf "$T"' EXIT
check() { if [ -z "$2" ]; then echo "PASS $1"; else echo "FAIL $1: ${2#; }"; failed=1; fi; }
tune() { TUNING_ROOT=$T sh ./board-tuning.sh "$@" > "$T/out.txt" 2>&1; }
CPUFREQ=$T/sys/devices/system/cpu/cpufreq
gov() { cat "$CPUFREQ/policy$1/scaling_governor"; }
for p in 0 4; do
	mkdir -p "$CPUFREQ/policy$p"
	echo schedutil > "$CPUFREQ/policy$p/scaling_governor"
	echo "ondemand userspace performance schedutil" > "$CPUFREQ/policy$p/scaling_available_governors"
done

bad=""
tune apply || bad="$bad; apply failed ($(tail -1 "$T/out.txt"))"
for p in 0 4; do [ "$(gov $p)" = performance ] || bad="$bad; policy$p is $(gov $p)"; done
check apply-sets-performance "$bad"

# A second apply (the unit started again) keeps schedutil as what to go back to, not performance.
bad=""
tune apply || bad="$bad; second apply failed"
tune revert || bad="$bad; revert failed ($(tail -1 "$T/out.txt"))"
for p in 0 4; do [ "$(gov $p)" = schedutil ] || bad="$bad; policy$p is $(gov $p) after revert"; done
check apply-twice-then-revert-gives-back-schedutil "$bad"

# revert with nothing noted (never applied, or already reverted) leaves the governors alone.
bad=""
echo ondemand > "$CPUFREQ/policy0/scaling_governor"
tune revert || bad="$bad; revert failed"
[ "$(gov 0)" = ondemand ] || bad="$bad; revert changed a governor it hadn't noted"
check revert-without-apply-changes-nothing "$bad"

# A policy without the performance governor: apply says so, leaves it alone, sets the others, and still succeeds, so
# the unit is active and its stop reverts what was set (systemd runs no ExecStop for a oneshot that failed).
bad=""
echo schedutil > "$CPUFREQ/policy0/scaling_governor"
echo "ondemand schedutil" > "$CPUFREQ/policy0/scaling_available_governors"
tune apply || bad="$bad; apply failed for one policy short of performance"
[ "$(gov 0)" = schedutil ] || bad="$bad; policy0 changed to $(gov 0)"
[ "$(gov 4)" = performance ] || bad="$bad; policy4 not set ($(gov 4))"
grep -q 'policy0: no performance governor' "$T/out.txt" || bad="$bad; didn't say why"
tune revert
[ "$(gov 4)" = schedutil ] || bad="$bad; revert left policy4 at $(gov 4)"
check no-performance-governor "$bad"

# status names each policy and its governor.
bad=""
tune status
grep -q 'policy0: schedutil' "$T/out.txt" || bad="$bad; no 'policy0: schedutil' in $(head -3 "$T/out.txt" | tr '\n' ' ')"
check status "$bad"

# The Wi-Fi driver's receive thread (do48d05c). On core 3 with the engine free to go there it is far worse than left alone,
# so it goes there only while every thread of the engine's service is off core 3. The stand-in taskset does it, and notes it;
# as the real one, it fails for a thread that is gone, which one can be by the time it was found and is to be moved.
ENGINE=$T/sys/fs/cgroup/system.slice/deluq-engine.service
thread() { # thread <pid> <name> <parent> <cores>
	mkdir -p "$T/proc/$1"; echo "$2" > "$T/proc/$1/comm"
	printf 'PPid:\t%s\nCpus_allowed_list:\t%s\n' "$3" "$4" > "$T/proc/$1/status"
}
engine() { # engine <mask of its first thread> <mask of its second>; none: not running
	rm -rf "$ENGINE" "$T/proc/50"
	[ -n "$1" ] || return 0
	mkdir -p "$ENGINE" "$T/proc/50/task/50" "$T/proc/50/task/51"; echo 50 > "$ENGINE/cgroup.procs"
	printf 'Cpus_allowed:\t%s\n' "$1" > "$T/proc/50/task/50/status"
	printf 'Cpus_allowed:\t%s\n' "$2" > "$T/proc/50/task/51/status"
}
cat > "$T/taskset" << EOF
#!/bin/sh
[ -f "$T/proc/\$3/status" ] || exit 1
echo "\$*" >> "$T/taskset.log"
sed -i "s/^Cpus_allowed_list:.*/Cpus_allowed_list:\t\$2/" "$T/proc/\$3/status"
EOF
chmod +x "$T/taskset"
export TASKSET="$T/taskset" WIFI_EVERY=0.2
moves() { [ ! -f "$T/taskset.log" ] || tr "\n" "/" < "$T/taskset.log"; : > "$T/taskset.log"; }
moves > /dev/null

bad=""
thread 77 'napi/dummy#-0' 2 0-3
thread 78 'deluq' 1 0-2
thread 80 'napi/mine' 1 0-3 # a program's, not the kernel's
engine 7 7
WIFI_LOOKS=3 tune wifi || bad="$bad; wifi failed"
got=$(moves); [ "$got" = "-pc 3 77/" ] || bad="$bad; taskset got $got"
tune status
grep -q "Wi-Fi's receive thread (77): on core 3$" "$T/out.txt" || bad="$bad; status doesn't name it"
tune wifi-off || bad="$bad; wifi-off failed"
got=$(moves); [ "$got" = "-pc 0-3 77/" ] || bad="$bad; wifi-off: taskset got $got"
check wifi-thread-on-core-3-and-back "$bad"

bad=""
for case in "f f" "7 f" ""; do # the engine free to go on core 3; one thread of it; not running
	engine ${case% *} ${case#* }
	WIFI_LOOKS=2 tune wifi
	got=$(moves); [ -z "$got" ] || bad="$bad; engine '$case': taskset got $got"
	[ "$(grep -c "the engine isn't kept off core 3" "$T/out.txt")" = 1 ] || bad="$bad; engine '$case': not said once"
done
check wifi-thread-stays-unless-the-engine-is-off-its-core "$bad"

# The exporter (EXPORT on the Push) runs on core 3, as a process that the engine started, in the service's group with it: it is
# not the engine, so the thread stays on that core. It starts as a shell. The engine itself is a child too, of the flock that
# starts it: a thread of its on core 3 still counts, and so does any other process there that isn't the exporter.
child() { # child <pid> <name> <parent> <mask of its thread>
	mkdir -p "$T/proc/$1/task/$1"; echo "$2" > "$T/proc/$1/comm"
	printf 'PPid:\t%s\nCpus_allowed:\t%s\n' "$3" "$4" | tee "$T/proc/$1/status" > "$T/proc/$1/task/$1/status"
	echo "$1" >> "$ENGINE/cgroup.procs"
}
bad=""
for name in deluq-bounce sh; do
	engine 7 7; echo deluq > "$T/proc/50/comm"; child 60 "$name" 50 8
	WIFI_LOOKS=2 tune wifi
	got=$(moves); [ "$got" = "-pc 3 77/" ] || bad="$bad; with $name on core 3: taskset got $got"
	grep -q "isn't kept off" "$T/out.txt" && bad="$bad; with $name: says the engine isn't kept off"
	tune wifi-off; moves > /dev/null
done
engine 7 f; child 60 deluq-bounce 50 8
WIFI_LOOKS=2 tune wifi; got=$(moves); [ -z "$got" ] || bad="$bad; a thread of the engine's own beside the exporter: taskset got $got"
engine 7 7; child 60 deluq-bounce 1 8 # nobody of the service started it
WIFI_LOOKS=2 tune wifi; got=$(moves); [ -z "$got" ] || bad="$bad; an exporter that isn't the engine's: taskset got $got"
engine 7 7; echo flock > "$T/proc/50/comm"; child 60 deluq 50 f
WIFI_LOOKS=2 tune wifi; got=$(moves); [ -z "$got" ] || bad="$bad; the engine as flock's child: taskset got $got"
rm -r "$T/proc/60"
check wifi-thread-stays-on-its-core-beside-the-exporter "$bad"

# The engine's limit gone while the thread is on core 3: it goes back.
bad=""
engine 7 7
WIFI_LOOKS=25 TUNING_ROOT=$T sh ./board-tuning.sh wifi > "$T/out.txt" 2>&1 & w=$!
sleep 1.5; printf 'Cpus_allowed:\tf\n' > "$T/proc/50/task/51/status"
wait $w
got=$(moves); [ "$got" = "-pc 3 77/-pc 0-3 77/" ] || bad="$bad; taskset got $got"
check wifi-thread-goes-back "$bad"

# No thread yet, as at boot: said once, and it is moved when it comes. The driver loaded again: the new one is moved too.
bad=""
rm -r "$T/proc/77"; engine 7 7
WIFI_LOOKS=40 TUNING_ROOT=$T sh ./board-tuning.sh wifi > "$T/out.txt" 2>&1 & w=$!
sleep 1.5; thread 79 'napi/dummy#-0' 2 0-3
sleep 2; rm -r "$T/proc/79"; thread 81 'napi/dummy#-0' 2 0-3
wait $w
got=$(moves); [ "$got" = "-pc 3 79/-pc 3 81/" ] || bad="$bad; taskset got $got"
grep -q 'no Wi-Fi receive thread found' "$T/out.txt" || bad="$bad; didn't say there was none"
check wifi-thread-that-comes-late-or-anew "$bad"

# beside: the services that carry the network and the logs go to the Wi-Fi's core with all their threads, only while
# the engine is kept off it; beside-off gives them every core again. A service that isn't there is passed over.
unit() { mkdir -p "$T/sys/fs/cgroup/system.slice/$1"; echo "$2" > "$T/sys/fs/cgroup/system.slice/$1/cgroup.procs"; }
bad=""
engine 7 7; moves > /dev/null
thread 90 tailscaled 1 0-3; unit tailscaled.service 90
thread 91 sshd 1 0-3; unit ssh.service 91
tune beside || bad="$bad; beside failed ($(tail -1 "$T/out.txt"))"
got=$(moves); [ "$got" = "-apc 3 90/-apc 3 91/" ] || bad="$bad; beside: taskset got $got"
grep -q 'tailscaled.service (90): on core 3' "$T/out.txt" || bad="$bad; the move isn't said"
# A session opened over ssh after beside isn't in ssh.service but in a scope of its own under user.slice, and took core 3
# from sshd: beside-off gives it every core too. One opened before (every core), or pinned elsewhere by hand, is left.
session() { mkdir -p "$T/sys/fs/cgroup/user.slice/user-1000.slice/session-$1.scope"; echo "$2" >> "$T/sys/fs/cgroup/user.slice/user-1000.slice/session-$1.scope/cgroup.procs"; }
thread 95 bash 94 3; session 4 95
thread 96 bash 93 0-3; session 2 96
thread 97 rsync 96 1; session 2 97
tune beside-off || bad="$bad; beside-off failed"
got=$(moves); [ "$got" = "-apc 0-3 90/-apc 0-3 91/-apc 0-3 95/" ] || bad="$bad; beside-off: taskset got $got"
grep -q 'session of a user (95): on core 0-3' "$T/out.txt" || bad="$bad; the session's move isn't said"
engine f f
tune beside || bad="$bad; beside failed with the engine on every core"
got=$(moves); [ -z "$got" ] || bad="$bad; moved though the engine may use core 3: $got"
grep -q "nothing moved" "$T/out.txt" || bad="$bad; didn't say that nothing moved"
check services-beside-the-engine-on-core-3-and-back "$bad"

exit $failed
