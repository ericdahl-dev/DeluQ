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

exit $failed
