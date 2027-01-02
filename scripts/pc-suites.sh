#!/bin/sh
# The suites on a PC: configure deluge/tests for this x86-64 Linux host as CI builds it (no options: 32-bit, -m32), with
# the audio engine and the main loop on, build the suites' executables, run those a PC with no sound card can run,
# and write a short markdown summary (one line per suite: PASS/FAIL and CppUTest's count line) for a job summary or a
# pull request. The board suites (suites-run.sh) are still the test of the port; this is the build check CI can do.
#   SurfaceTests, ParameterTests, InstrumentTests  run as they are.
#   RenderSpike    built, not run: its blank synth renders through Supersaw::render, whose source (supersaw.cpp) is
#                  ARM-only and built only for the A9, so on x86 it stops at the unbuilt function.
#   HeadlessTests  run in parts, at the same time as each other and as the other suites (five runs at a time: QUEUE), and checked to have run every
#                  test between them. The parts run shuffled (CppUTest's -s), all with one seed, new for each run (HEADLESS_SEED
#                  sets it, to repeat a run), so that tests which only pass in their usual order show up. With the card image (HEADLESS_CARD, a copy a part) and no sound card (HEADLESS_AUDIO
#                  unset): the tests that play through a card skip themselves (and would reach Supersaw::render too).
#                  Its timing tests want real-time rights: run the container with --cap-add SYS_NICE --ulimit rtprio=95.
#   Streaming32K   HeadlessTests' sample streaming tests (SampleStreaming) again, on a FAT16 card image of 32 KiB clusters,
#                  as a real card has (the image above has 512-byte ones), with the groups that record and play from it.
#   Takes32K       the same, the groups of songs saved amid a take and of takes that fail.
#   Card32K        every other group with a test that needs such a card, and skips itself on the first (card32k_groups).
#   ShareSyncTests the share sync (Dex xdxkitf0): its planner, and its executor end to end on temp FAT images made with
#                  mkfs.fat and read back with mtools.
#   BounceTests    the offline bounce (deluge/tests/unit/bounce): songs bounced from a read-only copy of the card image to
#                  WAV files. The card's own song (Supersaw::render) only on ARM; on a PC a copy of it with saws.
#   VoiceBenchTests the voice benchmark's seams (deluge/tests/unit/bench): a step of each synth scenario at 8 voices and
#                  its late periods, and the null card. No card image, no sound card; a few seconds.
#   UnitTests      upstream's unit tests of the firmware (deluge/tests/unit), which guard an upstream sync.
#   MemoryManagerTests, SmallPointerTests  upstream's tests of the allocator and of code that needs 32-bit pointers
#                  (deluge/tests/32bit_unit_tests). On a PC only: they are 32-bit x86 programs.
#   SectionReorder deluge/tests/section_reorder (ninja target section_reorder_tests): every section move's undo/redo
#                  round trip, 266,112 scenarios at 64 sections. Not CppUTest: its "Passed N ..." line is its count line.
# Runs inside deluge-host (cross/Dockerfile.host: gcc-multilib, 32-bit ALSA, dosfstools, mtools). On the devvm:
#   ssh devvm-deluge-port-spike "cd $PWD && docker run --rm --cap-add SYS_NICE --ulimit rtprio=95 -u \$(id -u):\$(id -g) \
#     -e HOME=/tmp -v \$PWD:/src -w /src deluge-host sh scripts/pc-suites.sh"
# Env: BUILD (build folder, default deluge/build-pc), SUMMARY (default $BUILD/summary.md), PC_DEPS (a folder of
#   FetchContent sources, <name>-src, used where present: e.g. the main checkout's deluge/build-cross/_deps mounted in;
#   anything missing is fetched, and kept there if it can be written), JOBS (default: every CPU), CCACHE_DIR (if set, compiles go through ccache with its cache
#   there, and the summary gets the hit rate, if anything compiled; CI keeps that folder between runs).
#   TOOLCHAIN (a CMake toolchain file: the armhf cross build, /src/cross/armhf.cmake in deluge-cross, with
#   the board's optimization, cross/board-build.cmake, as suites-run.sh builds it; BUILD defaults to
#   deluge/build-armhf; RenderSpike runs too, being ARM: under qemu-user on a PC), RUN (0: build only, run nothing).
#   HEADLESS_SEED (the shuffle seed of HeadlessTests' parts, a number from 1 to 2147483647; default a new one for each run,
#   printed in the summary with the command that repeats the run, and in a failed part's lines; with TOOLCHAIN set
#   the default is the usual order, not shuffled).
#   LIMIT (the longest one run may take, in seconds, before it is stopped as hung: default 480, 960 with TOOLCHAIN).
#   HALF (1 or 2: run that half of the suites only, for two machines to share the work, as CI's qemu runs do; default all).
#   DEBUG_INFO (default -g1, file and line only: with -ggdb3 most of the compiler cache is debug info; -ggdb3 to use gdb).
# Exit status: 0 if everything built and every suite run passed.
cd "$(dirname "$0")/.." || exit 2
if [ -n "${TOOLCHAIN:-}" ]; then BUILD=${BUILD:-deluge/build-armhf}; else BUILD=${BUILD:-deluge/build-pc}; fi
mkdir -p "$BUILD" && BUILD=$(cd "$BUILD" && pwd) || exit 2
SUMMARY=${SUMMARY:-$BUILD/summary.md}
# The suites and what is built besides them are the lines of suites.txt: column 5 run (a suite), run32 (one of the PC's
# 32-bit x86 build alone) or build (built only).
SUITES=$(echo $(awk -v arm="${TOOLCHAIN:-}" '$1 !~ /^#/ && NF && ($5 == "run" || $5 == "run32" && arm == "") { print $1 }' suites.txt))
# deluq: the engine service's program (deluge/tests/unit/headless/deluq_main.cpp), built here so a break in it stops
# CI; not a suite, and not run (it plays until it is stopped). deluq-bounce: the bounce's program (bounce.sh runs it).
# VoiceBench: the voice benchmark's ramp (docs/benchmarks/voices.md), built for the same reason; bench-run.sh runs it.
TARGETS=$(echo $(awk -v arm="${TOOLCHAIN:-}" '$1 !~ /^#/ && NF && $5 != "-" && !($5 == "run32" && arm != "") { print $2 }' suites.txt))
case ${HALF:-} in '' | 1 | 2) ;; *) echo "HALF must be 1 or 2, not '$HALF'" >&2; exit 2 ;; esac
failed=0
# The shuffle seed of HeadlessTests' parts: HEADLESS_SEED, or a new one. REPEAT is the command that runs the same order again.
if [ -n "${HEADLESS_SEED:-}" ]; then
	good=1
	case $HEADLESS_SEED in
	0* | *[!0-9]* | ???????????*) good=0 ;;
	*) [ "$HEADLESS_SEED" -le 2147483647 ] || good=0 ;;
	esac
	[ $good = 1 ] || {
		echo "HEADLESS_SEED must be a number from 1 to 2147483647 (a seed for CppUTest's -s), not '$HEADLESS_SEED'" >&2; exit 2; }
	SEED=$HEADLESS_SEED
elif [ -n "${TOOLCHAIN:-}" ]; then
	SEED="" # the armhf run, under qemu: the usual order, unless a seed is given
else
	SEED=$(( $(od -An -N4 -tu4 /dev/urandom 2> /dev/null | tr -d ' ') % 2147483646 + 1 ))
fi
REPEAT="${SEED:+HEADLESS_SEED=$SEED }${TOOLCHAIN:+TOOLCHAIN=$TOOLCHAIN }sh scripts/pc-suites.sh"
: > "$SUMMARY"
say() { printf '%s\n' "$*" >> "$SUMMARY"; printf '%s\n' "$*"; }
# tail_of <file>: the last lines of a failure's output, as a code block.
tail_of() { say '```'; grep -vE '^$' "$1" | tail -15 | cut -c1-200 | tee -a "$SUMMARY"; say '```'; }

# find_deps: $deps, the CMake options that use PC_DEPS' sources.
find_deps() {
	deps=""
	[ -n "${PC_DEPS:-}" ] || return 0
	for d in "$PC_DEPS"/*-src; do
		[ -d "$d" ] || continue
		n=$(basename "$d" -src | tr a-z A-Z)
		deps="$deps -DFETCHCONTENT_SOURCE_DIR_$n=$d"
	done
}
# keep_deps: copies the sources the configure had to fetch into PC_DEPS; true if it copied any. A copy that fails (a
# read-only PC_DEPS) is left out, and the build uses its own.
keep_deps() {
	kept=1
	[ -n "${PC_DEPS:-}" ] && [ -w "$PC_DEPS" ] || return 1
	for d in "$BUILD"/_deps/*-src; do
		k="$PC_DEPS/$(basename "$d")"
		[ -d "$d" ] && [ ! -e "$k" ] || continue
		if cp -R "$d" "$k.part" && mv "$k.part" "$k"; then kept=0; else rm -rf "$k.part"; fi
	done
	return $kept
}

# The compiler cache: its counters zeroed so the hit rate is this run's.
launch=""
if [ -n "${CCACHE_DIR:-}" ]; then
	launch="-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache"
	ccache -z > /dev/null
fi

# The target: this PC as CI builds it, or the toolchain file's (armhf).
target=""
if [ -n "${TOOLCHAIN:-}" ]; then
	target="-C cross/board-build.cmake -DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN"
	say "**armhf suites** (cross-built with $(basename "$TOOLCHAIN"), $(sed -n 's/^set(DELUGE_HOST_OPT "\([^"]*\)".*/\1/p' cross/board-build.cmake), upstream $(cat UPSTREAM 2>/dev/null | cut -c1-12))"
else say "**PC suites** (x86-64 Linux, -m32, upstream $(cat UPSTREAM 2>/dev/null | cut -c1-12))"; fi
say ""
start=$(date +%s)
configure() {
	find_deps
	cmake -S deluge/tests -B "$BUILD" -G Ninja -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON \
		-DDELUGE_HOST_DEBUG_INFO="${DEBUG_INFO:--g1}" $target $deps $launch \
		> "$BUILD/configure.log" 2>&1
}
# Sources fetched just now are copied to PC_DEPS and configured again from there. The build must see them at the same path
# whether they were fetched or found: the path is in every compile's -I options, so in ccache's key, and a cache filled
# with one path misses on nearly every compile with the other.
if configure && { ! keep_deps || configure; }; then
	ninja -C "$BUILD" -k 0 -j "${JOBS:-$(nproc)}" $TARGETS > "$BUILD/build.log" 2>&1 && built=1 || built=0
	if [ $built = 1 ]; then say "- Build: PASS ($(( $(date +%s) - start )) s)"
	else
		say "- Build: FAIL ($(( $(date +%s) - start )) s)"; failed=1
		say '```'; grep -E 'error:|undefined reference|multiple definition|FAILED:' "$BUILD/build.log" | cut -c1-200 |
			head -20 | tee -a "$SUMMARY"; say '```'
	fi
else
	say "- Configure: FAIL"; failed=1
	tail_of "$BUILD/configure.log"
fi
# A run that compiled nothing (everything already built, as in CI's qemu step) gets no line, not "0 of 0".
if [ -n "$launch" ]; then
	rate=$(ccache --print-stats | awk -F '\t' '$1 ~ /^(direct|preprocessed)_cache_hit$/ { h += $2 } $1 == "cache_miss" { m += $2 }
		END { n = h + m; if (n) printf "- ccache: %d of %d compiles from the cache (%d%%)\n", h, n, 100 * h / n }')
	[ -z "$rate" ] || say "$rate"
fi

# exe <suite>: where its executable builds.
# Streaming32K, Takes32K and Card32K are HeadlessTests again; the rest are in suites.txt.
exe() {
	case $1 in Streaming32K|Takes32K|Card32K) set -- HeadlessTests ;; esac
	awk -v b="$BUILD" -v n="$1" '$1 == n { print b "/" $3 }' suites.txt
}

# The suites run several at once (HeadlessTests in parts), each writing its lines of the summary to a file of its own;
# show then puts them in the summary, in the same order every time.
# The longest a run may take, in seconds: twice the longest one under qemu (Streaming32K: 240 to 478 s, 2026-12-31), so a
# slow runner doesn't fail and a test that hangs costs minutes.
if [ -n "${TOOLCHAIN:-}" ]; then LIMIT=${LIMIT:-960}; else LIMIT=${LIMIT:-480}; fi
# report <name> <line>: a line for the summary, kept for show.
report() { printf '%s\n' "$2" >> "$BUILD/result-$1.md"; }
# in_last <output>: how many seconds a stopped run was in its last test: the limit less what -v says the others took. Near
# the limit, it hung; a few seconds, and the whole run was slow.
in_last() { grep -aoE -- '- [0-9]+ ms$' "$1" | awk -v l="$LIMIT" '{ ms += $2 } END { printf "%d", l - ms / 1000 }'; }
# run <name> <suite> [note] -- [VAR=value...] -- [args]: runs the suite; PASS/FAIL, its count line (CppUTest's, or
# SectionReorder's "Passed N ..."), and the note. A FAIL also leaves result-<name>.failed.
run() {
	name=$1; t=$2; note=$3; shift 4
	v=""; while [ "$1" != -- ]; do v="$v $1"; shift; done; shift
	out="$BUILD/suite-$name.txt"
	if [ ! -x "$(exe $t)" ]; then report $name "- $name: FAIL (not built)"; : > "$BUILD/result-$name.failed"; return; fi
	s=$(date +%s)
	# -v: CppUTest names each test as it starts it, so a run stopped at its time limit says which one it was in.
	[ $t = SectionReorder ] || set -- -v "$@"
	env HOME=/tmp $v timeout -s KILL $LIMIT "$(exe $t)" "$@" > "$out" 2>&1 && rc=0 || rc=$?
	counts=$(grep -E '^(OK|Errors) \(|^Passed [0-9]+ ' "$out" | tail -1)
	# A run of no tests (all filtered out, say) is no pass.
	if [ $rc = 0 ] && [ -n "$counts" ] && ! echo "$counts" | grep -qE '^OK \((0 tests|[0-9]+ tests, 0 ran)'; then verdict=PASS
	else verdict="FAIL (exit $rc)"; : > "$BUILD/result-$name.failed"; fi
	report $name "- $name: $verdict \`${counts:-no CppUTest summary}\` ($(( $(date +%s) - s )) s)${note:+. $note}"
	[ "$verdict" = PASS ] || {
		[ $rc != 137 ] || echo "    Stopped at its limit of $LIMIT s, in $(grep -aoE '^TEST\([A-Za-z0-9_]+, [A-Za-z0-9_]+\)' "$out" | tail -1), for the last $(in_last "$out") s"
		[ -z "${repeat:-}" ] || echo "    $repeat"
		grep -A3 'Failure in TEST' "$out" | head -40 | sed 's/^/    /'
		echo '```'; grep -vE '^$' "$out" | tail -15 | cut -c1-200; echo '```'
	} >> "$BUILD/result-$name.md"
}
# mine <run>: whether this run of the script does it: everything, or with HALF set, what that half does. The second half is
# all that the first isn't, so a new suite is in one of them. BounceTests is the longest under qemu, and all CPU: 699 s
# beside Streaming32K on a slow runner (2027-01-02), so none of the other long ones are with it.
HALF_1="HeadlessTests HeadlessTests-1 HeadlessTests-2 HeadlessTests-3 Card32K Streaming32K Takes32K"
mine() {
	case "${HALF:-all} $HALF_1 " in
	all*) return 0 ;;
	*" $1 "*) [ "$HALF" = 1 ] ;;
	*) [ "$HALF" = 2 ] ;;
	esac
}
# show <name>: that run's lines, in the summary, if it is this half's. One with none didn't finish, which is no pass.
show() {
	mine $1 || return 0
	if [ -s "$BUILD/result-$1.md" ]; then while IFS= read -r l; do say "$l"; done < "$BUILD/result-$1.md"
	else say "- $1: FAIL (it left no result)"; failed=1; fi
	[ ! -e "$BUILD/result-$1.failed" ] || failed=1
}

# HeadlessTests' parts, each a process of its own at the same time as the others. Most of its time is spent waiting (for
# the main loop, a sound card's pace, another thread), so they share a runner's CPUs. By test group: these two, and a last
# part with every group not named here, so a new group runs without being added. all_ran checks that no test was lost
# between them. SongWaitPresses waits for songs' loops to end, 80 s of it, so it is with the first. (Seven runs at a time, not
# five, were faster under qemu, but 2 of 16 runs failed: #124.)
HEADLESS_1="ScrollCommand SongWaitPresses"
HEADLESS_2="DamagedInTheMiddle SampleStreaming NoteRepeatInTheFirmware PopupDisplay HeadlessRealtime DeluqInstance"
HEADLESS_PARTS="1 2 3"
# Where the time goes, a group alone (seconds: a PC / armhf under qemu, both on omarchy-black2, 2026-12-28): PowerCut 174 / 200,
# LoadQuestion 37 / 38, ShareSyncEngine 15 / 34, LoadWait 25 / 25, SongReadBeside 22 / 22, DamagedSong 19 / 21, LoadWaitFill
# 17 / 16. With them in the last part, it took 587 s under qemu there, and 434 to 469 s on a PC, against the limit: part 1 is
# mostly waiting (SongWaitPresses), so it takes the loads, and PowerCut goes to part 2. A group named here is moved from the
# last part, which a new group lands in, so look at its time (the summary has each part's) when the parts grow.
HEADLESS_1="$HEADLESS_1 LoadQuestion LoadWait LoadWaitFill SongReadBeside DamagedSong"
HEADLESS_2="$HEADLESS_2 PowerCut"
# headless_groups <part>: its groups, one a line.
headless_groups() {
	case $1 in
	1) printf '%s\n' $HEADLESS_1 ;; 2) printf '%s\n' $HEADLESS_2 ;;
	*) "$(exe HeadlessTests)" -lg 2> /dev/null | tr ' ' '\n' | grep -E '^[A-Za-z0-9_]+$' | sort -u |
		grep -vxF "$(printf '%s\n' $HEADLESS_1 $HEADLESS_2)" ;;
	esac
}
# headless <part>: runs it, with a card image of its own (the tests write to it).
headless() {
	args=""; for g in $(headless_groups $1); do args="$args -sg $g"; done
	# With no group to run it would run them all: a build with no HeadlessTests, or whose list couldn't be read.
	[ -n "$args" ] || args="-sg no-groups-found"
	cp "$BUILD/card.img" "$BUILD/card-$1.img"
	# -s: shuffled, the same order of the whole program's tests in each part (each runs those of its groups).
	repeat="Repeat: $REPEAT"
	run HeadlessTests-$1 HeadlessTests "${SEED:+Shuffled, seed $SEED.}" -- HEADLESS_CARD="$BUILD/card-$1.img" -- ${SEED:+-s $SEED} $args
	repeat=""
}
# The groups Streaming32K and Takes32K run, and card32k_groups: Card32K's, every other one with a test that skips itself on the parts'
# card of 512-byte clusters (noRealCard, sampled_song.h). From scripts/card32k-groups.sh, which suites-run.sh reads too. In
# three processes, as the board runs them.
STREAMING_32K=$(sh scripts/card32k-groups.sh streaming)
TAKES_32K=$(sh scripts/card32k-groups.sh takes)
card32k_groups() { sh scripts/card32k-groups.sh rest; }
# groups <group...>: as CppUTest's options; none would run every test.
groups() { [ $# -gt 0 ] || set -- no-groups-found; printf ' -sg %s' "$@"; }
# all_ran: whether the parts ran, between them, each of the program's tests. The program's own list
# against the counts the parts printed.
all_ran() {
	names=$("$(exe HeadlessTests)" -ln 2> /dev/null | tr ' ' '\n' | grep -E '^[A-Za-z0-9_]+\.[A-Za-z0-9_]+$')
	want=$(printf '%s\n' "$names" | grep -c .)
	ran=0
	for p in $HEADLESS_PARTS; do
		n=$(sed -nE 's/^(OK|Errors) \(.* ([0-9]+) ran,.*/\2/p' "$BUILD/suite-HeadlessTests-$p.txt" 2> /dev/null | tail -1)
		ran=$(( ran + ${n:-0} ))
	done
	if [ "$want" -gt 0 ] && [ $ran = "$want" ]; then
		report HeadlessTests "- HeadlessTests: PASS, all $want tests ran, in $(echo $HEADLESS_PARTS | wc -w) parts. $1"
	else
		report HeadlessTests "- HeadlessTests: FAIL: its parts ran $ran tests, and it has $want to run (scripts/pc-suites.sh, HEADLESS_1 and on)"
		: > "$BUILD/result-HeadlessTests.failed"
	fi
}

if [ "${RUN:-1}" = 0 ]; then
	for t in $SUITES; do
		if [ -x "$(exe $t)" ]; then say "- $t: BUILT, not run"; else say "- $t: FAIL (not built)"; failed=1; fi
	done
	say ""
	say "Total $(( $(date +%s) - start )) s. Logs: $BUILD (configure.log, build.log)."
	exit $failed
fi

[ -z "${HALF:-}" ] || say "Half $HALF of 2 of the suites; the rest run in the other."
if [ -n "$SEED" ]; then
	say "HeadlessTests' parts run shuffled (CppUTest -s), seed $SEED. To run the same order again: $REPEAT"
else
	say "HeadlessTests' parts run in their usual order."
fi
say ""
rm -f "$BUILD"/result-*.md "$BUILD"/result-*.failed "$BUILD"/suite-*.txt
# The card image, as headless-run.sh makes it. And one with a real card's 32 KiB clusters (FAT16, as the Deluge formats one
# this size), where few clusters are loaded up front and each read is 64 sectors: the sample streaming tests run again on
# it, and the sampled synths' and audio clips' tests (sampled_song.h) and the bounce's run there alone. The first has
# 512-byte clusters.
# card <image> <KiB> <mkfs.fat options>
card() {
	i=$1; k=$2; shift 2; rm -f "$i"
	mkfs.fat -C "$@" -n DELUGE "$i" "$k" > /dev/null && mcopy -s -i "$i" deluge/tests/unit/headless/card/* ::
}
card "$BUILD/card.img" 65536 -F 32 && has_card=1 || has_card=0
card "$BUILD/card32k.img" 196608 -F 16 -s 64 && has_card32k=1 || has_card32k=0

# on_32k <name> <note> [argument...]: HeadlessTests (or BounceTests, by that name) on a 32 KiB card of its own, since the
# runs on such cards go beside each other.
on_32k() {
	n=$1; note=$2; shift 2
	cp "$BUILD/card32k.img" "$BUILD/card32k-$n.img"
	run $n $n "$note" -- HEADLESS_CARD="$BUILD/card32k-$n.img" -- "$@"
}
# suite <name>: one run of QUEUE.
suite() {
	mine $1 || return 0
	case $1 in
	HeadlessTests-*) headless ${1#HeadlessTests-} ;;
	Streaming32K) on_32k $1 "HeadlessTests' sample tests on a card of 32 KiB clusters." $(groups $STREAMING_32K) ;;
	Takes32K) on_32k $1 "HeadlessTests' tests of takes on a card of 32 KiB clusters." $(groups $TAKES_32K) ;;
	Card32K) on_32k $1 "HeadlessTests' tests that skip themselves on a card of small clusters." $(groups $(card32k_groups)) ;;
	BounceTests)
		if [ -n "${TOOLCHAIN:-}" ]; then on_32k $1 ""
		else on_32k $1 "The card's own song bounces on ARM only (Supersaw::render)."; fi ;;
	# ARM: its synth's Supersaw::render is built. As suites-board.sh runs it: one voice, offline, into a WAV.
	RenderSpike) run $1 $1 "" -- RENDER_VOICES=1 RENDER_WAV="$BUILD/render_spike_1v.wav" -- ;;
	*) run $1 $1 "" -- -- ;;
	esac
}
# Everything, five runs at a time: as one ends, the next of QUEUE starts. The longest come first, or one of them would be
# left running alone at the end: until 2027-01-02 they ran in two fixed rows, and the longer row went on for eight minutes
# on a PC, and thirteen under qemu, after the rest was done. The order is by CI's median times (seconds: PC / qemu): Card32K
# 284 / 310, BounceTests 154 / 376, Streaming32K 177 / 352, HeadlessTests-3 230 / 330, -1 123 / 150, Takes32K 94 / 188, -2
# 76 / 124, InstrumentTests 16 / 96, VoiceBenchTests 56 / 57, ShareSyncTests 42 / 52, the rest under 40. A wrong place costs
# time, not tests.
AT_ONCE=5
QUEUE=""
[ $has_card32k = 0 ] || QUEUE="Card32K BounceTests Streaming32K"
[ $has_card = 0 ] || QUEUE="$QUEUE HeadlessTests-3 HeadlessTests-1"
[ $has_card32k = 0 ] || QUEUE="$QUEUE Takes32K"
[ $has_card = 0 ] || QUEUE="$QUEUE HeadlessTests-2"
QUEUE="$QUEUE InstrumentTests VoiceBenchTests ShareSyncTests SectionReorder ParameterTests SurfaceTests UnitTests"
if [ -n "${TOOLCHAIN:-}" ]; then QUEUE="$QUEUE RenderSpike"; else QUEUE="$QUEUE MemoryManagerTests SmallPointerTests"; fi
# worker: takes the next run that no other worker has (mkdir succeeds for one of them only), until there is none. A run that
# never got one leaves no result, which show calls a FAIL.
worker() { for q in $QUEUE; do ! mkdir "$BUILD/taken/$q" 2> /dev/null || suite $q; done; }
rm -rf "$BUILD/taken"; mkdir "$BUILD/taken" || exit 2
i=0
while [ $i -lt $AT_ONCE ]; do worker & i=$((i + 1)); done
wait

show SurfaceTests
show ParameterTests
show InstrumentTests
if [ -n "${TOOLCHAIN:-}" ]; then show RenderSpike
elif ! mine RenderSpike; then :
elif [ -x "$(exe RenderSpike)" ]; then
	say "- RenderSpike: BUILT, not run on a PC: its synth renders through Supersaw::render, which is ARM-only (supersaw.cpp, built for the A9). Runs on the board."
else say "- RenderSpike: FAIL (not built)"; failed=1; fi
if ! mine HeadlessTests; then :
elif [ $has_card = 1 ]; then
	rt=""; r=$(ulimit -r); [ "$r" = unlimited ] || [ "$r" -ge 80 ] 2> /dev/null || rt=" No real-time rights here (ulimit -r $r): its timing tests may fail."
	all_ran "No sound card: the tests that play through one skip, and the core-3 hold-off test is excluded. Those run on the board.$rt"
	show HeadlessTests
	for p in $HEADLESS_PARTS; do show HeadlessTests-$p; done
else say "- HeadlessTests: FAIL (couldn't make the card image)"; failed=1; fi
if [ $has_card32k = 1 ]; then show Streaming32K; show Takes32K; show Card32K; else say "- Streaming32K, Takes32K, Card32K: FAIL (couldn't make the card image)"; failed=1; fi
if [ $has_card32k = 1 ]; then show BounceTests; else say "- BounceTests: FAIL (no card image)"; failed=1; fi
show ShareSyncTests
show VoiceBenchTests
show UnitTests
if [ -z "${TOOLCHAIN:-}" ]; then show MemoryManagerTests; show SmallPointerTests; fi
show SectionReorder
say ""
say "Total $(( $(date +%s) - start )) s. Logs: $BUILD (configure.log, build.log, suite-<name>.txt)."
exit $failed
