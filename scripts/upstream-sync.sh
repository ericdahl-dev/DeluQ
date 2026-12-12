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
echo "$NEW" > UPSTREAM
