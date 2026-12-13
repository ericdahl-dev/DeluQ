#!/bin/sh
# Brings the harness from the upstream DelugeFirmware commit in UPSTREAM to a newer one (README.md, "Nightly upstream
# sync"; docs/adr/0005-harness-on-github.md). Upstream's src/ and lib/ are deluge/src and deluge/lib here: mirrored at
# NEW, then the engine patch series (deluge/patches, docs/adr/0006-engine-patch-layer.md) is replayed on them, three-way,
# by engine-patches.sh apply. Upstream's tests/ is deluge/tests, which also holds the port's own code: only upstream's
# changes OLD..NEW come over, file by file, three-way (base upstream OLD, theirs upstream NEW, ours the harness's), and
# files only the harness has are never touched. Nothing is committed, and no patch is ever dropped from the series.
# Usage: scripts/upstream-sync.sh <upstream clone> <upstream commit>   Run anywhere in the harness, with UPSTREAM and
#   deluge/ committed. The clone may be blobless (git fetches the blobs it reads).
# Prints "upstream: unchanged at <SHA>" or "upstream: <OLD> -> <NEW>", then one "conflict: <file>[ (why)]" line per
# conflict; engine patch conflicts read "conflict: deluge/src/<file> (patch NNNN)" or
# "conflict: deluge/patches/NNNN-<name>.patch (<why>)" (engine-patches.sh). Exit status: 0 synced cleanly or
# unchanged, 1 synced with conflicts, anything else an error (2: usage, or uncommitted changes), 3 the old or new commit
# isn't in the clone.
# Checked by scripts/upstream-sync-test.sh.
set -eu
[ $# = 2 ] || { echo "usage: $0 <upstream clone> <upstream commit>" >&2; exit 2; }
UP=$(cd "$1" && pwd) || exit 2
EP=$(cd "$(dirname "$0")" && pwd)/engine-patches.sh
cd "$(git rev-parse --show-toplevel)"
OLD=$(cat UPSTREAM) || exit 2
# Both ends must be commits in the clone: an UPSTREAM commit it lacks means upstream was rewritten (or the clone is
# shallow), and the tests changes OLD..NEW can't be worked out.
NEW=$(git -C "$UP" rev-parse -q --verify "$2^{commit}") || { echo "$2 is not a commit in $UP" >&2; exit 3; }
git -C "$UP" rev-parse -q --verify "$OLD^{commit}" > /dev/null ||
	{ echo "UPSTREAM's $OLD is not a commit in $UP: was upstream rewritten?" >&2; exit 3; }
if [ "$OLD" = "$NEW" ]; then
	echo "upstream: unchanged at $OLD"
	exit 0
fi
if [ -n "$(git status --porcelain -- UPSTREAM deluge)" ]; then
	echo "uncommitted changes in UPSTREAM or deluge/: commit or stash them first" >&2
	exit 2
fi
echo "upstream: $OLD -> $NEW"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

# src and lib: upstream's trees at NEW, then the engine patch series (deluge/patches, ADR 0006) replayed on them,
# three-way, the patch files' context being upstream at OLD.
# Its conflict lines join the others; anything but 0 (clean) or 1 (conflicts) is an error.
echo "$NEW" > UPSTREAM
prc=0
sh "$EP" apply "$UP" "$OLD" > "$T/patches" || prc=$?
# A failed apply: what it printed, and UPSTREAM back as it was.
[ $prc -le 1 ] || { cat "$T/patches" >&2; echo "$OLD" > UPSTREAM; echo "engine-patches.sh apply failed (exit $prc)" >&2; exit $prc; }
sed -n 's/^conflict: //p' "$T/patches" > "$T/conflicts"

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
git -C "$UP" -c core.quotePath=false diff --name-only --no-renames "$OLD" "$NEW" -- tests > "$T/changed"
while IFS= read -r p; do
	f=deluge/$p
	here=""; [ -f "$f" ] && here=$(git hash-object --no-filters "$f")
	base=$(blob "$OLD" "$p"); theirs=$(blob "$NEW" "$p")
	if [ "$here" = "$base" ]; then take "$p"
	elif [ "$here" = "$theirs" ]; then : # the same change on both sides (deleted, or edited alike)
	elif [ -z "$theirs" ]; then echo "$f (deleted upstream, edited here)" >> "$T/conflicts"
	elif [ -z "$here" ]; then echo "$f (changed upstream, deleted here)" >> "$T/conflicts"
	else
		# Edited both here and upstream: a three-way merge, upstream's OLD (or nothing, if both added it) as the base.
		: > "$T/base"; [ -z "$base" ] || git -C "$UP" cat-file blob "$base" > "$T/base"
		git -C "$UP" cat-file blob "$theirs" > "$T/theirs"
		git merge-file -L harness -L "upstream $OLD" -L "upstream $NEW" "$f" "$T/base" "$T/theirs" ||
			echo "$f" >> "$T/conflicts"
	fi
done < "$T/changed"

# Each conflict is named, and the exit status is 1. A merge conflict leaves markers in the file; a file deleted on one
# side and changed on the other is left as the harness has it.
[ -s "$T/conflicts" ] || exit 0
sed 's/^/conflict: /' "$T/conflicts"
exit 1
