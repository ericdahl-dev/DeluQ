#!/bin/sh
# Brings the harness up to a newer upstream DelugeFirmware commit (docs/adr/0005-harness-on-github.md).
# Usage: scripts/upstream-sync.sh <upstream clone> <upstream commit>   Run anywhere in the harness.
set -eu
UP=$1
cd "$(git rev-parse --show-toplevel)"
OLD=$(cat UPSTREAM)
NEW=$(git -C "$UP" rev-parse --verify "$2^{commit}")
if [ "$OLD" = "$NEW" ]; then
	echo "upstream: unchanged at $OLD"
	exit 0
fi
echo "upstream: $OLD -> $NEW"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
HERE=$PWD

# src and lib: upstream's trees at NEW, exactly. Local edits there are dropped (ADR 0004: deluge/src stays unmodified).
for d in src lib; do
	rm -rf "deluge/$d"
	GIT_INDEX_FILE=$T/index git -C "$UP" read-tree "$NEW:$d"
	GIT_INDEX_FILE=$T/index git -C "$UP" checkout-index -a --prefix="$HERE/deluge/$d/"
done
echo "$NEW" > UPSTREAM
