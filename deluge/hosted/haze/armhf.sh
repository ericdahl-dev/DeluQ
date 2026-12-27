#!/usr/bin/env bash
# Inside the deluge-cross image, at the repo's root: HAZE's tests and its cost counter built for armhf with the board's flags
# (cross/board-build.cmake: -O3 -mtune=cortex-a53); the tests run under qemu-user, where the pinned hash has to be a PC's.
# With "count" it then counts the instructions of each block of 32 frames, and says the mean and the most. "build" builds only,
# "run" and "count-only" build nothing: for a machine whose qemu isn't in the image (QEMU names it).
set -euo pipefail
here=deluge/hosted/haze
out=deluge/build-haze-armhf
mkdir -p "$out"
qemu=${QEMU:-qemu-arm}
what=${1:-run-built}
case $what in run | count-only) ;; *)
flags="-std=c++20 -O3 -mtune=cortex-a53 -ffp-contract=off -static -isystem deluge/hosted"
ours="$here/haze.cpp $here/haze_texture.cpp $here/haze_values.cpp deluge/hosted/m24/models/stmlib/dsp/units.cc"
# shellcheck disable=SC2086
arm-linux-gnueabihf-g++ $flags -Wno-mismatched-new-delete $here/haze_tests.cpp $ours -o $out/haze_tests
# shellcheck disable=SC2086
arm-linux-gnueabihf-g++ $flags $here/haze_count.cpp $ours -o $out/haze_count
arm-linux-gnueabihf-nm $out/haze_count | awk '$3 == "haze_mark" { print $1 }' >$out/mark
;;
esac
[ "$what" != build ] || exit 0
[ "$what" = count-only ] || "$qemu" $out/haze_tests
case $what in count | count-only) ;; *) exit 0 ;; esac
mark=$(printf '%016x' "0x$(cat $out/mark)")
for what in "granular 50" "granular 100" "delay 0" "granular 100 frozen" "delay 0 frozen"; do
	# shellcheck disable=SC2086
	set -- $what
	rm -f $out/trace
	mkfifo $out/trace
	awk -v mark="$mark" -v what="$what" '
		index($0, "/" mark "/") { if (seen) { n++; sum += lines; if (lines > most) most = lines }; seen = 1; lines = 0; next }
		/^Trace/ { lines++ }
		END { printf "%-20s %4d blocks, mean %6d instructions, most %6d (%.2f), %.1f million a second\n",
			what, n, sum / n, most, most * n / sum, sum / n * 44100 / 32 / 1000000 }' $out/trace &
	"$qemu" -one-insn-per-tb -d exec,nochain -D $out/trace $out/haze_count "$1" "$2" 60 ${3:-} >/dev/null
	wait
done
rm -f $out/trace
