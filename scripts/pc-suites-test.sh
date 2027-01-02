#!/bin/sh
# Checks pc-suites.sh with stand-ins for cmake, ninja, ccache, mkfs.fat and mcopy on PATH (nothing is built; the ninja
# stand-in writes stand-in suites that log how they were run):
# - the compiler cache: with CCACHE_DIR set, CMake gets ccache as its C and C++ compiler launcher, the counters are
#   zeroed first, and the summary gets a hit-rate line; with it unset, none of that. A run that compiled nothing (the
#   qemu step, say, where everything is already built) gets no hit-rate line, not "0 of 0".
# - the armhf cross build: with TOOLCHAIN set, CMake gets it as its toolchain file, and the board's
#   optimization (cross/board-build.cmake, as suites-run.sh builds for the board), the build folder defaults to deluge/build-armhf, RenderSpike runs (one voice, into a WAV), and with
#   RUN=0 nothing runs.
# - SectionReorder (deluge/tests/section_reorder, a plain executable, not CppUTest): built and run on the PC and under
#   qemu; its "Passed N ..." line is its count line, and a run that fails, or passes without that line, is a FAIL.
# - HeadlessTests in parts: together they run each test once, and a test lost between them fails the run.
# - HeadlessTests' parts run shuffled (CppUTest's -s), all with one seed that is new for each run, set by HEADLESS_SEED to
#   repeat a run, and named in the summary with the command that repeats it, in a failed part's lines too. Shuffling adds
#   no run: the same parts, the other runs not shuffled.
# - Five runs at a time, never more, and the next starts as soon as one ends; each run that writes to a card image has its own.
# - A run that hangs is stopped at its time limit, and the summary names the test it was in, and for how long.
# - HALF=1 and HALF=2 run, between them, what a whole run does, each thing once; each shows its own only. CI's qemu runs are
#   halved so, and the required check, armhf-cross, passes only if both halves did.
# Needs only sh.
# Usage: scripts/pc-suites-test.sh
cd "$(dirname "$0")" || exit 1
PC=$PWD/pc-suites.sh
# The suites' executables the stand-in ninja writes, under the build folder: suites.txt's, but SectionReorder's, which isn't CppUTest.
EXES=$(echo $(awk '$1 !~ /^#/ && NF && $5 ~ /^(run|run32)$/ && $1 != "SectionReorder" { print $3 }' "$PWD/../suites.txt"))
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir "$T/bin"
# Stand-ins: cmake and ccache log their arguments; ccache --print-stats prints 3 hits of 4 (or $T/ccache.stats, if
# there); mkfs.fat and mcopy do nothing.
# cmake also does FetchContent's part: argon is put in <build>/_deps/argon-src unless its source folder is given.
cat > "$T/bin/cmake" << EOF
#!/bin/sh
echo "\$*" >> "$T/cmake.args"
case "\$*" in *FETCHCONTENT_SOURCE_DIR_ARGON=*) exit 0 ;; esac
while [ "\$1" != -B ]; do shift; done
mkdir -p "\$2/_deps/argon-src" && echo argon > "\$2/_deps/argon-src/argon.hpp"
EOF
# ninja -C <build> ...: logs its arguments, and writes each suite as a stand-in that logs its name, RENDER_VOICES and
# arguments, and passes. section_reorder_tests prints its own line ("Passed N ..."), or $T/reorder.out and its exit
# status $T/reorder.rc, if there.
cat > "$T/bin/ninja" << EOF
#!/bin/sh
echo "\$*" >> "$T/ninja.args"
for e in $EXES; do
	mkdir -p "\$2/\${e%/*}"
	printf '#!/bin/sh\\necho "%s voices=\$RENDER_VOICES card=\$HEADLESS_CARD \$*" >> "%s/runs"\\n[ ! -e "%s/slow" ] || { echo "begin \$HEADLESS_CARD" >> "%s/spans"; sleep 0.3; echo end >> "%s/spans"; }\\necho "OK (1 tests, 1 ran)"\\n' "\${e##*/}" "$T" "$T" "$T" "$T" \\
		> "\$2/\$e"
	chmod +x "\$2/\$e"
done
mkdir -p "\$2/section_reorder"
printf '#!/bin/sh\\necho "section_reorder_tests \$*" >> "%s/runs"\\nif [ -f "%s/reorder.out" ]; then cat "%s/reorder.out"; exit \$(cat "%s/reorder.rc"); fi\\necho "Passed 266112 confirmed-placement scenarios, repeated undo/redo and successive moves"\\n' \\
	"$T" "$T" "$T" "$T" > "\$2/section_reorder/section_reorder_tests"
chmod +x "\$2/section_reorder/section_reorder_tests"
cp "$T/headless" "\$2/unit/headless/HeadlessTests"
EOF
# The stand-in HeadlessTests: its tests are $T/tests' lines (Group.Name). -lg and -ln list them as CppUTest does; a run
# logs its arguments, and each test it runs in $T/headless-ran, by CppUTest's rules for -sg and -xn. A test named
# Group.Fails fails; $T/lose holds a group it leaves out unasked.
cat > "$T/headless" << EOF
#!/bin/sh
case "\$1" in
-lg) cut -d. -f1 "$T/tests" | sort -u | tr '\n' ' '; echo; exit 0 ;;
-ln) tr '\n' ' ' < "$T/tests"; echo; exit 0 ;;
esac
echo "HeadlessTests card=\$HEADLESS_CARD \$*" >> "$T/runs"
if [ -e "$T/slow" ]; then echo "begin \$HEADLESS_CARD" >> "$T/spans"; sleep 0.3; echo end >> "$T/spans"; fi
sg=""; xn=""
while [ \$# -gt 0 ]; do case "\$1" in -sg) sg="\$sg \$2"; shift ;; -xn) xn=\$2; shift ;; esac; shift; done
n=0; bad=0
while IFS=. read -r g t; do
	case " \$sg " in *" \$g "*) ;; *) [ -z "\$sg" ] || continue ;; esac
	[ -z "\$xn" ] || case "\$t" in *"\$xn"*) continue ;; esac
	[ "\$g" != "\$(cat "$T/lose" 2> /dev/null)" ] || continue
	echo "\$g.\$t" >> "$T/headless-ran"; n=\$((n + 1))
	echo "TEST(\$g, \$t)"
	[ "\$t" != Hangs ] || exec sleep 30
	[ "\$t" != Fails ] || { bad=1; echo "x.cpp:1: error: Failure in TEST(\$g, \$t)"; }
done < "$T/tests"
all=\$(grep -c . "$T/tests")
if [ \$bad = 0 ]; then echo "OK (\$all tests, \$n ran, 9 checks, 0 ignored, 1 ms)"
else echo "Errors (1 failures, \$all tests, \$n ran, 9 checks, 0 ignored, 1 ms)"; exit 1; fi
EOF
chmod +x "$T/headless"
cat > "$T/tests" << 'EOF'
ScrollCommand.One
ScrollCommand.Two
SettingsRestart.One
ShareSyncEngine.One
SampleStreaming.One
PopupDisplay.One
HeadlessTime.One
AGroupNobodyNamed.One
EOF
printf '#!/bin/sh\nexit 0\n' > "$T/bin/mkfs.fat"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/mcopy"
cat > "$T/bin/ccache" << EOF
#!/bin/sh
echo "\$*" >> "$T/ccache.args"
if [ "\$1" = --print-stats ]; then
	if [ -f "$T/ccache.stats" ]; then cat "$T/ccache.stats"
	else printf 'direct_cache_hit\t2\npreprocessed_cache_hit\t1\ncache_miss\t1\n'; fi
fi
exit 0
EOF
chmod +x "$T/bin/"*

# pc <case>: runs pc-suites.sh with the stand-ins, in a fresh build folder ($T/<case>); the summary in $T/<case>/summary.md.
pc() { rm -f "$T/cmake.args" "$T/ccache.args" "$T/runs" "$T/ninja.args" "$T/headless-ran"; BUILD="$T/$1" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1; }

# check <case> <condition...>: PASS if the condition (a shell command) holds.
check() {
	c=$1; shift
	if eval "$*"; then echo "PASS $c"; else echo "FAIL $c: $*"; failed=1; fi
}

unset CCACHE_DIR
pc plain
check pc-not-the-board-build '! grep -q board-build "$T/cmake.args"'
check no-cache-no-launcher '! grep -q LAUNCHER "$T/cmake.args"'
check no-cache-no-ccache-calls '[ ! -e "$T/ccache.args" ]'
check no-cache-no-summary-line '! grep -q ccache "$T/plain/summary.md"'

# Debug info for a readable failure, not for a debugger: most of the compiler cache would be debug info.
check light-debug-info 'grep -q -- "-DDELUGE_HOST_DEBUG_INFO=-g1" "$T/cmake.args"'
DEBUG_INFO=-ggdb3 pc debugger
check debug-info-for-a-debugger 'grep -q -- "-DDELUGE_HOST_DEBUG_INFO=-ggdb3" "$T/cmake.args"'

CCACHE_DIR=$T/cache pc cached
check cache-c-launcher 'grep -q -- "-DCMAKE_C_COMPILER_LAUNCHER=ccache" "$T/cmake.args"'
check cache-cxx-launcher 'grep -q -- "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache" "$T/cmake.args"'
check cache-zeroed-first '[ "$(head -1 "$T/ccache.args")" = -z ]'
check cache-hit-rate-in-summary 'grep -q "^- ccache: 3 of 4 compiles from the cache (75%)" "$T/cached/summary.md"'

# Nothing compiled (everything already built): no "0 of 0" line.
printf 'direct_cache_hit\t0\npreprocessed_cache_hit\t0\ncache_miss\t0\n' > "$T/ccache.stats"
CCACHE_DIR=$T/cache pc cached-nothing-compiled
rm -f "$T/ccache.stats"
check cache-nothing-compiled-no-summary-line '! grep -q ccache "$T/cached-nothing-compiled/summary.md"'

# FetchContent's sources: the compiler sees them at the same path whether this run fetched them or found them in PC_DEPS,
# or no compile would hit a cache filled the other way (their include paths are part of ccache's key).
mkdir "$T/deps"
PC_DEPS=$T/deps pc deps-fetched
check deps-fetched-kept '[ "$(cat "$T/deps/argon-src/argon.hpp")" = argon ]'
sed -n '$s|deps-fetched|BUILD|gp' "$T/cmake.args" > "$T/fetched.last"
check deps-fetched-used-from-pc-deps 'grep -q -- "-DFETCHCONTENT_SOURCE_DIR_ARGON=$T/deps/argon-src" "$T/fetched.last"'
PC_DEPS=$T/deps pc deps-found
sed 's|deps-found|BUILD|g' "$T/cmake.args" > "$T/found.all"
check deps-found-configures-the-same 'cmp -s "$T/fetched.last" "$T/found.all"'
# A PC_DEPS that can't be written (mounted read-only, say): the build's own copy is used, as with none.
chmod a-w "$T/deps" && rm -rf "$T/ro" && mkdir "$T/ro" && chmod a-w "$T/ro"
PC_DEPS=$T/ro pc deps-read-only
check deps-read-only-still-builds 'grep -q "^- Build: PASS" "$T/deps-read-only/summary.md"'
chmod u+w "$T/deps" "$T/ro"

unset CCACHE_DIR
pc pc
check pc-no-toolchain '! grep -q TOOLCHAIN_FILE "$T/cmake.args"'
check pc-renderspike-not-run '! grep -q RenderSpike "$T/runs"'
# (They run at once, so in any order; HeadlessTests is its three parts, Streaming32K, Takes32K and Card32K.)
check pc-runs-the-rest '[ "$(cut -d" " -f1 "$T/runs" | LC_ALL=C sort | tr "\n" " ")" = "BounceTests HeadlessTests HeadlessTests HeadlessTests HeadlessTests HeadlessTests HeadlessTests InstrumentTests MemoryManagerTests ParameterTests ShareSyncTests SmallPointerTests SurfaceTests UnitTests VoiceBenchTests section_reorder_tests " ]'
check summary-in-the-same-order '[ "$(sed -nE "s/^- ([A-Za-z0-9-]+): .*/\1/p" "$T/pc/summary.md" | tr "\n" " ")" = "Build SurfaceTests ParameterTests InstrumentTests RenderSpike HeadlessTests HeadlessTests-1 HeadlessTests-2 HeadlessTests-3 Streaming32K Takes32K Card32K BounceTests ShareSyncTests VoiceBenchTests UnitTests MemoryManagerTests SmallPointerTests SectionReorder " ]'

# HeadlessTests' parts: each test runs once between them (SampleStreaming's again as Streaming32K),
# a group no part names among them, and each part has a card image of its own.
check parts-run-each-test-once '[ "$(grep -v "^SampleStreaming" "$T/headless-ran" | sort)" = "$(grep -v "^SampleStreaming" "$T/tests" | sort)" ]'
check parts-and-32k-run-streaming '[ "$(grep -c "^SampleStreaming" "$T/headless-ran")" = 2 ]'
check parts-say-all-ran 'grep -q "^- HeadlessTests: PASS, all 8 tests ran, in 3 parts" "$T/pc/summary.md"'
check parts-own-cards '[ "$(grep -o "^HeadlessTests card=[^ ]*" "$T/runs" | sort -u | wc -l)" = 6 ]'
# So have the runs on the 32 KiB cards: they run beside each other.
check card32k-runs-own-cards '[ "$(grep -o "card=[^ ]*card32k[^ ]*" "$T/runs" | sort -u | wc -l)" = 4 ]'
# Five at once: never more, and the long ones first: the three longest runs on the 32 KiB cards start together, not one
# after another (that was half of a CI job, with the CPUs nearly idle).
: > "$T/slow"; : > "$T/spans"
pc five
rm -f "$T/slow"
check five-at-once '[ "$(awk "/begin/ { n++ } /end/ { n-- } n > m { m = n } END { print m }" "$T/spans")" = 5 ]'
check long-runs-start-together '[ "$(grep begin "$T/spans" | head -5 | grep -c card32k)" = 3 ]'
check five-at-once-same-runs '[ "$(grep -c begin "$T/spans")" = "$(($(wc -l < "$T/runs") - 1))" ]'
pc pc
# Shuffled: the parts (their own card images, card-1 to card-3) all run with -s and one seed, the runs on the 32 KiB cards
# not, and no run is added. The seed is new for each run, and HEADLESS_SEED sets it. Seeds are as CppUTest takes them
# (a number above 0); anything else stops the run before it builds.
seeds() { grep -E '^HeadlessTests card=[^ ]*/card-[123]\.img ' "$T/runs" | sed -nE 's/.* -s ([0-9]+)( .*)?$/\1/p' | sort -u; }
check parts-shuffled '[ "$(grep -cE "^HeadlessTests card=[^ ]*/card-[123]\.img .* -s [0-9]+( |\$)" "$T/runs")" = 3 ]'
check parts-share-one-seed '[ "$(seeds | wc -l)" = 1 ]'
check other-runs-not-shuffled '! grep -E "card32k" "$T/runs" | grep -q -- " -s [0-9]"'
check shuffling-adds-no-run '[ "$(grep -c "^HeadlessTests" "$T/runs")" = 6 ]'
first=$(seeds)
pc again
check seed-new-each-run '[ -n "$(seeds)" ] && [ "$(seeds)" != "$first" ]'
check seed-in-summary 'grep -q "shuffled.* seed $first\\b" "$T/pc/summary.md" && grep -q "HEADLESS_SEED=$first sh scripts/pc-suites.sh" "$T/pc/summary.md"'
HEADLESS_SEED=4242 pc seeded
check seed-from-environment '[ "$(seeds)" = 4242 ]'
check seed-from-environment-in-summary 'grep -q "seed 4242" "$T/seeded/summary.md" && grep -q "HEADLESS_SEED=4242 sh scripts/pc-suites.sh" "$T/seeded/summary.md"'
check seed-parts-still-each-test-once '[ "$(grep -v "^SampleStreaming" "$T/headless-ran" | sort)" = "$(grep -v "^SampleStreaming" "$T/tests" | sort)" ]'
# The largest seed has ten digits, as about half of the random ones do: the command in the summary must take them back.
HEADLESS_SEED=2147483647 pc largest
check seed-of-ten-digits '[ "$(seeds)" = 2147483647 ]'
for bad in abc 0 -5 12.5 2147483648 99999999999; do
	check "bad-seed-$bad-stops-the-run" '! HEADLESS_SEED=$bad BUILD="$T/badseed" PATH="$T/bin:$PATH" sh "$PC" > "$T/badseed.out" 2>&1 && grep -q "HEADLESS_SEED" "$T/badseed.out"'
done
echo PopupDisplay > "$T/lose"
check a-lost-test-fails '! BUILD="$T/lost" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1'
check a-lost-test-in-summary 'grep -q "^- HeadlessTests: FAIL: its parts ran 7 tests, and it has 8 to run" "$T/lost/summary.md"'
rm -f "$T/lose"
cp "$T/tests" "$T/tests.good"; echo ScrollCommand.Fails >> "$T/tests"
check a-failing-part-fails '! HEADLESS_SEED=777 BUILD="$T/part-fails" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1'
check a-failing-part-in-summary 'grep -q "^- HeadlessTests-1: FAIL (exit 1)" "$T/part-fails/summary.md" &&
	grep -q "Failure in TEST(ScrollCommand, Fails)" "$T/part-fails/summary.md" &&
	grep -q "^- HeadlessTests-2: PASS" "$T/part-fails/summary.md"'
# A failed part names its seed, and the command that runs it again.
check a-failing-part-names-seed-and-command 'grep -q "seed 777" "$T/part-fails/summary.md" &&
	grep -q "Repeat: HEADLESS_SEED=777 sh scripts/pc-suites.sh" "$T/part-fails/summary.md"'
cp "$T/tests.good" "$T/tests"; echo ScrollCommand.Hangs >> "$T/tests"
check a-hang-fails '! LIMIT=1 BUILD="$T/hangs" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1'
check a-hang-names-its-test 'grep -q "Stopped at its limit of 1 s, in TEST(ScrollCommand, Hangs)" "$T/hangs/summary.md"'
# The stand-in's other tests print no time of their own, so all of the second was the one that hung.
check a-hang-says-how-long 'grep -q "in TEST(ScrollCommand, Hangs), for the last 1 s" "$T/hangs/summary.md"'
: > "$T/tests"
check no-list-fails '! BUILD="$T/no-list" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1'
mv "$T/tests.good" "$T/tests"
check pc-streaming-again-on-32k-clusters 'grep -q "^HeadlessTests .*-sg SampleStreaming" "$T/runs"'
# Every group with a test that skips itself on small clusters runs on the 32 KiB card, but Stress.
check pc-no-group-only-skips 'cat "$T/runs" | grep "card32k" > "$T/on32k"; for g in $(grep -l "noRealCard()" ../deluge/tests/unit/headless/*_tests.cpp |
	xargs sed -nE "s/^TEST_GROUP\(([A-Za-z0-9_]+)\).*/\1/p"); do [ $g = Stress ] || grep -q -- "-sg $g\( \|\$\)" "$T/on32k" || exit 1; done'

# SectionReorder: built, run, its own line as its count line.
check run32-built-on-a-pc 'grep -q " MemoryManagerTests SmallPointerTests" "$T/ninja.args"'
check reorder-built 'grep -q " section_reorder_tests" "$T/ninja.args"'
# The engine service's program (drxaap06) is built with the suites, so a break in it stops CI; it is not run.
check deluq-built 'grep -q " deluq" "$T/ninja.args"'
check deluq-bounce-built 'grep -q " deluq-bounce" "$T/ninja.args"'
check voicebench-built 'grep -q " VoiceBench" "$T/ninja.args"'
check reorder-pass 'grep -q "^- SectionReorder: PASS \`Passed 266112 confirmed-placement scenarios" "$T/pc/summary.md"'
printf 'section 3 armed 7: undo left the wrong order\n' > "$T/reorder.out"; echo 1 > "$T/reorder.rc"
check reorder-failure-fails '! BUILD="$T/reorder-fails" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1'
check reorder-failure-in-summary 'grep -q "^- SectionReorder: FAIL (exit 1)" "$T/reorder-fails/summary.md" &&
	grep -q "undo left the wrong order" "$T/reorder-fails/summary.md"'
# Exit 0 without its "Passed" line (it stopped early, say) is no pass.
: > "$T/reorder.out"; echo 0 > "$T/reorder.rc"
check reorder-no-line-fails '! BUILD="$T/reorder-silent" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1'
rm -f "$T/reorder.out" "$T/reorder.rc"

TOOLCHAIN=/src/cross/armhf.cmake pc armhf
check armhf-toolchain 'grep -q -- "-DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake" "$T/cmake.args"'
# The armhf run keeps the usual order: under qemu it is there for the ARM build, and a shuffled one failed in CI in ways the
# same seed didn't repeat. HEADLESS_SEED shuffles it all the same.
check armhf-not-shuffled '[ "$(grep -cE "^HeadlessTests card=[^ ]*/card-[123]\.img " "$T/runs")" = 3 ] && [ -z "$(seeds)" ]'
check armhf-says-usual-order 'grep -q "in their usual order" "$T/armhf/summary.md" && ! grep -qi "seed [0-9]" "$T/armhf/summary.md"'
HEADLESS_SEED=4242 TOOLCHAIN=/src/cross/armhf.cmake pc armhf-seeded
check armhf-shuffled-when-asked '[ "$(seeds)" = 4242 ] && grep -q "HEADLESS_SEED=4242 TOOLCHAIN=/src/cross/armhf.cmake sh" "$T/armhf-seeded/summary.md"'
TOOLCHAIN=/src/cross/armhf.cmake pc armhf
# The allocator's tests (run32) are 32-bit x86 only: ARM's CMake has no such targets.
check armhf-leaves-out-run32 '! grep -qE "MemoryManagerTests|SmallPointerTests" "$T/ninja.args" "$T/runs" "$T/armhf/summary.md"'
check armhf-board-build 'grep -q -- "-C cross/board-build.cmake" "$T/cmake.args"'
check armhf-header 'head -1 "$T/armhf/summary.md" | grep -q "armhf"'
check armhf-renderspike-runs 'grep -q "^RenderSpike voices=1 " "$T/runs"'
check armhf-renderspike-pass 'grep -q "^- RenderSpike: PASS" "$T/armhf/summary.md"'
check armhf-runs-all-ten '[ "$(cut -d" " -f1 "$T/runs" | LC_ALL=C sort -u | tr "\n" " ")" = "BounceTests HeadlessTests InstrumentTests ParameterTests RenderSpike ShareSyncTests SurfaceTests UnitTests VoiceBenchTests section_reorder_tests " ]'

# In halves, as CI runs it: together what the whole runs, no more and no less. Suites and parts by name and arguments.
ran() { sed -E 's/card=[^ ]*//; s/ -s [0-9]+//' "$T/runs" | LC_ALL=C sort; }
named() { sed -nE 's/^- ([A-Za-z0-9-]+): .*/\1/p' "$T/$1/summary.md" | grep -vx Build | LC_ALL=C sort; }
for tc in "" /src/cross/armhf.cmake; do
	n=half${tc:+-armhf}
	TOOLCHAIN=$tc pc $n-whole; ran > "$T/whole.runs"; named $n-whole > "$T/whole.names"
	HALF=1 TOOLCHAIN=$tc pc $n-1; rc1=$?; ran > "$T/1.runs"
	HALF=2 TOOLCHAIN=$tc pc $n-2; rc2=$?; ran > "$T/2.runs"
	# The stand-in has no tests for Takes32K and Card32K to run, which is a FAIL: the first half's, and not the second's.
	check $n-a-failure-is-its-own-halfs '[ $rc1 != 0 ] && [ $rc2 = 0 ] && grep -q "^- Takes32K: FAIL" "$T/$n-1/summary.md"'
	check $n-both-run-some '[ "$(wc -l < "$T/1.runs")" -gt 3 ] && [ "$(wc -l < "$T/2.runs")" -gt 3 ]'
	check $n-same-runs 'cat "$T/1.runs" "$T/2.runs" | LC_ALL=C sort | cmp - "$T/whole.runs"'
	check $n-same-names '{ named $n-1; named $n-2; } | LC_ALL=C sort | cmp - "$T/whole.names"'
done
check half-must-be-1-or-2 '! HALF=3 BUILD="$T/half-bad" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1'
AW=$PWD/../.github/workflows/armhf-cross.yml
check workflow-runs-both-halves 'grep -q "half: \[1, 2\]" "$AW" && grep -q -e "-e HALF=" "$AW"'
# The required check must fail unless both halves passed: a job that is skipped counts as passed.
last() { sed -n "/^  $1:/,\$p" "$(dirname "$AW")/$1.yml"; }
check workflow-armhf-cross-needs-the-halves 'last armhf-cross > "$T/last"; grep -q "needs: armhf-half" "$T/last" &&
	grep -q "if: always()" "$T/last" && grep -qF "needs.armhf-half.result" "$T/last"'
check workflow-pc-suites-needs-both 'last pc-suites > "$T/last"; grep -qF "needs: [pc-checks, pc-build]" "$T/last" &&
	grep -q "if: always()" "$T/last" && grep -qF "needs.pc-checks.result" "$T/last" && grep -qF "needs.pc-build.result" "$T/last"'

TOOLCHAIN=/src/cross/armhf.cmake RUN=0 pc armhf-build-only
check build-only-runs-nothing '[ ! -e "$T/runs" ]'
check build-only-says-built '[ "$(grep -c ": BUILT, not run" "$T/armhf-build-only/summary.md")" = 10 ]'
check build-only-passes 'TOOLCHAIN=/src/cross/armhf.cmake RUN=0 BUILD="$T/again" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1'

# The build folder's default, from the repository's root: run on a copy of the script so nothing lands in the checkout.
mkdir -p "$T/repo/scripts" && cp "$PC" "$T/repo/scripts/"
(unset BUILD; cd "$T" && TOOLCHAIN=x RUN=0 PATH="$T/bin:$PATH" sh repo/scripts/pc-suites.sh > /dev/null 2>&1)
check armhf-default-build-folder '[ -f "$T/repo/deluge/build-armhf/summary.md" ]'

# The workflow (ADR 0006): engine-patches-test.sh runs with the other scripts' tests, and engine-patches.sh check runs
# against a blobless, depth-1 fetch of upstream at UPSTREAM, both before the build.
W=$PWD/../.github/workflows/pc-suites.yml
line() { grep -n -m1 -e "$1" "$W" | cut -d: -f1; }
check workflow-runs-engine-patches-test 'sed -n "/name: Scripts. tests/,/^ *- /p" "$W" | grep -q "sh scripts/engine-patches-test.sh"'
check workflow-runs-engine-patch-check '[ -n "$(line "engine-patches.sh check")" ] &&
	[ "$(line "engine-patches.sh check")" -lt "$(line "name: Build the deluge-host image")" ] &&
	grep -q -- "--depth=1 --filter=blob:none" "$W" && grep -q "cat UPSTREAM" "$W"'

# Checks that no workflow ran until 2026-12-26 (Dex fcf8cb8r): the hosted engines' own tests, the design rules' tests, and
# the armhf scripts' exit codes.
check workflow-runs-hosted-armhf-test 'sed -n "/name: Scripts. tests/,/^ *- /p" "$W" | grep -q "sh scripts/hosted-armhf-test.sh"'
check workflow-runs-the-design-tests 'sed -n "/name: Scripts. tests/,/^ *- /p" "$W" | grep -q "docs/ux" &&
	sed -n "/name: Scripts. tests/,/^ *- /p" "$W" | grep -q "scripts/hdmi_grab_test.py"'
check workflow-runs-hosted-engines-tests 'grep -q "sh scripts/hosted-tests.sh" "$W"'

exit $failed
