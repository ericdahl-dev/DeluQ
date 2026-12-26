#!/bin/sh
# Random presses in the song view and the arranger, in simulated time (deluge/tests/unit/headless/song_view_fuzz_tests.cpp):
# hundreds of short songs a seed, each in a process and on a card image of its own. Not part of CI. Run it after a change
# to clips, takes, solo, undo or the song view, and after an upstream sync; scripts/stress.sh is the slower test of all
# the rest. Runs inside deluge-host (cross/Dockerfile.host), on a PC, after stress.sh or pc-suites.sh has built there:
#   docker run --rm --cap-add SYS_NICE -u $(id -u):$(id -g) -e HOME=/tmp -v $PWD:/src -w /src deluge-host \
#     sh scripts/song-view-fuzz.sh 1 2 3 4
# Arguments: the seeds (default 1 2 3 4), all at the same time. A seed does the same presses each time, for as long as asked.
# Env: SECONDS_EACH (default 60), BUILD (default deluge/build-pc), JOBS (default: every CPU).
# A seed fails if the firmware freezes or crashes, a clip in the song is none any more, one sounds that isn't its track's
# active one, or a recording has no clip. What was pressed last is printed, with the clips after each press (theClips() in
# the test says how to read them), and where the trace leads. Its log stays in $BUILD/fuzz.
# Exit status: 0 if every seed passed, 1 if one failed, 2 if it didn't build.
cd "$(dirname "$0")/.." || exit 2
BUILD=${BUILD:-deluge/build-pc}
[ $# -gt 0 ] || set -- 1 2 3 4
for seed; do case $seed in ''|*[!0-9]*) echo "not a seed: $seed" >&2; exit 2;; esac; done
[ -f "$BUILD/build.ninja" ] || { echo "$BUILD isn't configured: run scripts/stress.sh or scripts/pc-suites.sh first" >&2; exit 2; }
OUT="$BUILD/fuzz"; mkdir -p "$OUT" || exit 2
ninja -C "$BUILD" -j "${JOBS:-$(nproc)}" HeadlessTests > "$OUT/build.log" 2>&1 ||
	{ grep -E 'error|undefined|FAILED' "$OUT/build.log" | head -20; exit 2; }
exe="$BUILD/unit/headless/HeadlessTests"; each=${SECONDS_EACH:-60}

one() {
	card="$OUT/$1.img"
	rm -f "${OUT:?}/${1:?}.img"
	mkfs.fat -C -F 16 -s 64 -n DELUGE "$card" 196608 > /dev/null &&
		mcopy -s -i "$card" deluge/tests/unit/headless/card/* :: || return
	FUZZ_SEED=$1 FUZZ_SECONDS=$each HEADLESS_CARD="$card" timeout -s KILL $(( each + 60 )) "$exe" -sg SongViewFuzz > "$OUT/$1.log" 2>&1
	rm -f "${OUT:?}/${1:?}.img"
}
for seed; do rm -f "${OUT:?}/${seed:?}.log"; one "$seed" & done
wait

failed=0
for seed; do
	log="$OUT/$seed.log"
	if grep -aq "^seed $seed: .* songs$" "$log" && grep -aq '^OK' "$log"; then
		echo "PASS, $(grep -a "^seed $seed: " "$log")"
		continue
	fi
	failed=1
	echo "seed $seed: FAIL, $(grep -a '^STOP\|Failure in' "$log" | head -1). Log: $log"
	grep -a '^    ' "$log" | tail -24 | cut -c1-160
	# The trace, up to the test: a return address is past its call, one less is in it.
	grep -ao '\[0x[0-9a-f]*\]' "$log" | tr -d '[]' | head -40 | while read -r address; do
		addr2line -Cfpie "$exe" "$(printf '0x%x' $(( address - 1 )))"
	done | grep -v '^??' | sed -n '/Fuzz::\|TaskManager/q; s#/src/deluge/##; s#([^()]*) at# at#; s/^/    /p' | cut -c1-160
done
exit $failed
