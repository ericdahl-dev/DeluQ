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

# scratch <upstream clone>: a temporary folder $T, and git pointed at a scratch object store there that also reads the
# harness's and the clone's objects, so trees from either can be compared and nothing is written to either.
scratch() {
	up=$(cd "$1" && pwd) || exit 2
	T=$(mktemp -d)
	trap 'rm -rf "$T"' EXIT
	mkdir "$T/objects"
	here_objects=$(cd "$(git rev-parse --git-common-dir)/objects" && pwd)
	up_objects=$(cd "$up" && cd "$(git rev-parse --git-common-dir)/objects" && pwd)
	export GIT_OBJECT_DIRECTORY="$T/objects" GIT_ALTERNATE_OBJECT_DIRECTORIES="$here_objects:$up_objects"
}

# upgit <args...>: git in the upstream clone, with its own object store (a blobless clone fetches what it reads).
upgit() { env -u GIT_OBJECT_DIRECTORY -u GIT_ALTERNATE_OBJECT_DIRECTORIES -u GIT_INDEX_FILE git -C "$up" "$@"; }

check() {
	scratch "$1"
	at=$(cat UPSTREAM)
	bad=0
	for d in src lib; do
		git diff-tree -r --name-only "$(upgit rev-parse "$at:$d")" "HEAD:deluge/$d" | sed "s|^|deluge/$d/|" > "$T/differ"
		[ -s "$T/differ" ] || continue
		sed 's/$/: differs from upstream plus the series/' "$T/differ"
		bad=1
	done
	exit $bad
}

cmd=${1:-}; [ $# -gt 0 ] && shift
case $cmd in
check) [ $# = 1 ] || usage; check "$1" ;;
*) usage ;;
esac
