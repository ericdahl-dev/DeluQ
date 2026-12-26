#!/usr/bin/env bash
# Builds and runs M24's tests with plain g++ (no firmware, under a minute). Output goes to $1 or a temp dir.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$(mktemp -d)}"
mkdir -p "$out"
flags=(-std=c++20 -O2 -ffp-contract=off -isystem "$here/..") # the models are another's code: its warnings aren't ours
find "$here/models" -name '*.cc' | sort | xargs -P 4 -I{} sh -c \
	'cxx="$1"; shift; o="$1/$(basename "$2" .cc).o"; [ "$o" -nt "$2" ] || exec $cxx -w -std=c++20 -O2 -ffp-contract=off -I"$3" -c "$2" -o "$o"' \
	_ "${CXX:-g++}" "$out" {} "$here/.."
ours=("$here/m24_tests.cpp" "$here/m24_hosted.cpp" "$here/m24_voice.cpp")
"${CXX:-g++}" "${flags[@]}" -Wall -Wextra -Wno-mismatched-new-delete "${ours[@]}" "$out"/*.o -o "$out/m24_tests"
"$out/m24_tests"
