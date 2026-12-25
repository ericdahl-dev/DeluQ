#!/usr/bin/env bash
# Builds and runs the DRUM voice's tests with plain g++ (no firmware, a few seconds). Output goes to $1 or a temp dir.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$(mktemp -d)}"
mkdir -p "$out"
flags=(-std=c++20 -O2 -Wall -Wextra -ffp-contract=off)
g++ "${flags[@]}" "$here/drum_tests.cpp" "$here/drum_hosted.cpp" -o "$out/drum_tests"
"$out/drum_tests"
g++ "${flags[@]}" "$here/drum_beat.cpp" -o "$out/drum_beat"
echo "the listening clip's program: $out/drum_beat <out.f32> [solo]"
