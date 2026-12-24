#!/usr/bin/env bash
# Builds and runs the 303 voice's tests with plain g++ (no firmware, a few seconds). Output goes to $1 or a temp dir.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$(mktemp -d)}"
mkdir -p "$out"
gcc -std=gnu99 -O2 -ffp-contract=off -c "$here/open303/bass303.c" -o "$out/open303_bass303.o"
flags=(-std=c++20 -O2 -Wall -Wextra -ffp-contract=off)
g++ "${flags[@]}" "$here/bass303_tests.cpp" "$here/bass303_hosted.cpp" "$here/open303_hosted.cpp" "$out/open303_bass303.o" -o "$out/bass303_tests"
"$out/bass303_tests"
g++ "${flags[@]}" "$here/bass303_render.cpp" "$here/bass303_hosted.cpp" "$here/open303_hosted.cpp" "$out/open303_bass303.o" -o "$out/bass303_render"
echo "renderer: $out/bass303_render <out.wav>"
