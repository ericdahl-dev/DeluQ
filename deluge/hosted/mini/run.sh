#!/usr/bin/env bash
# Builds and runs the MINI voice's tests with plain g++ (no firmware, a few seconds). Output goes to $1 or a temp dir.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$(mktemp -d)}"
mkdir -p "$out"
flags=(-std=c++20 -O2 -Wall -Wextra -ffp-contract=off)
g++ "${flags[@]}" "$here/mini_tests.cpp" "$here/mini_hosted.cpp" -o "$out/mini_tests"
"$out/mini_tests"
g++ "${flags[@]}" "$here/mini_render.cpp" "$here/mini_hosted.cpp" -o "$out/mini_render"
echo "renderer: $out/mini_render <out.wav> | --hash | --bench <seconds>"
