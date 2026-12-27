#!/usr/bin/env bash
# Builds and runs HAZE's tests with plain g++ (no firmware, under a minute). Output goes to $1 or a temp dir. FLAGS adds to the
# compiler's: FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all" for the sanitizers.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$(mktemp -d)}"
mkdir -p "$out"
flags=(-std=c++20 -O2 -ffp-contract=off -Wall -Wextra -isystem "$here/..")
ours=("$here/haze.cpp" "$here/haze_texture.cpp" "$here/haze_values.cpp" "$here/../m24/models/stmlib/dsp/units.cc")
# shellcheck disable=SC2086
"${CXX:-g++}" "${flags[@]}" ${FLAGS:-} -Wno-mismatched-new-delete "$here/haze_tests.cpp" "${ours[@]}" -o "$out/haze_tests"
"$out/haze_tests"
