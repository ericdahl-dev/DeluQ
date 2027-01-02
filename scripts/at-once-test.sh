#!/bin/sh
# Checks at-once.sh: every command runs, several at the same time and no more than asked, the output comes whole and in
# the order of the list, and one failure (or a command that leaves no result, or an empty list) fails it.
# Needs only sh. Usage: scripts/at-once-test.sh
cd "$(dirname "$0")" || exit 1
A=$PWD/at-once.sh
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
check() { c=$1; shift; if eval "$*"; then echo "PASS $c"; else echo "FAIL $c: $*"; failed=1; fi; }

cat > "$T/good" << EOF
# a comment, and a blank line, are no commands

sleep 0.5; echo "first 'quoted'"; echo second >&2
(cd "$T" && pwd)
echo third
EOF
sh "$A" 4 < "$T/good" > "$T/out" 2>&1; rc=$?
check passes '[ $rc = 0 ]'
check whole-and-in-order '[ "$(grep -vE "^(==|at-once:)" "$T/out")" = "first '"'quoted'"'
second
$T
third" ]'
check counts-them 'grep -q "^at-once: all 3 passed" "$T/out"'

printf 'echo fine\necho broken; false\necho after\n' | sh "$A" 2 > "$T/out" 2>&1; rc=$?
check a-failure-fails '[ $rc = 1 ]'
check a-failure-stops-no-other 'grep -qx fine "$T/out" && grep -qx after "$T/out"'
check a-failure-is-named-last 'tail -1 "$T/out" | grep -q "^at-once: FAILED (exit 1): echo broken; false$"'

# Two at once, never more.
for i in 1 2 3 4 5; do echo "echo begin >> $T/spans; sleep 0.3; echo end >> $T/spans"; done | sh "$A" 2 > /dev/null 2>&1
check no-more-than-asked '[ "$(awk "/begin/ { n++ } /end/ { n-- } n > m { m = n } END { print m, NR }" "$T/spans")" = "2 10" ]'

printf 'kill -9 $$\necho fine\n' | sh "$A" 2 > "$T/out" 2>&1; rc=$?
check a-killed-command-fails '[ $rc = 1 ]'
sh "$A" 2 < /dev/null > "$T/out" 2>&1; rc=$?
check no-commands-fail '[ $rc != 0 ]'
# A command that reads its input doesn't eat the list.
printf 'cat\necho fine\n' | sh "$A" 1 > "$T/out" 2>&1
check the-list-is-not-eaten 'grep -q "^at-once: all 2 passed" "$T/out"'
exit $failed
