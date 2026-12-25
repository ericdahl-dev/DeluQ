#!/usr/bin/env bash
# Inside the deluge-cross image, at the repo's root: builds the MINI voice's tests and renderer for armhf with the
# board's flags (cross/board-build.cmake: -O3 -mtune=cortex-a53), runs them under qemu-user, and prints the hash of
# the 16-bar phrase to compare with a PC's (mini_render --hash).
set -euo pipefail
here=deluge/hosted/mini
out=deluge/build-mini-armhf
mkdir -p "$out"
flags=(-std=c++20 -O3 -mtune=cortex-a53 -ffp-contract=off -Wall -Wextra)
arm-linux-gnueabihf-g++ "${flags[@]}" $here/mini_tests.cpp $here/mini_hosted.cpp -o $out/mini_tests
arm-linux-gnueabihf-g++ "${flags[@]}" $here/mini_render.cpp $here/mini_hosted.cpp -o $out/mini_render
arm-linux-gnueabihf-g++ -v 2>&1 | tail -1
run() { if "$@" 2>/dev/null; then :; else qemu-arm -L /usr/arm-linux-gnueabihf "$@"; fi; }
run $out/mini_tests || echo "TESTS FAILED under qemu"
run $out/mini_render --hash
