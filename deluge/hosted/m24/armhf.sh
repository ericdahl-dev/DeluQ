#!/usr/bin/env bash
# Inside the deluge-cross image, at the repo's root: builds M24's tests and its cost counter for armhf with the board's
# flags (cross/board-build.cmake: -O3 -mtune=cortex-a53) and runs the tests under qemu-user: the pinned hash in them is the
# one a PC gives.
set -euo pipefail
here=deluge/hosted/m24
out=deluge/build-m24-armhf
mkdir -p "$out"
flags="-std=c++20 -O3 -mtune=cortex-a53 -ffp-contract=off -Ideluge/hosted"
find $here/models -name '*.cc' | sort | xargs -P 3 -I{} sh -c \
	"arm-linux-gnueabihf-g++ -w $flags -c {} -o $out/\$(basename {} .cc).o"
for part in m24_hosted m24_voice; do
	arm-linux-gnueabihf-g++ -w $flags -c $here/$part.cpp -o $out/$part.o
done
arm-linux-gnueabihf-g++ -w $flags -static $here/m24_tests.cpp $out/*.o -o $out/m24_tests
arm-linux-gnueabihf-g++ -w $flags -static $here/m24_count.cpp $out/*.o -o $out/m24_count
arm-linux-gnueabihf-g++ -v 2>&1 | tail -1
run() { if "$@" 2>/dev/null; then :; else qemu-arm -L /usr/arm-linux-gnueabihf "$@"; fi; }
run $out/m24_tests || echo "TESTS FAILED under qemu"
