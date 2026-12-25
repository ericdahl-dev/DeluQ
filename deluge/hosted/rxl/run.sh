#!/usr/bin/env bash
# Builds and runs the RXL voice's tests with plain g++ (no firmware, a few seconds). Output goes to $1 or a temp dir.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$(mktemp -d)}"
mkdir -p "$out"
flags=(-std=c++20 -O2 -Wall -Wextra -ffp-contract=off)
g++ "${flags[@]}" "$here/rxl_tests.cpp" "$here/rxl_hosted.cpp" -o "$out/rxl_tests"
"$out/rxl_tests"
