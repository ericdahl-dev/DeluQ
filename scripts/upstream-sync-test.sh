#!/bin/sh
# Checks upstream-sync.sh against throwaway git repos in a temporary folder: a fake upstream (src/, lib/, tests/) and a
# fake harness (UPSTREAM, deluge/src, deluge/lib, deluge/tests) made from it. Needs only git and sh.
# Usage: scripts/upstream-sync-test.sh
cd "$(dirname "$0")" || exit 1
SYNC=$PWD/upstream-sync.sh
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
export GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.com GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.com
export GIT_CONFIG_NOSYSTEM=1 HOME=$T

# put <file> <text>: writes the file, making its folder.
put() { mkdir -p "$(dirname "$1")" && printf '%s\n' "$2" > "$1"; }

# fresh: a new fake upstream ($T/up, one commit, its SHA in $OLD) and a harness made from it ($T/here), at $OLD.
fresh() {
	rm -rf "$T/up" "$T/here"
	git init -q -b main "$T/up"
	put "$T/up/src/a.cpp" "a"
	put "$T/up/lib/b.c" "b"
	put "$T/up/tests/c.cpp" "c"
	put "$T/up/README.md" "upstream readme"
	git -C "$T/up" add -A && git -C "$T/up" commit -qm old
	OLD=$(git -C "$T/up" rev-parse HEAD)
	git init -q -b master "$T/here"
	mkdir -p "$T/here/deluge"
	for d in src lib tests; do cp -R "$T/up/$d" "$T/here/deluge/$d"; done
	echo "$OLD" > "$T/here/UPSTREAM"
	git -C "$T/here" add -A && git -C "$T/here" commit -qm harness
}

# up_commit: commits the fake upstream's working tree; its SHA in $NEW.
up_commit() { git -C "$T/up" add -A && git -C "$T/up" commit -qm new && NEW=$(git -C "$T/up" rev-parse HEAD); }

# here_commit: commits the harness's working tree (its local edits).
here_commit() { git -C "$T/here" add -A && git -C "$T/here" commit -qm local; }

# sync: runs upstream-sync.sh in the harness against the fake upstream at $NEW; its output in $T/out, status in $rc.
sync() { (cd "$T/here" && sh "$SYNC" "$T/up" "$NEW") > "$T/out" 2>&1; rc=$?; }

# same_tree <src|lib|tests>: the harness's deluge/<folder>, as it is now, is upstream's <folder> at $NEW exactly
# (files, contents and modes).
same_tree() {
	git -C "$T/here" add -A &&
		[ "$(git -C "$T/here" write-tree --prefix=deluge/$1/)" = "$(git -C "$T/up" rev-parse "$NEW:$1")" ]
}

# check <case> <condition...>: PASS if the condition (a shell command) holds.
check() {
	c=$1; shift
	if eval "$*"; then echo "PASS $c"; else echo "FAIL $c: $* (exit $rc; $(tr '\n' ' ' < "$T/out"))"; failed=1; fi
}

fresh
NEW=$OLD
sync
check unchanged-is-a-no-op '[ $rc = 0 ] && grep -q "^upstream: unchanged at $OLD" "$T/out" && [ -z "$(git -C "$T/here" status --porcelain)" ]'

fresh
put "$T/up/README.md" "upstream readme, changed"
up_commit
sync
check moved-updates-UPSTREAM '[ $rc = 0 ] && [ "$(cat "$T/here/UPSTREAM")" = "$NEW" ] && grep -q "^upstream: $OLD -> $NEW" "$T/out"'

# src and lib become upstream's exactly: added and deleted files, an executable bit; a local edit and a local-only file
# are dropped.
fresh
put "$T/here/deluge/src/a.cpp" "a, edited locally"
put "$T/here/deluge/lib/local-only.c" "only here"
here_commit
put "$T/up/src/new/n.cpp" "n"
put "$T/up/src/run.sh" "run" && chmod +x "$T/up/src/run.sh"
put "$T/up/lib/new.c" "new"
git -C "$T/up" rm -q lib/b.c
up_commit
sync
check src-lib-mirror-upstream '[ $rc = 0 ] && same_tree src && same_tree lib'

# tests: a file the harness hasn't edited takes upstream's change.
fresh
put "$T/up/tests/c.cpp" "c, changed upstream"
up_commit
sync
check tests-unedited-takes-upstream '[ $rc = 0 ] && same_tree tests'

# tests: a file new upstream comes over; a file upstream deleted, unedited here, goes; the harness's own files stay.
fresh
put "$T/here/deluge/tests/host_only.cpp" "the port's own"
here_commit
put "$T/up/tests/sub/added.cpp" "added upstream"
git -C "$T/up" rm -q tests/c.cpp
up_commit
sync
check tests-add-delete-keep-local-only '[ $rc = 0 ] && [ "$(cat "$T/here/deluge/tests/sub/added.cpp")" = "added upstream" ] &&
	[ ! -e "$T/here/deluge/tests/c.cpp" ] && [ "$(cat "$T/here/deluge/tests/host_only.cpp")" = "the port'"'"'s own" ]'

# tests: a file edited both here and upstream, in different places, merges: both edits kept, no conflict.
fresh
printf '1\n2\n3\n4\n5\n6\n7\n' > "$T/up/tests/m.cpp"
git -C "$T/up" add -A && git -C "$T/up" commit -qm lines && OLD=$(git -C "$T/up" rev-parse HEAD)
cp "$T/up/tests/m.cpp" "$T/here/deluge/tests/m.cpp" && echo "$OLD" > "$T/here/UPSTREAM"
sed -i 's/^1$/1 here/' "$T/here/deluge/tests/m.cpp"
here_commit
sed -i 's/^7$/7 upstream/' "$T/up/tests/m.cpp"
up_commit
sync
check tests-both-edited-merges '[ $rc = 0 ] && [ "$(tr "\n" " " < "$T/here/deluge/tests/m.cpp")" = "1 here 2 3 4 5 6 7 upstream " ] &&
	! grep -q "^conflict" "$T/out"'

# tests: the same line edited here and upstream is a conflict: markers left in the file, the file reported, exit 1.
fresh
put "$T/here/deluge/tests/c.cpp" "c, edited here"
here_commit
put "$T/up/tests/c.cpp" "c, edited upstream"
up_commit
sync
check tests-conflict-reported '[ $rc = 1 ] && grep -q "^<<<<<<< harness" "$T/here/deluge/tests/c.cpp" &&
	grep -q "^conflict: deluge/tests/c.cpp$" "$T/out" && [ "$(cat "$T/here/UPSTREAM")" = "$NEW" ]'

# tests: a file upstream deleted that the harness edited is kept as it is here, and reported as a conflict.
fresh
put "$T/here/deluge/tests/c.cpp" "c, edited here"
here_commit
git -C "$T/up" rm -q tests/c.cpp
up_commit
sync
check tests-deleted-upstream-edited-here '[ $rc = 1 ] && [ "$(cat "$T/here/deluge/tests/c.cpp")" = "c, edited here" ] &&
	grep -q "^conflict: deluge/tests/c.cpp (deleted upstream, edited here)$" "$T/out"'

# tests: a file upstream changed that the harness deleted stays deleted, and is reported as a conflict.
fresh
git -C "$T/here" rm -q deluge/tests/c.cpp
here_commit
put "$T/up/tests/c.cpp" "c, changed upstream"
up_commit
sync
check tests-changed-upstream-deleted-here '[ $rc = 1 ] && [ ! -e "$T/here/deluge/tests/c.cpp" ] &&
	grep -q "^conflict: deluge/tests/c.cpp (changed upstream, deleted here)$" "$T/out"'

# tests: a file added both here and upstream, differently, is a merge conflict with markers.
fresh
put "$T/here/deluge/tests/both.cpp" "added here"
here_commit
put "$T/up/tests/both.cpp" "added upstream"
up_commit
sync
check tests-added-both-sides '[ $rc = 1 ] && grep -q "^>>>>>>> upstream $NEW" "$T/here/deluge/tests/both.cpp" &&
	grep -q "^conflict: deluge/tests/both.cpp$" "$T/out"'

# Uncommitted changes in the harness would be lost or mixed in: nothing is touched, exit 2.
fresh
put "$T/here/deluge/tests/c.cpp" "c, uncommitted"
put "$T/up/src/a.cpp" "a, changed upstream"
up_commit
sync
check dirty-tree-refused '[ $rc = 2 ] && [ "$(cat "$T/here/UPSTREAM")" = "$OLD" ] && [ "$(cat "$T/here/deluge/src/a.cpp")" = a ] &&
	[ "$(cat "$T/here/deluge/tests/c.cpp")" = "c, uncommitted" ]'

# An UPSTREAM commit the clone doesn't have (upstream rewritten, or a shallow clone): nothing is touched, exit 3.
fresh
echo 0123456789012345678901234567890123456789 > "$T/here/UPSTREAM"
here_commit
put "$T/up/src/a.cpp" "a, changed upstream"
up_commit
sync
check old-sha-missing-refused '[ $rc = 3 ] && grep -q "0123456789012345678901234567890123456789 is not a commit in" "$T/out" &&
	[ "$(cat "$T/here/deluge/src/a.cpp")" = a ] && [ -z "$(git -C "$T/here" status --porcelain)" ]'

# tests: a file deleted both here and upstream, or edited the same way on both sides, is no conflict.
fresh
git -C "$T/here" rm -q deluge/tests/c.cpp
put "$T/here/deluge/tests/d.cpp" "d, same edit"
here_commit
git -C "$T/up" rm -q tests/c.cpp
put "$T/up/tests/d.cpp" "d, same edit"
up_commit
sync
check tests-same-change-both-sides '[ $rc = 0 ] && [ ! -e "$T/here/deluge/tests/c.cpp" ] && ! grep -q "^conflict" "$T/out"'

exit $failed
