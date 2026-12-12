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

# blob <rev> <path>: the upstream blob at <rev>:<path>, or nothing if there is none.
blob() { git -C "$UP" rev-parse -q --verify "$1:$2" 2> /dev/null || true; }
# take <path>: upstream's tests/<path> at NEW, as deluge/tests/<path>, or removed if NEW has none.
take() {
	f=deluge/$1; b=$(blob "$NEW" "$1")
	if [ -z "$b" ]; then rm -f "$f"; return; fi
	mkdir -p "$(dirname "$f")"
	git -C "$UP" cat-file blob "$b" > "$f"
	case $(git -C "$UP" ls-tree "$NEW" -- "$1") in 100755*) chmod +x "$f" ;; *) chmod -x "$f" ;; esac
}

# tests: the harness's own code lives here too, so only upstream's own changes OLD..NEW come over, file by file. A file
# the harness hasn't changed (the same as upstream's at OLD, or absent from both) takes upstream's at NEW; a file changed
# on both sides is merged.
git -C "$UP" -c core.quotePath=false diff --name-only --no-renames "$OLD" "$NEW" -- tests | while IFS= read -r p; do
	f=deluge/$p
	here=""; [ -f "$f" ] && here=$(git hash-object --no-filters "$f")
	base=$(blob "$OLD" "$p"); theirs=$(blob "$NEW" "$p")
	if [ "$here" = "$base" ]; then take "$p"
	else
		# Edited both here and upstream: a three-way merge, upstream's OLD as the base.
		git -C "$UP" cat-file blob "$base" > "$T/base"
		git -C "$UP" cat-file blob "$theirs" > "$T/theirs"
		git merge-file -L harness -L "upstream $OLD" -L "upstream $NEW" "$f" "$T/base" "$T/theirs" ||
			echo "$f" >> "$T/conflicts"
	fi
done

# A conflict leaves markers in the file; each is named, and the exit status is 1.
[ -s "$T/conflicts" ] || exit 0
sed 's/^/conflict: /' "$T/conflicts"
exit 1
