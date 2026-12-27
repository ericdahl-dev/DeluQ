#!/bin/sh
# Every hosted engine's own test program, built and run with plain g++ by its run.sh (deluge/hosted/<engine>/run.sh), all at
# once, each in a build folder of its own. Found in no workflow until 2026-12-26 (Dex fcf8cb8r): ParameterTests runs the
# engines' *_hosted_tests.cpp and HAZE's tests, not DRUM's, RXL's, MINI's, the 303's or M24's own programs. Any run.sh
# that exits nonzero fails this; a new engine's run.sh is found by its place.
# Usage: scripts/hosted-tests.sh   Env: OUT (the build folders' parent; default a new temporary folder, removed after)
cd "$(dirname "$0")/.." || exit 1
if [ -z "${OUT:-}" ]; then OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT; fi
mkdir -p "$OUT"
engines=$(for f in deluge/hosted/*/run.sh; do basename "$(dirname "$f")"; done)
[ -n "$engines" ] || { echo "hosted-tests: no deluge/hosted/*/run.sh found"; exit 1; }
for e in $engines; do
	( bash "deluge/hosted/$e/run.sh" "$OUT/$e" > "$OUT/$e.log" 2>&1 && echo ok > "$OUT/$e.ok" ) &
done
wait
failed=0
for e in $engines; do
	if [ -e "$OUT/$e.ok" ]; then echo "ok: $e's tests"
	else echo "FAIL: $e's tests"; tail -30 "$OUT/$e.log" | sed 's/^/    /'; failed=1; fi
done
[ $failed = 0 ] && echo "hosted-tests: all passed" || echo "hosted-tests: FAILED"
exit $failed
