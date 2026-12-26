#!/bin/sh
# The firmware under a random hand (deluge/tests/unit/headless/stress_tests.cpp): songs, presets and files loaded, saved
# and recorded while a song plays and pads, buttons, encoders and a MIDI keyboard go on, for as many seeds as asked, each
# in a process and on a card image of its own. Not part of CI: it takes minutes, and finds something or nothing by
# chance. Run it after a change to the card's code, the scheduler or the engine patches, and after an upstream sync.
# Runs inside deluge-host (cross/Dockerfile.host), on a PC (32-bit x86):
#   docker run --rm --cap-add SYS_NICE -u $(id -u):$(id -g) -e HOME=/tmp -v $PWD:/src -w /src deluge-host \
#     sh scripts/stress.sh 1 2 3 4
# Arguments: the seeds (default 1 2 3 4). A seed fixes what is done, not the moment it lands, so one that failed may need
#   a few tries to fail again: give it several times.
# Env: ROUNDS (steps a seed, default 300: a few minutes), SLOW (the most a card access takes, in microseconds, default 0:
#   as fast as the disk; 20000 is a bad card), HANDS (what goes on meanwhile, a sum of 1 pads, 2 buttons, 4 scroll
#   encoders, 8 knobs, 16 MIDI, 32 the Push 2's commands, command.h, 64 other sounds for a kit's rows,
#   128 takes recorded below a clip, Record and a pad; default all, 255: leave some out to narrow a failure down),
#   CULL (the firmware ends voices after one audio routine in this many, as if it were far too late, default 0: only when it is),
#   SAVES (a recording under way is saved each time this many milliseconds of it are written, default 300),
#   PARALLEL (seeds at the same
#   time, default 4), LIMIT (seconds a seed may take, default 1200), TOOLCHAIN (a CMake toolchain file, as
#   pc-suites.sh's: the board's build, run by qemu-user in deluge-cross), BUILD (default deluge/build-pc, or
#   deluge/build-armhf with TOOLCHAIN), JOBS and PC_DEPS (as pc-suites.sh's).
# Loads and saves begin as a player's do: from a view, with nothing held and nothing moving. A round where that never came
# is put off, and counted. "STUCK in UI mode N" in a log (counted too): N was still on a second of audio after everything
# was let go. No failure by itself: worth a look.
# A seed fails if the firmware freezes or crashes, a clip or a track of the song is no longer one, a recording goes on
# that no clip has, or that never ends, an audio clip sounds that isn't its track's active one, a file reads back
# other than it was saved, or fsck.fat finds the card's file system broken after. Its log and card image are left in
# $BUILD/stress, and what it was doing is printed: the last round, and where a check's or a crash's trace leads.
# Exit status: 0 if every seed passed, 1 if one failed, 2 if it didn't build.
cd "$(dirname "$0")/.." || exit 2
if [ -n "${TOOLCHAIN:-}" ]; then
	BUILD=${BUILD:-deluge/build-armhf}; target="-C cross/board-build.cmake -DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN"
	addr2line=arm-linux-gnueabihf-addr2line
else BUILD=${BUILD:-deluge/build-pc}; target=""; addr2line=addr2line; fi
mkdir -p "$BUILD/stress" && BUILD=$(cd "$BUILD" && pwd) || exit 2
OUT="$BUILD/stress"
[ $# -gt 0 ] || set -- 1 2 3 4
for seed; do case $seed in ''|*[!0-9]*) echo "not a seed: $seed" >&2; exit 2;; esac; done
deps=""
if [ -n "${PC_DEPS:-}" ]; then
	for d in "$PC_DEPS"/*-src; do
		[ -d "$d" ] || continue
		deps="$deps -DFETCHCONTENT_SOURCE_DIR_$(basename "$d" -src | tr a-z A-Z)=$d"
	done
fi
launch=""
[ -z "${CCACHE_DIR:-}" ] || launch="-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache"
cmake -S deluge/tests -B "$BUILD" -G Ninja -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON \
	-DDELUGE_HOST_DEBUG_INFO="${DEBUG_INFO:--g1}" $target $deps $launch > "$OUT/configure.log" 2>&1 ||
	{ tail -20 "$OUT/configure.log"; exit 2; }
ninja -C "$BUILD" -j "${JOBS:-$(nproc)}" HeadlessTests > "$OUT/build.log" 2>&1 ||
	{ grep -E 'error|undefined|FAILED' "$OUT/build.log" | head -20; exit 2; }
exe="$BUILD/unit/headless/HeadlessTests"

# one <run>-<seed>: a card of 32 KiB clusters, as a real one's, the run, then the card checked. The last status of that
# name is overwritten first, so a run that dies leaves none that passed.
one() {
	card="$OUT/$1.img"; log="$OUT/$1.log"
	echo "no result" > "$OUT/$1.status"
	rm -f "${OUT:?}/${1:?}.img"
	mkfs.fat -C -F 16 -s 64 -n DELUGE "$card" 196608 > /dev/null &&
		mcopy -s -i "$card" deluge/tests/unit/headless/card/* :: ||
		{ echo "no card image" > "$OUT/$1.status"; : > "$log"; return; }
	HEADLESS_CARD="$card" STRESS_SEED="${1#*-}" STRESS_ROUNDS="${ROUNDS:-300}" STRESS_SLOW="${SLOW:-0}" \
		STRESS_HANDS="${HANDS:-255}" STRESS_CULL="${CULL:-0}" STRESS_SAVES="${SAVES:-300}" timeout -s KILL "${LIMIT:-1200}" "$exe" -sg Stress > "$log" 2>&1
	status=$?
	# A run that ended early may leave a file half written: only a whole one's card must be clean.
	if [ $status = 0 ]; then fsck.fat -n "$card" > "$OUT/$1.fsck" 2>&1 || status="fsck"; fi
	echo "$status" > "$OUT/$1.status"
}
n=0; names=""
for seed; do
	n=$(( n + 1 )); names="$names $n-$seed"
	one "$n-$seed" &
	[ $(( n % ${PARALLEL:-4} )) != 0 ] || wait
done
wait

failed=0
for name in $names; do
	log="$OUT/$name.log"; status=$(cat "$OUT/$name.status")
	if [ "$status" = 0 ] && ! grep -aq "rounds in" "$log"; then status="nothing ran"; fi
	if [ "$status" = 0 ]; then
		echo "seed ${name#*-}: PASS, $(grep -a 'rounds in' "$log")"
		grep -a 'commands done' "$log" | sed 's/^/    /'
		rm -f "${OUT:?}/${name:?}.img"
		continue
	fi
	failed=1
	echo "seed ${name#*-}: FAIL ($status), last $(grep -a '^round' "$log" | tail -n 1). Log: $log, card: $OUT/$name.img"
	grep -a 'STRESS:\|froze\|differs\|Failure in\|failed' "$log" | head -5 | sed 's/^/    /'
	[ "$status" != fsck ] || sed 's/^/    /' "$OUT/$name.fsck"
	# The trace, up to the test: function and line, inlined ones too. A return address is past its call: one less is in it.
	grep -ao '\[0x[0-9a-f]*\]' "$log" | tr -d '[]' | head -40 | while read -r address; do
		$addr2line -Cfpie "$exe" "$(printf '0x%x' $(( address - 1 )))"
	done | grep -v '^??' | sed -n '/Utest::run\|runOneTest\|PlatformSpecific/q; s#/src/deluge/##; s#([^()]*) at# at#; s/^/    /p' | cut -c1-200
done
exit $failed
