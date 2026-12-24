#!/bin/sh
# Checks ccache-trim.sh with a stand-in ccache on PATH. Needs only sh and awk.
# Usage: scripts/ccache-trim-test.sh
cd "$(dirname "$0")" || exit 1
TRIM=$PWD/ccache-trim.sh
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir "$T/bin"
cat > "$T/bin/ccache" << EOF
#!/bin/sh
echo "\$*" >> "$T/ccache.args"
[ "\$1" != --print-stats ] || cat "$T/ccache.stats"
EOF
chmod +x "$T/bin/ccache"

# expect <case> <true|false> <event> <direct hits> <preprocessed hits> <misses>
expect() {
	printf 'direct_cache_hit\t%s\npreprocessed_cache_hit\t%s\ncache_miss\t%s\n' "$4" "$5" "$6" > "$T/ccache.stats"
	rm -f "$T/ccache.args"
	got=$(PATH="$T/bin:$PATH" sh "$TRIM" "$3" 2> /dev/null)
	if [ "$got" = "save=$2" ]; then echo "PASS $1"; else echo "FAIL $1: '$got', not save=$2"; failed=1; fi
}

expect pr-all-hits false pull_request 760 0 0
expect pr-few-misses false pull_request 700 0 60
expect pr-few-misses-counts-both-kinds-of-hit false pull_request 100 600 60
expect pr-a-tenth false pull_request 900 0 100
expect pr-many-misses true pull_request 600 0 160
expect pr-cold true pull_request 0 0 760
expect master-all-hits false push 760 0 0
expect master-one-miss true push 759 0 1
expect nothing-compiled false push 0 0 0

# Trimmed to this run: what was last used before pc-suites.sh zeroed the counters goes. A run of 300 s, here.
printf 'cache_miss\t1\nstats_zeroed_timestamp\t%s\n' $(($(date +%s) - 300)) > "$T/ccache.stats"; rm -f "$T/ccache.args"
PATH="$T/bin:$PATH" sh "$TRIM" push > /dev/null 2>&1
age=$(sed -n 's/^--evict-older-than \([0-9]*\)s$/\1/p' "$T/ccache.args")
if [ "${age:-0}" -ge 300 ] && [ "$age" -le 330 ]; then echo "PASS trims-to-this-run"; else echo "FAIL trims-to-this-run: '$age' s"; failed=1; fi
# Counters never zeroed (no build ran): nothing is known to be old, so nothing goes.
printf 'cache_miss\t0\nstats_zeroed_timestamp\t0\n' > "$T/ccache.stats"; rm -f "$T/ccache.args"
PATH="$T/bin:$PATH" sh "$TRIM" push > /dev/null 2>&1
if grep -q evict "$T/ccache.args"; then echo "FAIL no-build-no-trim"; failed=1; else echo "PASS no-build-no-trim"; fi

# Both workflows ask it, and save on its answer.
for w in pc-suites armhf-cross; do
	f=../.github/workflows/$w.yml
	if grep -q 'sh scripts/ccache-trim.sh' $f && grep -q "if: always() && steps.trim.outputs.save == 'true'" $f
	then echo "PASS $w-asks"; else echo "FAIL $w-asks"; failed=1; fi
done
exit $failed
