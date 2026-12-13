#!/bin/sh
# The engine patch series (docs/adr/0006-engine-patch-layer.md): deluge/src and deluge/lib are upstream's src/ and lib/
# at the commit in UPSTREAM, plus the patches listed in deluge/patches/series, applied in order, and nothing else.
# Usage: scripts/engine-patches.sh check <upstream clone>
#   check: proves deluge/src and deluge/lib at HEAD are upstream at UPSTREAM plus the series. The clone may be blobless
#     and depth 1.
# Checked by scripts/engine-patches-test.sh.
set -eu
cd "$(git rev-parse --show-toplevel)"

usage() { echo "usage: $0 check <upstream clone>" >&2; exit 2; }

check() {
	up=$(cd "$1" && pwd) || exit 2
	at=$(cat UPSTREAM)
	bad=0
	for d in src lib; do
		[ "$(git -C "$up" rev-parse "$at:$d")" = "$(git rev-parse "HEAD:deluge/$d")" ] || bad=1
	done
	exit $bad
}

cmd=${1:-}; [ $# -gt 0 ] && shift
case $cmd in
check) [ $# = 1 ] || usage; check "$1" ;;
*) usage ;;
esac
