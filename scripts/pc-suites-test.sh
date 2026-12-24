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
# Needs only sh.
# Usage: scripts/pc-suites-test.sh
cd "$(dirname "$0")" || exit 1
PC=$PWD/pc-suites.sh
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
for e in unit/surface/SurfaceTests unit/parameters/ParameterTests unit/instruments/InstrumentTests \\
	unit/render_spike/RenderSpike unit/headless/HeadlessTests unit/share_sync/ShareSyncTests unit/bounce/BounceTests unit/bench/VoiceBenchTests; do
	mkdir -p "\$2/\${e%/*}"
	printf '#!/bin/sh\\necho "%s voices=\$RENDER_VOICES \$*" >> "%s/runs"\\necho "OK (1 tests, 1 ran)"\\n' "\${e##*/}" "$T" \\
		> "\$2/\$e"
	chmod +x "\$2/\$e"
done
mkdir -p "\$2/section_reorder"
printf '#!/bin/sh\\necho "section_reorder_tests \$*" >> "%s/runs"\\nif [ -f "%s/reorder.out" ]; then cat "%s/reorder.out"; exit \$(cat "%s/reorder.rc"); fi\\necho "Passed 266112 confirmed-placement scenarios, repeated undo/redo and successive moves"\\n' \\
	"$T" "$T" "$T" "$T" > "\$2/section_reorder/section_reorder_tests"
chmod +x "\$2/section_reorder/section_reorder_tests"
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
pc() { rm -f "$T/cmake.args" "$T/ccache.args" "$T/runs" "$T/ninja.args"; BUILD="$T/$1" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1; }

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
check pc-runs-the-rest '[ "$(cut -d" " -f1 "$T/runs" | tr "\n" " ")" = "SurfaceTests ParameterTests InstrumentTests HeadlessTests HeadlessTests BounceTests ShareSyncTests VoiceBenchTests section_reorder_tests " ]'
check pc-streaming-again-on-32k-clusters 'grep -q "^HeadlessTests .*-sg SampleStreaming" "$T/runs"'

# SectionReorder: built, run, its own line as its count line.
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
check armhf-board-build 'grep -q -- "-C cross/board-build.cmake" "$T/cmake.args"'
check armhf-header 'head -1 "$T/armhf/summary.md" | grep -q "armhf"'
check armhf-renderspike-runs 'grep -q "^RenderSpike voices=1 " "$T/runs"'
check armhf-renderspike-pass 'grep -q "^- RenderSpike: PASS" "$T/armhf/summary.md"'
check armhf-runs-all-nine '[ "$(cut -d" " -f1 "$T/runs" | tr "\n" " ")" = "SurfaceTests ParameterTests InstrumentTests RenderSpike HeadlessTests HeadlessTests BounceTests ShareSyncTests VoiceBenchTests section_reorder_tests " ]'

TOOLCHAIN=/src/cross/armhf.cmake RUN=0 pc armhf-build-only
check build-only-runs-nothing '[ ! -e "$T/runs" ]'
check build-only-says-built '[ "$(grep -c ": BUILT, not run" "$T/armhf-build-only/summary.md")" = 9 ]'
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

exit $failed
