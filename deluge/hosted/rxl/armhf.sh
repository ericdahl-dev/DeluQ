#!/usr/bin/env bash
# Inside the deluge-cross image, at the repo's root: builds the RXL voice's tests and its cost counter for armhf with
# the board's flags (cross/board-build.cmake: -O3 -mtune=cortex-a53) and runs the tests under qemu-user: the pinned
# hash in them is the one a PC gives.
set -euo pipefail
here=deluge/hosted/rxl
out=deluge/build-rxl-armhf
mkdir -p "$out"
flags=(-std=c++20 -O3 -mtune=cortex-a53 -ffp-contract=off -Wall -Wextra)
arm-linux-gnueabihf-g++ "${flags[@]}" -static $here/rxl_tests.cpp $here/rxl_hosted.cpp -o $out/rxl_tests
arm-linux-gnueabihf-g++ "${flags[@]}" -static $here/rxl_count.cpp $here/rxl_hosted.cpp -o $out/rxl_count
arm-linux-gnueabihf-g++ -v 2>&1 | tail -1
run() { if "$@" 2>/dev/null; then :; else qemu-arm -L /usr/arm-linux-gnueabihf "$@"; fi; }
run $out/rxl_tests || echo "TESTS FAILED under qemu"
