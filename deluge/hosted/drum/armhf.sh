#!/usr/bin/env bash
# Inside the deluge-cross image, at the repo's root: builds the DRUM voice's tests and its cost counter for armhf with
# the board's flags (cross/board-build.cmake: -O3 -mtune=cortex-a53) and runs the tests under qemu-user: the pinned
# hash in them is the one a PC gives.
set -euo pipefail
here=deluge/hosted/drum
out=deluge/build-drum-armhf
mkdir -p "$out"
flags=(-std=c++20 -O3 -mtune=cortex-a53 -ffp-contract=off -Wall -Wextra)
arm-linux-gnueabihf-g++ "${flags[@]}" -static $here/drum_tests.cpp $here/drum_hosted.cpp -o $out/drum_tests
arm-linux-gnueabihf-g++ "${flags[@]}" -static $here/drum_count.cpp $here/drum_hosted.cpp -o $out/drum_count
arm-linux-gnueabihf-g++ -v 2>&1 | tail -1
run() { if "$@" 2>/dev/null; then :; else qemu-arm -L /usr/arm-linux-gnueabihf "$@"; fi; }
run $out/drum_tests || echo "TESTS FAILED under qemu"
