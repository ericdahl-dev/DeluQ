#!/bin/sh
# Checks pc-suites.sh's compiler cache wiring with stand-ins for cmake, ninja and ccache on PATH (nothing is built):
# with CCACHE_DIR set, CMake gets ccache as its C and C++ compiler launcher, the counters are zeroed first, and the
# summary gets a hit-rate line; with it unset, none of that. Needs only sh.
# Usage: scripts/pc-suites-test.sh
cd "$(dirname "$0")" || exit 1
PC=$PWD/pc-suites.sh
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir "$T/bin"
# Stand-ins: cmake and ccache log their arguments; ninja builds nothing; ccache --print-stats prints 3 hits of 4.
printf '#!/bin/sh\necho "$*" >> "%s/cmake.args"\n' "$T" > "$T/bin/cmake"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/ninja"
cat > "$T/bin/ccache" << EOF
#!/bin/sh
echo "\$*" >> "$T/ccache.args"
[ "\$1" = --print-stats ] && printf 'direct_cache_hit\t2\npreprocessed_cache_hit\t1\ncache_miss\t1\n'
exit 0
EOF
chmod +x "$T/bin/"*

# pc <case>: runs pc-suites.sh with the stand-ins, in a fresh build folder ($T/<case>); the summary in $T/<case>/summary.md.
pc() { rm -f "$T/cmake.args" "$T/ccache.args"; BUILD="$T/$1" PATH="$T/bin:$PATH" sh "$PC" > /dev/null 2>&1; }

# check <case> <condition...>: PASS if the condition (a shell command) holds.
check() {
	c=$1; shift
	if eval "$*"; then echo "PASS $c"; else echo "FAIL $c: $*"; failed=1; fi
}

unset CCACHE_DIR
pc plain
check no-cache-no-launcher '! grep -q LAUNCHER "$T/cmake.args"'
check no-cache-no-ccache-calls '[ ! -e "$T/ccache.args" ]'
check no-cache-no-summary-line '! grep -q ccache "$T/plain/summary.md"'

CCACHE_DIR=$T/cache pc cached
check cache-c-launcher 'grep -q -- "-DCMAKE_C_COMPILER_LAUNCHER=ccache" "$T/cmake.args"'
check cache-cxx-launcher 'grep -q -- "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache" "$T/cmake.args"'
check cache-zeroed-first '[ "$(head -1 "$T/ccache.args")" = -z ]'
check cache-hit-rate-in-summary 'grep -q "^- ccache: 3 of 4 compiles from the cache (75%)" "$T/cached/summary.md"'

exit $failed
