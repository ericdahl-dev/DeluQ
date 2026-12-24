#!/usr/bin/env bash
# Inside the deluge-cross image, at the repo's root: builds the 303 voices' tests and renderer for armhf with the
# board's flags (cross/board-build.cmake: -O3 -mtune=cortex-a53), runs them under qemu-user, and leaves the samples
# of both voices in deluge/build-303-armhf/ to compare with a PC's (bass303_render --hash <folder>).
set -euo pipefail
here=deluge/hosted/bass303
out=deluge/build-303-armhf
mkdir -p "$out"
arm-linux-gnueabihf-gcc -std=gnu99 -O3 -mtune=cortex-a53 -ffp-contract=off -c $here/open303/bass303.c -o $out/bass303.o
flags=(-std=c++20 -O3 -mtune=cortex-a53 -ffp-contract=off -Wall -Wextra)
arm-linux-gnueabihf-g++ "${flags[@]}" $here/bass303_tests.cpp $here/bass303_hosted.cpp $here/open303_hosted.cpp $out/bass303.o -o $out/bass303_tests
arm-linux-gnueabihf-g++ "${flags[@]}" $here/bass303_render.cpp $here/bass303_hosted.cpp $here/open303_hosted.cpp $out/bass303.o -o $out/bass303_render
arm-linux-gnueabihf-g++ -v 2>&1 | tail -1
file $out/bass303_render | cut -c1-120 || true
run() { if "$@" 2>/dev/null; then :; else qemu-arm -L /usr/arm-linux-gnueabihf "$@"; fi; }
run $out/bass303_tests | grep -v 'full resonance, wave' || echo "TESTS FAILED under qemu"
run $out/bass303_render --hash $out
