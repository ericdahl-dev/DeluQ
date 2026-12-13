#!/bin/sh
# The engine patch series (docs/adr/0006-engine-patch-layer.md; README.md, "Engine patches"): deluge/src and deluge/lib
# are upstream's src/ and lib/ at the commit in UPSTREAM, plus the patches listed in deluge/patches/series (quilt's
# format), applied in order, and nothing else. Each patch is deluge/patches/NNNN-short-name.patch: a header with the
# fields in FIELDS below, then a git-style diff (git diff's own output; no path with whitespace) whose every hunk adds a
# line marked "DeluQ patch NNNN".
# Usage, in the harness, with a clone of upstream DelugeFirmware (it may be blobless; git fetches the blobs it reads):
#   check <clone>      proves deluge/src and deluge/lib at HEAD are upstream at UPSTREAM plus the series, every hunk
#                      marked, every header complete, the series and deluge/patches agreeing; prints each differing
#                      file and each patch at fault. The clone may also be depth 1, at UPSTREAM. Writes nothing to the
#                      harness (a blobless clone fetches the blobs it reads).
#   apply <clone> [<base>]   writes upstream's src/ and lib/ at UPSTREAM into the tree, then applies the series in order,
#                      three-way. The patch files' context is upstream at <base> (default UPSTREAM; the sync passes the
#                      old UPSTREAM); with a different base, a patch that applies cleanly is refreshed to UPSTREAM's.
#                      Prints a "conflict: ..." line for each patch that conflicts ("deluge/src/<file> (patch NNNN)"),
#                      isn't applied (a file it changes was deleted upstream), is already upstream, doesn't replay on
#                      its base (a conflict committed without refresh) or does not apply. Never drops a patch from the
#                      series or deletes a patch file.
#   refresh <clone> [NNNN]   rewrites patch NNNN (each patch in turn, without NNNN) from the working tree, quilt-style.
#   new <clone> NNNN-short-name   records the working tree's edits beyond the series as a new last patch, with an empty
#                      header to fill in.
# Exit status: 0 fine, 1 a check failed or a patch didn't apply cleanly, 2 usage or a broken series.
# Checked by scripts/engine-patches-test.sh.
set -eu
cd "$(git rev-parse --show-toplevel)"

usage() {
	echo "usage: $0 check <clone> | apply <clone> [<base commit>] | refresh <clone> [NNNN] | new <clone> NNNN-short-name" >&2
	exit 2
}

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

P=deluge/patches
# patches: the series' patch files, in order, one per line (quilt's format: blank lines, comments and options skipped).
patches() { [ ! -e $P/series ] || sed -e 's/#.*//' -e 's/[[:space:]].*//' -e '/^$/d' $P/series; }

# touched <patch>: the files a patch touches, one per line (paths from the repo root: the diff's paths less their first
# component, a/ or b/, as git apply and quilt's -p1 take them).
touched() { sed -n 's|^diff --git [^/ ]*/\([^ ]*\) .*|\1|p' "$1"; }

# preexisting <patch>: the files the patch changes or deletes (not those it adds), one per line.
preexisting() {
	awk '/^diff --git / { if (f != "") print f; f = $3; sub(/^[^\/]*\//, "", f); next }
		/^new file mode / { f = "" } END { if (f != "") print f }' "$1"
}

# fetch <commit> <patch>: makes sure the clone has upstream's blobs at <commit> for the files the patch touches (a
# blobless clone fetches each on reading it).
fetch() {
	touched "$2" | while IFS= read -r f; do
		upgit cat-file blob "$1:${f#deluge/}" > /dev/null 2>&1 || : # a file the patch adds isn't upstream's
	done
}

# expect <commit> [<patch>]: the scratch index ($GIT_INDEX_FILE) becomes upstream's src/ and lib/ at <commit>, as
# deluge/src and deluge/lib, with the series applied in order (only the patches before <patch>, if given; never those
# listed in $T/skip). A patch that doesn't apply fails it (1), naming the patch, also in $T/failed-patch; a missing
# upstream tree fails it with 2.
expect() { # (its variables start with x: sh has no locals, and callers loop over p and d)
	rm -f "$GIT_INDEX_FILE"
	for xd in src lib; do
		xt=$(upgit rev-parse -q --verify "$1:$xd") || { echo "upstream $1 has no $xd/ in the clone" >&2; return 2; }
		git read-tree --prefix=deluge/$xd/ "$xt" || return 2
	done
	for xp in $(patches); do
		[ "$xp" != "${2:-}" ] || break
		! grep -qxF "$xp" "$T/skip" 2> /dev/null || continue
		fetch "$1" "$P/$xp"
		git apply --cached "$P/$xp" 2> "$T/apply-errors" ||
			{ echo "$P/$xp: does not apply to upstream $1 plus the patches before it:" >&2; cat "$T/apply-errors" >&2
				echo "$xp" > "$T/failed-patch"; return 1; }
	done
}

# marked <patch>: every hunk of the patch adds a line with "DeluQ patch NNNN", its own number (a pure deletion leaves a
# one-line marker; a file the patch deletes outright has nowhere to keep one). Names each hunk that doesn't.
marked() {
	awk -v p="$1" -v re="DeluQ patch $(basename "$1" | cut -c1-4)([^0-9]|\$)" '
	function done_hunk() {
		if (hunk && !mark && file != "/dev/null") { print p ": hunk at " file " line " line " has no marker \"DeluQ patch " substr(re, 13, 4) "\""; bad = 1 }
		hunk = 0
	}
	# An entry with no hunk (a mode change, a rename, a binary file) has nowhere to keep a marker, unless it deletes.
	function done_entry() {
		if (entry != "" && !hunks && !deleted) { print p ": " entry " has no hunk to carry a marker (a mode change, rename or binary file)"; bad = 1 }
		entry = ""
	}
	/^diff --git / { done_hunk(); done_entry(); head = 1; entry = $3; sub(/^[^\/]*\//, "", entry); hunks = 0; deleted = 0; next }
	head && /^deleted file mode / { deleted = 1 }
	head && /^\+\+\+ / { file = substr($0, 5); if (file != "/dev/null") sub(/^[^\/]*\//, "", file); next }
	/^@@ / { done_hunk(); head = 0; hunk = 1; hunks++; mark = 0; line = $3; sub(/^\+/, "", line); sub(/,.*/, "", line); next }
	hunk && /^\+/ && $0 ~ re { mark = 1 }
	END { done_hunk(); done_entry(); exit bad }' "$1"
}

# unmarked <patch> <NNNN>: the patch as upstream would hold it, merged without its markers: added lines that are only a
# "DeluQ patch NNNN" comment dropped, and such a comment ending an added line cut off: a // or # comment, or a /* */
# one that runs to the end of the line. A marker in the middle of a line stays. Hunk line counts go stale, so it is
# applied with --recount.
unmarked() {
	awk -v line_re="[[:space:]]*(//|#)[[:space:]]*DeluQ patch $2([^0-9].*)?$" \
		-v block_re="[[:space:]]*/[*][[:space:]]*DeluQ patch $2([^0-9*][^*]*)?[*]/[[:space:]]*$" '
	/^diff --git / { head = 1 } /^@@ / { head = 0 }
	!head && /^\+/ {
		line = substr($0, 2)
		if (line ~ ("^" line_re) || line ~ ("^" block_re)) next
		if (!sub(line_re, "", line)) sub(block_re, "", line)
		print "+" line; next
	}
	{ print }' "$1"
}

# header <patch>: the patch's description, everything before its first diff.
header() { sed '/^diff --git /,$d' "$1"; }

# described <patch>: the header has every field ADR 0006 requires, each with a value. Names each one missing.
FIELDS="Subject|Purpose|Why not host-side|Upstream|Files|Ticket|Test"
described() {
	header "$1" > "$T/header"
	echo "$FIELDS" | tr '|' '\n' | while IFS= read -r f; do
		grep -q "^$f: *[^ ]" "$T/header" || { echo "$1: header has no \"$f:\" line with a value"; echo x >> "$T/undescribed"; }
	done
	[ ! -e "$T/undescribed" ] || { rm -f "$T/undescribed"; return 1; }
}

# wellformed <patch>: the patch is one the scripts can read: git-style diffs, no path with whitespace. Names each fault.
wellformed() {
	awk -v p="$1" '
	/^diff --git / { git = 1; if (NF != 4) { print p ": a path with whitespace in it (" $0 "): rename it"; bad = 1 } }
	END {
		if (!git) { print p ": not a git-style diff (no \"diff --git\" lines): make it with git diff, or engine-patches.sh new"; bad = 1 }
		exit bad
	}' "$1"
}

# series_ok: every name in the series is NNNN-short-name.patch, listed once, a file that exists, no number used twice;
# every .patch in the folder is in the series. Names each fault.
series_ok() {
	ok=0
	patches > "$T/listed"
	grep -vxE '[0-9]{4}-[a-z0-9]+(-[a-z0-9]+)*\.patch' "$T/listed" | sed 's|^|'"$P"'/|; s|$|: not named NNNN-short-name.patch|' |
		grep . && ok=1
	sort "$T/listed" | uniq -d | sed 's|^|'"$P"'/|; s|$|: listed more than once in the series|' | grep . && ok=1
	cut -c1-4 "$T/listed" | sort | uniq -c | awk '$1 > 1 && $2 ~ /^[0-9]{4}$/ { print "patch number " $2 " is used more than once in the series" }' |
		grep . && ok=1
	while IFS= read -r f; do [ -f "$P/$f" ] || { echo "$P/$f: listed in the series, but there is no such file"; ok=1; }; done < "$T/listed"
	for f in "$P"/*.patch; do
		[ -f "$f" ] || continue
		grep -qxF "$(basename "$f")" "$T/listed" || { echo "$f: not in the series (add it, or move it out of $P)"; ok=1; }
	done
	return $ok
}

check() {
	scratch "$1"
	at=$(cat UPSTREAM)
	# The series and the folder must agree, and the patches be readable, before they are replayed.
	bad=0
	series_ok || bad=1
	for p in $(patches); do [ ! -f "$P/$p" ] || wellformed "$P/$p" || bad=1; done
	[ $bad = 0 ] || exit 1
	export GIT_INDEX_FILE="$T/index"
	expect "$at" || exit 1
	bad=0
	for d in src lib; do
		want=$(git write-tree --missing-ok --prefix=deluge/$d/) || exit 1
		have=$(git rev-parse -q --verify "HEAD:deluge/$d") || { echo "deluge/$d: missing from HEAD"; bad=1; continue; }
		git diff-tree -r --name-only "$want" "$have" > "$T/differ" || exit 1
		sed -i "s|^|deluge/$d/|" "$T/differ"
		[ -s "$T/differ" ] || continue
		sed 's/$/: differs from upstream plus the series/' "$T/differ"
		bad=1
	done
	for p in $(patches); do
		marked "$P/$p" || bad=1
		described "$P/$p" || bad=1
	done
	exit $bad
}

# mirror: deluge/src and deluge/lib become upstream's src/ and lib/ at UPSTREAM exactly. read-tree -u, with its own
# index, writes each tree out; from a blobless clone it fetches the blobs in one batch.
mirror() {
	g=$(upgit rev-parse --absolute-git-dir)
	# Both trees must exist before anything is removed.
	for d in src lib; do
		upgit rev-parse -q --verify "$at:$d" > /dev/null || { echo "upstream $at has no $d/ in the clone" >&2; exit 2; }
	done
	for d in src lib; do
		rm -rf "deluge/$d" "$T/mirror"
		mkdir -p "deluge/$d"
		env -u GIT_OBJECT_DIRECTORY -u GIT_ALTERNATE_OBJECT_DIRECTORIES GIT_INDEX_FILE="$T/mirror" \
			git --git-dir="$g" --work-tree="$PWD/deluge/$d" read-tree --reset -u "$at:$d"
	done
}

# apply_series <upstream clone> [<base commit>]: mirror, then each patch in order, three-way. The patch files' context
# is upstream at <base> (default UPSTREAM); with a different base, a patch that applies cleanly is refreshed to
# UPSTREAM's context.
apply_series() {
	scratch "$1"
	at=$(cat UPSTREAM)
	base=$(upgit rev-parse --verify "${2:-$at}^{commit}")
	# Patches the scripts can't read are refused before the tree is touched.
	for p in $(patches); do [ ! -f "$P/$p" ] || wellformed "$P/$p" >&2 || exit 2; done
	# The series on its own base, in a scratch index: every patch's preimage blobs go into the scratch store, so
	# git apply --3way finds them.
	# A patch that doesn't replay on its own base (a conflict committed at the last sync without a refresh, resolved or
	# not) is skipped and named below, and the rest replay without it.
	export GIT_INDEX_FILE="$T/base"
	: > "$T/skip"
	while :; do
		rc=0; expect "$base" 2> "$T/expect-errors" || rc=$?
		[ $rc != 0 ] || break
		[ $rc = 1 ] || { cat "$T/expect-errors" >&2; exit 2; }
		cat "$T/failed-patch" >> "$T/skip"
	done
	mirror
	# The tree as it is applied, in its own index (refreshed, so git apply --index sees the files as unchanged).
	export GIT_INDEX_FILE="$T/work"
	for d in src lib; do git read-tree --prefix=deluge/$d/ "$(upgit rev-parse "$at:$d")"; done
	git update-index -q --refresh > /dev/null || :
	bad=0
	: > "$T/dirty"
	for p in $(patches); do
		n=$(echo "$p" | cut -c1-4)
		if grep -qxF "$p" "$T/skip"; then
			# HEAD's copies of its files, if none has conflict markers left, are a resolution committed without refresh,
			# which the mirror has just overwritten: say how to get it back.
			why="if a resolution was committed without refresh, restore it from history and run refresh"
			marked_up=0; files=""
			for f in $(touched "$P/$p"); do
				git cat-file -e "HEAD:$f" 2> /dev/null || continue
				files="$files $f"
				! git show "HEAD:$f" | grep -q '^<<<<<<< ' || marked_up=1
			done
			[ $marked_up = 1 ] || [ -z "$files" ] ||
				why="HEAD has a resolution committed without refresh: git checkout HEAD --$files, then run refresh"
			echo "conflict: $P/$p (does not replay on $(echo "$base" | cut -c1-12): $why)"
			bad=1
			continue
		fi
		before=$(git write-tree --missing-ok)
		# A file it changes that upstream deleted (or renamed): not applied, the tree left as upstream has it.
		gone=$(preexisting "$P/$p" | while IFS= read -r f; do git cat-file -e ":$f" 2> /dev/null || echo "$f"; done)
		if [ -n "$gone" ]; then
			for f in $gone; do echo "conflict: $P/$p (not applied: $f deleted upstream)"; done
			bad=1
			continue
		fi
		if git apply --index "$P/$p" 2> /dev/null; then state=clean
		elif git apply -R --check "$P/$p" 2> /dev/null; then state=empty
		elif unmarked "$P/$p" "$n" > "$T/unmarked" && git apply -R --check --recount "$T/unmarked" 2> /dev/null; then state=empty
		elif git apply --3way "$P/$p" > "$T/3way" 2>&1; then state=clean
		else state=conflict; fi
		after=$(git write-tree --missing-ok 2> /dev/null || :)
		# A failed three-way merge that left no conflicted file: git's reason, and the tree as it was.
		if [ $state = conflict ] && ! grep -q '^U ' "$T/3way"; then
			echo "conflict: $P/$p (does not apply: $(grep -m1 '^error: ' "$T/3way" | sed 's/^error: //' || :))"
			bad=1
			continue
		fi
		# Upstream already has the change: it reverses cleanly, or merges cleanly to nothing.
		if [ $state = empty ] || { [ $state = clean ] && [ "$after" = "$before" ]; }; then
			echo "conflict: $P/$p (already upstream: remove it from the series)"
			bad=1
		elif [ $state = clean ]; then
			# Refreshed only if no file it touches was left conflicted by a patch before it.
			if [ "$base" != "$at" ] && ! touched "$P/$p" | grep -qxFf "$T/dirty"; then
				refresh_from "$P/$p" "$before" "$after"
			fi
		else
			# Conflicts: markers stay in the files; the work index takes them as they are, so the next patch can apply.
			sed -n 's/^U //p' "$T/3way" > "$T/conflicted"
			sed "s/\$/ (patch $n)/; s/^/conflict: /" "$T/conflicted"
			while IFS= read -r f; do git add -- "$f"; done < "$T/conflicted"
			cat "$T/conflicted" >> "$T/dirty"
			bad=1
		fi
	done
	exit $bad
}

# refresh_from <patch> <tree before> <tree after>: rewrites the patch as its header, then the diff between the trees.
refresh_from() {
	header "$1" > "$T/refreshed"
	body "$2" "$3" >> "$T/refreshed"
	cp "$T/refreshed" "$1"
}

# worktree: the scratch index ($T/after) becomes HEAD with the working tree's deluge/src and deluge/lib.
worktree() {
	export GIT_INDEX_FILE="$T/after"
	git read-tree HEAD
	git add -A -- deluge/src deluge/lib
}

# body <tree before> <tree after>: the diff between them in deluge/src and deluge/lib, as a patch file holds it (upstream's
# blobs it needs fetched first). Fails if there is none.
body() {
	git diff-tree -r --name-only "$1" "$2" -- deluge/src deluge/lib > "$T/changed"
	[ -s "$T/changed" ] || return 1
	while IFS= read -r f; do upgit cat-file blob "$at:${f#deluge/}" > /dev/null 2>&1 || :; done < "$T/changed"
	git diff-tree -p --full-index --no-renames "$1" "$2" -- deluge/src deluge/lib
}

# stale: puts the blobs of the patch files as they were last made into the scratch store, so a patch still in an older
# context can be reversed three-way: the series is replayed, in its own index, on the newest UPSTREAM in the harness's
# history that it replays on (the base of the last sync). Once per run; finding none is not an error here.
stale() {
	[ ! -e "$T/stale-done" ] || return 0
	: > "$T/stale-done"
	keep=$GIT_INDEX_FILE
	export GIT_INDEX_FILE="$T/stale"
	git log --format=%H -- UPSTREAM | while IFS= read -r c; do git show "$c:UPSTREAM" 2> /dev/null || :; done |
		awk '!seen[$0]++' > "$T/bases"
	while IFS= read -r b; do
		upgit rev-parse -q --verify "$b^{commit}" > /dev/null || continue
		! expect "$b" 2> /dev/null || break
	done < "$T/bases"
	export GIT_INDEX_FILE="$keep"
}

# refresh <upstream clone> [NNNN]: rewrites patch NNNN (each patch in turn, without NNNN) from the working tree,
# quilt-style: the diff between upstream at UPSTREAM plus the patches before it, and the tree less the patches after it.
refresh() {
	scratch "$1"
	at=$(cat UPSTREAM)
	if [ -n "${2:-}" ]; then
		todo=$(patches | grep "^$2-") || { echo "no patch $2 in $P/series" >&2; exit 2; }
	else todo=$(patches); fi
	for p in $todo; do
		# After it: the working tree, less the patches after it, reversed from the last.
		worktree
		for q in $(patches | awk -v p="$p" 'f; $0 == p { f = 1 }' | sed -n '1!G;h;$p'); do
			# A later patch still in an older context (left unrefreshed by a sync conflict) reverses out three-way.
			git apply --cached -R "$P/$q" 2> /dev/null || { stale; git apply --cached -R --3way "$P/$q" > "$T/apply-errors" 2>&1; } ||
				{ echo "$P/$q does not reverse out of the tree:" >&2; cat "$T/apply-errors" >&2; exit 1; }
		done
		after=$(git write-tree --missing-ok)
		# Before it: upstream plus the patches before it.
		export GIT_INDEX_FILE="$T/before"
		expect "$at" "$p" || exit 1
		header "$P/$p" > "$T/refreshed"
		body "$(git write-tree --missing-ok)" "$after" >> "$T/refreshed" ||
			{ echo "$P/$p would be empty: remove it from the series instead" >&2; exit 1; }
		cp "$T/refreshed" "$P/$p"
	done
}

# new <upstream clone> NNNN-short-name: the working tree's edits beyond the series become a new last patch, with a
# header to fill in, and join the series.
new() {
	scratch "$1"
	at=$(cat UPSTREAM)
	echo "$2" | grep -qxE '[0-9]{4}-[a-z0-9]+(-[a-z0-9]+)*' || { echo "name it NNNN-short-name (lowercase, hyphens)" >&2; exit 2; }
	! ls $P/"$(echo "$2" | cut -c1-4)"-* > /dev/null 2>&1 || { echo "patch number $(echo "$2" | cut -c1-4) is taken" >&2; exit 2; }
	worktree
	after=$(git write-tree --missing-ok)
	export GIT_INDEX_FILE="$T/before"
	expect "$at" || exit 1
	{ echo "$FIELDS" | tr '|' '\n' | sed 's/$/:/'; echo; } > "$T/new"
	body "$(git write-tree --missing-ok)" "$after" >> "$T/new" || { echo "no edits beyond the series" >&2; exit 1; }
	mkdir -p $P
	cp "$T/new" "$P/$2.patch"
	# On a line of its own, even if the series' last line lacks its newline.
	[ ! -s $P/series ] || [ -z "$(tail -c 1 $P/series)" ] || echo >> $P/series
	echo "$2.patch" >> $P/series
}

cmd=${1:-}; [ $# -gt 0 ] && shift
case $cmd in
check) [ $# = 1 ] || usage; check "$1" ;;
apply) [ $# = 1 ] || [ $# = 2 ] || usage; apply_series "$@" ;;
refresh) [ $# = 1 ] || [ $# = 2 ] || usage; refresh "$@" ;;
new) [ $# = 2 ] || usage; new "$@" ;;
*) usage ;;
esac
