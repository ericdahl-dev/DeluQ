#!/bin/sh
# Runs the commands on its standard input, one a line (blank lines and # comments aside), several at the same time, each in
# a shell of its own. Prints each one's output whole, in the order of the list, with the seconds it took, and says at the end
# which failed. Put the longest first: one that starts last is waited for alone.
# For CI's checks that don't touch each other (each keeps to temporary folders of its own) and were waited for one by one.
# Usage: scripts/at-once.sh [how many at once, default every CPU] < commands
# Exit status: 0 if every command passed, 1 if any failed, 2 if there were none.
# Tests: scripts/at-once-test.sh.
most=${1:-$(nproc)}
O=$(mktemp -d) || exit 2
trap 'rm -rf "$O"' EXIT
grep -vE '^[[:space:]]*(#|$)' > "$O/list"
all=$(wc -l < "$O/list")
[ "$all" -gt 0 ] || { echo "at-once: no commands on standard input" >&2; exit 2; }
# worker: takes the next command that no other worker has (mkdir succeeds for one of them only), until there is none.
worker() {
	n=0
	while [ $n -lt "$all" ]; do
		n=$((n + 1))
		mkdir "$O/$n" 2> /dev/null || continue
		s=$(date +%s)
		sh -c "$(sed -n "${n}p" "$O/list")" > "$O/$n/out" 2>&1 < /dev/null
		echo "$? $(($(date +%s) - s))" > "$O/$n/end"
	done
}
w=0
while [ $w -lt "$most" ]; do worker & w=$((w + 1)); done
wait
n=0
while [ $n -lt "$all" ]; do
	n=$((n + 1)); rc="no result"; s="?"
	[ ! -s "$O/$n/end" ] || read -r rc s < "$O/$n/end"
	command=$(sed -n "${n}p" "$O/list")
	printf '== %s (%s s)\n' "$command" "$s"
	cat "$O/$n/out"
	[ "$rc" = 0 ] || printf 'at-once: FAILED (exit %s): %s\n' "$rc" "$command" >> "$O/failed"
done
[ ! -e "$O/failed" ] || { cat "$O/failed"; exit 1; }
echo "at-once: all $all passed"
