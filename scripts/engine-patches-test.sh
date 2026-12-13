#!/bin/sh
# Checks engine-patches.sh (ADR 0006) against throwaway git repos in a temporary folder: a fake upstream (src/, lib/,
# tests/) and a fake harness (UPSTREAM, deluge/src, deluge/lib, deluge/tests, deluge/patches) made from it, with this
# repo's engine-patches.sh and upstream-sync.sh. Needs only git and sh.
# Usage: scripts/engine-patches-test.sh   (KEEP=1 keeps the temporary folder, for a look at a failure)
cd "$(dirname "$0")" || exit 1
S=$PWD
failed=0
T=$(mktemp -d)
trap '[ -n "${KEEP:-}" ] || rm -rf "$T"' EXIT
# Out of this checkout: git here may not be usable (a worktree's .git, in a container, points outside it).
cd "$T" || exit 1
export GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.com GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.com
export GIT_CONFIG_NOSYSTEM=1 HOME=$T XDG_CONFIG_HOME=$T

# put <file> <text>: writes the file, making its folder.
put() { mkdir -p "$(dirname "$1")" && printf '%s\n' "$2" > "$1"; }

# fresh: a new fake upstream ($T/up, one commit, its SHA in $OLD) and a harness made from it ($T/here), at $OLD, with
# an empty series.
fresh() {
	rm -rf "$T/up" "$T/here"
	git init -q -b main "$T/up"
	mkdir -p "$T/up/src" && seq 1 20 > "$T/up/src/a.cpp"
	put "$T/up/src/sub/s.h" "s"
	put "$T/up/lib/b.c" "b"
	put "$T/up/tests/c.cpp" "c"
	git -C "$T/up" add -A && git -C "$T/up" commit -qm old
	OLD=$(git -C "$T/up" rev-parse HEAD)
	git init -q -b master "$T/here"
	mkdir -p "$T/here/deluge/patches" "$T/here/scripts"
	for d in src lib tests; do cp -R "$T/up/$d" "$T/here/deluge/$d"; done
	: > "$T/here/deluge/patches/series"
	cp "$S/engine-patches.sh" "$S/upstream-sync.sh" "$T/here/scripts/"
	echo "$OLD" > "$T/here/UPSTREAM"
	here_commit
}

# up_commit: commits the fake upstream's working tree; its SHA in $NEW.
up_commit() { git -C "$T/up" add -A && git -C "$T/up" commit -qm new && NEW=$(git -C "$T/up" rev-parse HEAD); }

# here_commit: commits the harness's working tree.
here_commit() { git -C "$T/here" add -A && git -C "$T/here" commit -qm local; }

# ep <args...>: runs engine-patches.sh in the harness; its output in $T/out, status in $rc.
ep() { (cd "$T/here" && sh scripts/engine-patches.sh "$@") > "$T/out" 2>&1; rc=$?; }

# header <NNNN>: a patch header with every field ADR 0006 requires.
header() {
	printf '%s\n' "Subject: Patch $1" "Purpose: a test patch." "Why not host-side: a test." "Upstream: local-only (a test)" \
		"Files: none" "Ticket: test" "Test: engine-patches-test.sh" ""
}

# add_patch <NNNN-name>: records the harness's uncommitted edits to deluge/src and deluge/lib as a new last patch (a
# header, then git's diff), adds it to the series, and commits it all.
add_patch() {
	f=$T/here/deluge/patches/$1.patch
	git -C "$T/here" add -N -- deluge/src deluge/lib
	{ header "${1%%-*}"; git -C "$T/here" diff --full-index HEAD -- deluge/src deluge/lib; } > "$f"
	echo "$1.patch" >> "$T/here/deluge/patches/series"
	here_commit
}

# sync: runs upstream-sync.sh in the harness against the fake upstream at $NEW; its output in $T/out, status in $rc.
sync() { (cd "$T/here" && sh scripts/upstream-sync.sh "$T/up" "$NEW") > "$T/out" 2>&1; rc=$?; }

# check <case> <condition...>: PASS if the condition (a shell command) holds.
check() {
	c=$1; shift
	if eval "$*"; then echo "PASS $c"; else echo "FAIL $c: $* (exit $rc; $(tr '\n' ' ' < "$T/out"))"; failed=1; fi
}

# check: deluge/src and deluge/lib are upstream at UPSTREAM exactly and the series is empty: it passes.
fresh
ep check "$T/up"
check check-empty-series-passes '[ $rc = 0 ]'

# check: an edit in deluge/src that no patch records fails, naming the file.
fresh
put "$T/here/deluge/src/sub/s.h" "s, edited with no patch"
here_commit
ep check "$T/up"
check check-unrecorded-edit-fails '[ $rc = 1 ] && grep -q "deluge/src/sub/s.h" "$T/out" && ! grep -q "a.cpp" "$T/out"'

# check: one patch in the series, the tree its result: it passes.
fresh
sed -i 's|^5$|5 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
ep check "$T/up"
check check-one-matching-patch-passes '[ $rc = 0 ]'

# check: the tree is the patch's old result, but the patch file was edited since: the two disagree, and it fails.
fresh
sed -i 's|^5$|5 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
sed -i 's|^+5 // DeluQ patch 0001: a marked change$|+5 // DeluQ patch 0001: a marked change, edited in the patch only|' \
	"$T/here/deluge/patches/0001-change-a.patch"
here_commit
ep check "$T/up"
check check-patch-disagrees-with-tree-fails '[ $rc = 1 ] && grep -q "^deluge/src/a.cpp" "$T/out"'

# check: a hunk whose added lines carry no "DeluQ patch NNNN" for its own patch's number fails, naming the patch.
fresh
sed -i -e 's|^2$|2 // DeluQ patch 0001: marked|' -e 's|^18$|18 // DeluQ patch 0002: the wrong number|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
ep check "$T/up"
check check-unmarked-hunk-fails '[ $rc = 1 ] && grep -q "^deluge/patches/0001-change-a.patch: .*no marker" "$T/out" &&
	[ $(grep -c "no marker" "$T/out") = 1 ]'

# check: a file entry with no hunk (here a mode change only) can't carry a marker, so it is rejected, unless it deletes
# the file.
fresh
chmod +x "$T/here/deluge/src/sub/s.h"
add_patch 0001-chmod-s
ep check "$T/up"
check check-entry-without-hunk-fails '[ $rc = 1 ] && grep -q "^deluge/patches/0001-chmod-s.patch: .*deluge/src/sub/s.h.*no hunk" "$T/out"'

# check: a header without one of the required fields (here "Why not host-side") fails, naming the patch and the field.
fresh
sed -i 's|^5$|5 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
sed -i '/^Why not host-side: /d' "$T/here/deluge/patches/0001-change-a.patch"
here_commit
ep check "$T/up"
check check-header-field-missing-fails '[ $rc = 1 ] && grep -q "^deluge/patches/0001-change-a.patch: .*Why not host-side" "$T/out" &&
	[ $(wc -l < "$T/out") = 1 ]'

# check: works from a blobless, depth-1 fetch of upstream at UPSTREAM (as CI fetches it), reading only patched blobs.
fresh
sed -i 's|^5$|5 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
git -C "$T/up" config uploadpack.allowFilter true && git -C "$T/up" config uploadpack.allowAnySHA1InWant true
rm -rf "$T/thin" && git init -q "$T/thin" && git -C "$T/thin" remote add origin "file://$T/up" &&
	git -C "$T/thin" fetch -q --depth=1 --filter=blob:none origin "$OLD"
ep check "$T/thin"
check check-blobless-depth-1-clone '[ $rc = 0 ] && [ -f "$T/thin/.git/shallow" ] &&
	git -C "$T/thin" rev-list --objects --missing=print "$OLD" | grep -qx "?$(git -C "$T/up" rev-parse "$OLD:lib/b.c")"'

# check fails closed: an UPSTREAM commit the clone lacks, or deluge/lib missing from HEAD, is a failure, not a pass.
fresh
echo 0123456789012345678901234567890123456789 > "$T/here/UPSTREAM"
here_commit
ep check "$T/up"
check check-unknown-upstream-fails '[ $rc != 0 ] && [ -s "$T/out" ]'
fresh
git -C "$T/here" rm -q -r deluge/lib
here_commit
ep check "$T/up"
check check-missing-lib-fails '[ $rc = 1 ] && grep -q "deluge/lib" "$T/out"'

# check: a patch touching a path with whitespace in it is rejected with a clear error (the scripts read paths by word).
fresh
put "$T/here/deluge/src/a b.cpp" "x // DeluQ patch 0001: spaced"
add_patch 0001-spaced
ep check "$T/up"
check check-whitespace-path-fails '[ $rc = 1 ] && grep -q "^deluge/patches/0001-spaced.patch: .*whitespace" "$T/out"'

# check: a patch that isn't a git-style diff (made by quilt or diff -u, no "diff --git" lines) is rejected, saying so.
fresh
sed -i 's|^5$|5 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
sed -i -e '/^diff --git /d' -e '/^index /d' "$T/here/deluge/patches/0001-change-a.patch"
here_commit
ep check "$T/up"
check check-non-git-diff-fails '[ $rc = 1 ] && grep -q "^deluge/patches/0001-change-a.patch: not a git-style diff" "$T/out"'

# check: the series and the folder agree: a .patch not in the series, a patch listed twice, a name not NNNN-name.patch,
# and two patches with one number are each rejected.
for fault in unlisted twice badname samenumber; do
	fresh
	sed -i 's|^5$|5 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
	add_patch 0001-change-a
	case $fault in
	unlisted) cp "$T/here/deluge/patches/0001-change-a.patch" "$T/here/deluge/patches/0002-stray.patch"; want="0002-stray.patch: not in the series" ;;
	twice) echo 0001-change-a.patch >> "$T/here/deluge/patches/series"; want="0001-change-a.patch: listed more than once" ;;
	badname) git -C "$T/here" mv deluge/patches/0001-change-a.patch deluge/patches/change-a.patch
		echo change-a.patch > "$T/here/deluge/patches/series"; want="change-a.patch: not named NNNN-short-name.patch" ;;
	samenumber) printf 'Subject: x\n' > "$T/here/deluge/patches/0001-other.patch"; echo 0001-other.patch >> "$T/here/deluge/patches/series"
		want="patch number 0001 is used more than once" ;;
	esac
	here_commit
	ep check "$T/up"
	check "check-series-$fault-fails" '[ $rc = 1 ] && grep -qF "$want" "$T/out"'
done

# apply: rebuilds deluge/src and deluge/lib from upstream at UPSTREAM plus the series: stray edits and files go, the
# patches' edits (a changed file, an added file) come back.
fresh
sed -i 's|^5$|5 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
put "$T/here/deluge/src/added.h" "#define ADDED 1 // DeluQ patch 0001: an added file"
add_patch 0001-change-a
put "$T/here/deluge/src/a.cpp" "trampled"
rm "$T/here/deluge/src/added.h"
put "$T/here/deluge/lib/stray.c" "stray"
ep apply "$T/up"
check apply-rebuilds-tree '[ $rc = 0 ] && [ -z "$(git -C "$T/here" status --porcelain -- deluge)" ]'

# upstream-sync.sh: after mirroring, replays the series. A patch whose context changed upstream (line 7, inside its
# context) still applies, three-way; its file is refreshed to the new context, header kept; exit 0; check passes.
fresh
sed -i 's|^10$|10 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
sed -i 's|^7$|7 upstream|' "$T/up/src/a.cpp"
up_commit
sync
pf=$T/here/deluge/patches/0001-change-a.patch
check sync-clean-patch-refreshed '[ $rc = 0 ] && ! grep -q "^conflict" "$T/out" && grep -qx "7 upstream" "$T/here/deluge/src/a.cpp" &&
	grep -qx "10 // DeluQ patch 0001: a marked change" "$T/here/deluge/src/a.cpp" && grep -qx " 7 upstream" "$pf" &&
	grep -qx "Subject: Patch 0001" "$pf" && here_commit && ep check "$T/up" && [ $rc = 0 ]'

# upstream-sync.sh: a patch that clashes with upstream's change to the same line leaves conflict markers, prints
# "conflict: deluge/src/<file> (patch NNNN)", exits 1, and keeps the patch in the series, its file untouched.
fresh
sed -i 's|^10$|10 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
cp "$T/here/deluge/patches/0001-change-a.patch" "$T/patch-before"
sed -i 's|^10$|10 upstream|' "$T/up/src/a.cpp"
up_commit
sync
check sync-conflicting-patch '[ $rc = 1 ] && grep -qx "conflict: deluge/src/a.cpp (patch 0001)" "$T/out" &&
	grep -q "^<<<<<<<" "$T/here/deluge/src/a.cpp" && grep -qx "0001-change-a.patch" "$T/here/deluge/patches/series" &&
	cmp -s "$T/patch-before" "$T/here/deluge/patches/0001-change-a.patch" && [ "$(cat "$T/here/UPSTREAM")" = "$NEW" ]'

# upstream-sync.sh: a patch to a file upstream deleted is not applied: the tree stays as upstream has it, the patch is
# named, exit 1, and the patch stays in the series, its file untouched.
fresh
put "$T/here/deluge/src/sub/s.h" "s // DeluQ patch 0001: a marked change"
add_patch 0001-change-s
cp "$T/here/deluge/patches/0001-change-s.patch" "$T/patch-before"
git -C "$T/up" rm -q src/sub/s.h
up_commit
sync
check sync-patch-file-deleted-upstream '[ $rc = 1 ] &&
	grep -qx "conflict: deluge/patches/0001-change-s.patch (not applied: deluge/src/sub/s.h deleted upstream)" "$T/out" &&
	[ ! -e "$T/here/deluge/src/sub/s.h" ] && grep -qx "0001-change-s.patch" "$T/here/deluge/patches/series" &&
	cmp -s "$T/patch-before" "$T/here/deluge/patches/0001-change-s.patch"'

# upstream-sync.sh: a patch upstream already contains (merged there in upstream's style, without the markers: a changed
# line's trailing marker and a fence) is named as already upstream, exit 1, and stays in the series, its file untouched.
fresh
sed -i -e 's|^10$|10 fixed // DeluQ patch 0001: a generic fix|' -e 's|^15$|15\n// DeluQ patch 0001 begin\nadded\n// DeluQ patch 0001 end|' \
	"$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
cp "$T/here/deluge/patches/0001-change-a.patch" "$T/patch-before"
sed -i -e 's|^10$|10 fixed|' -e 's|^15$|15\nadded|' "$T/up/src/a.cpp"
up_commit
sync
check sync-patch-already-upstream '[ $rc = 1 ] &&
	grep -qx "conflict: deluge/patches/0001-change-a.patch (already upstream: remove it from the series)" "$T/out" &&
	grep -qx "0001-change-a.patch" "$T/here/deluge/patches/series" && cmp -s "$T/patch-before" "$T/here/deluge/patches/0001-change-a.patch" &&
	cmp -s "$T/up/src/a.cpp" "$T/here/deluge/src/a.cpp"'

# upstream-sync.sh: a marker in the middle of a line is not cut with the rest of the line. Upstream merged only the
# second hunk; the first ("3 /* DeluQ patch 0001 */ extra") is not upstream, so the patch is not "already upstream".
fresh
sed -i -e 's|^3$|3 /* DeluQ patch 0001 */ extra|' -e 's|^18$|18 fixed // DeluQ patch 0001: a fix|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
sed -i 's|^18$|18 fixed|' "$T/up/src/a.cpp"
up_commit
sync
check sync-mid-line-marker-not-already-upstream '[ $rc = 1 ] && ! grep -q "already upstream" "$T/out"'

# upstream-sync.sh: a patch that fails three-way without leaving markers (it deletes lib/b.c, which upstream edited) is
# reported as not applying, with git's reason, exit 1; never as already upstream.
fresh
rm "$T/here/deluge/lib/b.c"
add_patch 0001-drop-b
put "$T/up/lib/b.c" "b, edited upstream"
up_commit
sync
check sync-patch-fails-without-markers '[ $rc = 1 ] && grep -q "^conflict: deluge/patches/0001-drop-b.patch (does not apply: .\+)$" "$T/out" &&
	! grep -q "already upstream" "$T/out"'

# upstream-sync.sh: if apply fails outright (here upstream's new commit has no src/), the sync fails (exit > 1), says
# why, and leaves UPSTREAM and deluge/src as they were.
fresh
git -C "$T/up" rm -q -r src
up_commit
sync
check sync-apply-error-restores '[ $rc -gt 1 ] && grep -q "src" "$T/out" && [ "$(cat "$T/here/UPSTREAM")" = "$OLD" ] &&
	[ -f "$T/here/deluge/src/a.cpp" ]'

# apply refuses a patch it can't read (a path with whitespace) before touching the tree, as check does.
fresh
put "$T/here/deluge/src/a b.cpp" "x // DeluQ patch 0001: spaced"
add_patch 0001-spaced
put "$T/here/deluge/src/a.cpp" "trampled"
ep apply "$T/up"
check apply-whitespace-path-refused '[ $rc = 2 ] && grep -q "whitespace" "$T/out" && [ "$(cat "$T/here/deluge/src/a.cpp")" = trampled ]'

# upstream-sync.sh: a conflict left unresolved (committed with its markers, the patch file not refreshed) doesn't wedge
# the next sync: the patch no longer applies to its own base, so it is named as unresolved, exit 1, and the sync goes on.
fresh
sed -i 's|^10$|10 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
sed -i 's|^10$|10 upstream|' "$T/up/src/a.cpp"
up_commit
sync
first=$rc
here_commit
OLD2=$NEW
put "$T/up/lib/b.c" "b, moved on"
up_commit
sync
check sync-after-unresolved-conflict '[ $first = 1 ] && [ $rc = 1 ] && [ "$(cat "$T/here/UPSTREAM")" = "$NEW" ] &&
	grep -qx "conflict: deluge/patches/0001-change-a.patch (does not replay on $(echo "$OLD2" | cut -c1-12): if a resolution was committed without refresh, restore it from history and run refresh)" "$T/out" &&
	grep -qx "b, moved on" "$T/here/deluge/lib/b.c"'

# upstream-sync.sh: a conflict resolved and committed without refresh is noticed (HEAD's file has no markers but the
# patch doesn't replay): the line names the file to restore from HEAD before refreshing.
fresh
sed -i 's|^10$|10 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
sed -i 's|^10$|10 upstream|' "$T/up/src/a.cpp"
up_commit
sync
here_commit
seq 1 20 | sed 's|^10$|10 upstream // DeluQ patch 0001: a marked change|' > "$T/here/deluge/src/a.cpp"
here_commit
OLD2=$NEW
put "$T/up/lib/b.c" "b, moved on"
up_commit
sync
check sync-after-resolution-without-refresh '[ $rc = 1 ] &&
	grep -qx "conflict: deluge/patches/0001-change-a.patch (does not replay on $(echo "$OLD2" | cut -c1-12): HEAD has a resolution committed without refresh: git checkout HEAD -- deluge/src/a.cpp, then run refresh)" "$T/out"'

# refresh: after a sync conflict in patch 0001 is resolved by hand, "refresh <clone> 0001" rewrites patch 0001 from the
# tree and leaves patch 0002 as it was; check then passes.
fresh
sed -i 's|^10$|10 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
put "$T/here/deluge/lib/b.c" "b // DeluQ patch 0002: another"
add_patch 0002-change-b
sed -i 's|^10$|10 upstream|' "$T/up/src/a.cpp"
up_commit
sync
first=$rc
here_commit
seq 1 20 | sed 's|^10$|10 upstream // DeluQ patch 0001: a marked change|' > "$T/here/deluge/src/a.cpp"
cp "$T/here/deluge/patches/0002-change-b.patch" "$T/patch-before"
ep refresh "$T/up" 0001
check refresh-rewrites-only-its-patch '[ $first = 1 ] && [ $rc = 0 ] && cmp -s "$T/patch-before" "$T/here/deluge/patches/0002-change-b.patch" &&
	grep -qx "+10 upstream // DeluQ patch 0001: a marked change" "$T/here/deluge/patches/0001-change-a.patch" &&
	grep -qx "Subject: Patch 0001" "$T/here/deluge/patches/0001-change-a.patch" && here_commit && ep check "$T/up" && [ $rc = 0 ]'

# refresh: two patches in one file (0001 line 10, 0002 line 12); upstream changes line 10, so 0001 conflicts and 0002,
# merged next to the conflict, is left unrefreshed. After the conflict is resolved by hand, "refresh <clone>" rewrites
# both, 0002's old context reversed out three-way from the blobs of the last sync's base, and check passes.
fresh
sed -i 's|^10$|10 // DeluQ patch 0001: one|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
sed -i 's|^12$|12 // DeluQ patch 0002: two|' "$T/here/deluge/src/a.cpp"
add_patch 0002-change-a-again
sed -i 's|^10$|10 upstream|' "$T/up/src/a.cpp"
up_commit
sync
first=$rc
here_commit
seq 1 20 | sed -e 's|^10$|10 upstream // DeluQ patch 0001: one|' -e 's|^12$|12 // DeluQ patch 0002: two|' > "$T/here/deluge/src/a.cpp"
ep refresh "$T/up"
refreshed=$rc
here_commit
ep check "$T/up"
check refresh-after-neighboring-conflict '[ $first = 1 ] && [ $refreshed = 0 ] && [ $rc = 0 ] &&
	grep -qx "+10 upstream // DeluQ patch 0001: one" "$T/here/deluge/patches/0001-change-a.patch" &&
	grep -qx " 10 upstream // DeluQ patch 0001: one" "$T/here/deluge/patches/0002-change-a-again.patch"'

# new: "new <clone> NNNN-name" records the tree's uncommitted edits beyond the series as a new last patch, with an empty
# header template that check rejects until it is filled in.
fresh
sed -i 's|^10$|10 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
put "$T/here/deluge/src/added.h" "#define ADDED 1 // DeluQ patch 0002: an added file"
ep new "$T/up" 0002-add-header
pf=$T/here/deluge/patches/0002-add-header.patch
made=$rc
here_commit
ep check "$T/up"
unfilled=$rc
sed -i -e 's|^Subject:$|Subject: Add a header|' -e 's|^Purpose:$|Purpose: a test.|' -e 's|^Why not host-side:$|Why not host-side: a test.|' \
	-e 's|^Upstream:$|Upstream: local-only (a test)|' -e 's|^Files:$|Files: none|' -e 's|^Ticket:$|Ticket: test|' -e 's|^Test:$|Test: this|' "$pf"
here_commit
ep check "$T/up"
check new-records-edits-as-last-patch '[ $made = 0 ] && [ "$(sed -n "\$p" "$T/here/deluge/patches/series")" = 0002-add-header.patch ] &&
	grep -qx "+#define ADDED 1 // DeluQ patch 0002: an added file" "$pf" && ! grep -q "a.cpp" "$pf" && [ $unfilled = 1 ] && [ $rc = 0 ]'

# new: a series whose last line lacks its newline still gets the new patch on a line of its own.
fresh
sed -i 's|^10$|10 // DeluQ patch 0001: a marked change|' "$T/here/deluge/src/a.cpp"
add_patch 0001-change-a
printf '0001-change-a.patch' > "$T/here/deluge/patches/series"
here_commit
put "$T/here/deluge/src/added.h" "#define ADDED 1 // DeluQ patch 0002: an added file"
ep new "$T/up" 0002-add-header
check new-after-series-without-final-newline '[ $rc = 0 ] && [ "$(cat "$T/here/deluge/patches/series")" = "0001-change-a.patch
0002-add-header.patch" ]'

exit $failed
