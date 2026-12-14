#!/bin/sh
# ThreadTests (deluge/tests/threads): the host layer's threads built with ThreadSanitizer, 64-bit. Fails on any data
# race TSan reports outside deluge/tests/threads/tsan.supp, or any failing test.
# Runs inside deluge-host (cross/Dockerfile.host). On the devvm, from a checkout:
#   ssh devvm-deluge-port-spike "cd $PWD && docker run --rm --security-opt seccomp=unconfined -u \$(id -u):\$(id -g) \
#     -e HOME=/tmp -v \$PWD:/src -w /src deluge-host sh scripts/thread-tests.sh"
# seccomp=unconfined: TSan's runtime wants address space layout randomization off (setarch -R, the personality call,
# which Docker's default seccomp profile refuses), or it stops with "unexpected memory mapping" on kernels that
# randomize with more bits (vm.mmap_rnd_bits 32). The other way is the host's sysctl vm.mmap_rnd_bits=28.
# Env: BUILD (build folder, default deluge/build-tsan), PC_DEPS (a folder of FetchContent sources, <name>-src, as for
#   pc-suites.sh), JOBS (default: every CPU). Arguments go to the test runner (e.g. -sg DisplayThread, -v).
# Exit status: 0 if it built, every test passed and TSan reported nothing.
cd "$(dirname "$0")/.." || exit 2
BUILD=${BUILD:-deluge/build-tsan}
mkdir -p "$BUILD" && BUILD=$(cd "$BUILD" && pwd) || exit 2
deps=""
if [ -n "${PC_DEPS:-}" ]; then
	for d in "$PC_DEPS"/*-src; do
		[ -d "$d" ] || continue
		n=$(basename "$d" -src | tr a-z A-Z)
		deps="$deps -DFETCHCONTENT_SOURCE_DIR_$n=$d"
	done
fi
cmake -S deluge/tests/threads -B "$BUILD" -G Ninja $deps > "$BUILD/configure.log" 2>&1 || { tail -20 "$BUILD/configure.log"; exit 2; }
cmake --build "$BUILD" -j "${JOBS:-$(nproc)}" > "$BUILD/build.log" 2>&1 || { grep -E "error|FAILED" "$BUILD/build.log" | head -30; exit 2; }
# halt_on_error: the first race stops the run, its report the last thing printed. exitcode 66: TSan's, told apart from
# a failing test's 1.
export TSAN_OPTIONS="suppressions=$PWD/deluge/tests/threads/tsan.supp halt_on_error=1 exitcode=66 second_deadlock_stack=1 ${TSAN_OPTIONS:-}"
run="$BUILD/ThreadTests"
if setarch "$(uname -m)" -R true 2> /dev/null; then run="setarch $(uname -m) -R $run"
else echo "(setarch -R refused: running with address randomization on; TSan may stop at an unexpected memory mapping)"; fi
$run "$@"
status=$?
case $status in
	0) echo "ThreadTests: PASS (no data race reported)" ;;
	66) echo "ThreadTests: FAIL (ThreadSanitizer reported a data race, above)" ;;
	*) echo "ThreadTests: FAIL (exit $status)" ;;
esac
exit $status
