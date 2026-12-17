#!/bin/sh
# The nightly upstream sync's steps (.github/workflows/upstream-sync.yml), kept out of the YAML. Three commands:
#
#   prepare <upstream clone> <upstream commit> <out dir>
#     In a checkout with every origin branch fetched. Branch upstream-sync: if origin has one not yet merged into
#     master, it is checked out and master merged into it (a merge commit); otherwise it starts fresh from master. If
#     its UPSTREAM is already the upstream commit, writes moved=false; publish=false unless that branch is origin's,
#     master's UPSTREAM isn't the upstream commit too, and no pull request from it is open (gh, GH_TOKEN with
#     pull-requests read; a failed check fails the run): an earlier publish pushed it, then failed to open one. Then it
#     writes publish=true with old (master's UPSTREAM), new, commits.txt and conflicts.txt (from the branch's last sync
#     commit not in master), and no bundle, so the build runs on the branch as it stands and publish opens the pull
#     request. Otherwise runs upstream-sync.sh, commits the result as github-actions[bot]
#     (conflict markers and all), and writes to <out dir>: moved=true, publish=true, old, new, conflicts.txt,
#     commits.txt (upstream's old..new, "<SHA> <subject>") and upstream-sync.bundle (the branch's new commits). moved
#     and publish go to $GITHUB_OUTPUT too. It runs before the build, so the commits are fixed before any of upstream's
#     code runs.
#
#   pr-text <out dir> <PC suite outcome: success|failure|cancelled|skipped> [PC suite summary.md]  (GitHub's step outcome values; spelling: ok)
#     Runs no git, so the workflow can run it, from a copy made before the build, after upstream's code has run in the
#     checkout. Writes <out dir>/title.txt and body.md for the pull request: upstream old and new SHAs (linked), upstream's
#     commits, conflicts (engine patch conflicts under their own heading), the engine patch check's output if it failed
#     (<out dir>/check-failed.txt, written by the workflow), the PC suite results (with a hint to resave the saved-song
#     golden, card/SAVED/PRE0003.XML, if its byte test failed), and the board checklist line. A conflict, a failed check
#     or a failed PC suite run puts [failing] in the title and says what failed.
#
#   publish <out dir>
#     In a checkout of master with every origin branch fetched, GH_TOKEN set: pushes the bundle's upstream-sync to
#     origin (never --force: a push that isn't a fast-forward is refused), then edits the open pull request from
#     upstream-sync into master, or opens one. With no bundle (an unchanged run recovering a missing pull request),
#     pushes nothing and only opens the pull request if none is open. Never merges.
set -eu
UPSTREAM_URL=https://github.com/SynthstromAudible/DelugeFirmware

prepare() {
	up=$(cd "$1" && pwd); out=$3
	mkdir -p "$out" && out=$(cd "$out" && pwd)
	cd "$(git rev-parse --show-toplevel)"
	new=$(git -C "$up" rev-parse --verify "$2^{commit}")
	git config user.name "github-actions[bot]"
	git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
	have=""
	if git rev-parse -q --verify refs/remotes/origin/upstream-sync > /dev/null &&
		! git merge-base --is-ancestor origin/upstream-sync origin/master; then
		have=origin/upstream-sync
		git checkout -q -B upstream-sync origin/upstream-sync
		git merge -q --no-edit -m "Merge master into upstream-sync" origin/master
	else
		git checkout -q -B upstream-sync origin/master
	fi
	old=$(cat UPSTREAM)
	echo "$old" > "$out/old"; echo "$new" > "$out/new"
	if [ "$old" = "$new" ]; then
		echo "upstream unchanged at $new"
		publish=false
		base=$(git show origin/master:UPSTREAM)
		if [ -n "$have" ] && [ "$base" != "$new" ]; then
			n=$(open_pr) # an assignment, so a failed check fails the run
			if [ -z "$n" ]; then
				echo "upstream-sync has no open pull request: building it and opening one"
				publish=true
				echo "$base" > "$out/old"
				git -C "$up" log --format='%H %s' "$base..$new" > "$out/commits.txt"
				git log -1 --grep='^Sync upstream' --format=%B "origin/master..$have" |
					sed -n '/^Conflicts, committed/,$s/^- //p' > "$out/conflicts.txt"
			fi
		fi
		output publish $publish "$out"
		output moved false "$out"
		return
	fi
	rc=0
	sh scripts/upstream-sync.sh "$up" "$new" > "$out/sync.txt" 2> "$out/sync-errors.txt" || rc=$?
	cat "$out/sync.txt" "$out/sync-errors.txt"
	if [ $rc -gt 1 ]; then
		# A failed run, not a pull request: an error annotation says why (3: upstream rewritten, see upstream-sync.sh).
		echo "::error::upstream-sync.sh failed (exit $rc): $(tr '\n' ' ' < "$out/sync-errors.txt")"
		exit $rc
	fi
	sed -n 's/^conflict: //p' "$out/sync.txt" > "$out/conflicts.txt"
	git -C "$up" log --format='%H %s' "$old..$new" > "$out/commits.txt"
	# src, lib and tests, and the engine patches the sync refreshed (deluge/patches only if the harness has one).
	git add -A -- UPSTREAM deluge/src deluge/lib deluge/tests
	[ ! -d deluge/patches ] || git add -A -- deluge/patches
	{
		echo "Sync upstream DelugeFirmware main to $(echo "$new" | cut -c1-12)"
		echo
		echo "Upstream $old -> $new."
		if [ -s "$out/conflicts.txt" ]; then
			echo
			echo "Conflicts, committed with their markers, to resolve on this branch:"
			sed 's/^/- /' "$out/conflicts.txt"
		fi
	} > "$out/message.txt"
	git commit -q -F "$out/message.txt"
	git bundle create -q "$out/upstream-sync.bundle" upstream-sync --not origin/master ${have:+$have}
	output publish true "$out"
	output moved true "$out"
}

# open_pr: the number of the open pull request from this repository's upstream-sync into master, if any. A fork's
# branch of the same name doesn't count.
open_pr() {
	gh pr list --head upstream-sync --base master --state open --json number,isCrossRepository \
		--jq 'map(select(.isCrossRepository | not))[0].number // empty'
}

# output <name> <value> <out dir>: in <out dir>/<name>, and in $GITHUB_OUTPUT if there is one.
output() {
	echo "$2" > "$3/$1"
	if [ -n "${GITHUB_OUTPUT:-}" ]; then echo "$1=$2" >> "$GITHUB_OUTPUT"; fi
}

# as_list: conflict lines as a markdown list, each path in a code span.
as_list() { sed 's/^\(deluge[^ ]*\)\(.*\)$/- `\1`\2/'; }

pr_text() {
	out=$1; outcome=$2; summary=${3:-}
	old=$(cat "$out/old"); new=$(cat "$out/new")
	short() { echo "$1" | cut -c1-7; }
	failing=""
	[ -s "$out/conflicts.txt" ] && failing="the sync conflicted in $(wc -l < "$out/conflicts.txt") file(s)"
	[ ! -e "$out/check-failed.txt" ] || failing="${failing:+$failing; }the engine patch check failed"
	[ "$outcome" = success ] || failing="${failing:+$failing; }the PC suites did not pass ($outcome)"
	echo "${failing:+[failing] }Upstream sync: DelugeFirmware $(short "$old") -> $(short "$new")" > "$out/title.txt"
	{
		echo "Nightly sync of upstream DelugeFirmware \`main\` (README.md, \"Nightly upstream sync\")."
		echo
		[ -z "$failing" ] || { echo "**Failing:** $failing."; echo; }
		echo "- Upstream: [\`$(short "$old")\`]($UPSTREAM_URL/commit/$old) -> [\`$(short "$new")\`]($UPSTREAM_URL/commit/$new) ([compare]($UPSTREAM_URL/compare/$old...$new))"
		echo "- \`deluge/src\` and \`deluge/lib\` mirror upstream, plus the engine patch series (\`deluge/patches\`, ADR 0006); \`deluge/tests\` carries upstream's own changes, three-way."
		echo
		echo "### Upstream commits"
		echo
		# Each subject in a code span: no mentions, no links to this repository's issues.
		while read -r sha subject; do
			echo "- [\`$(short "$sha")\`]($UPSTREAM_URL/commit/$sha) \`$(printf '%s' "$subject" | tr '`' "'")\`"
		done < "$out/commits.txt"
		echo
		echo "### Conflicts"
		echo
		if [ -s "$out/conflicts.txt" ]; then
			echo "Committed with their markers; resolve them on this branch:"
			# Engine patch conflicts (ADR 0006: a patch's file, or a file a patch touches) under their own heading.
			patch_re='^deluge/patches/|\(patch [0-9]{4}\)$'
			if grep -qvE "$patch_re" "$out/conflicts.txt"; then
				echo
				grep -vE "$patch_re" "$out/conflicts.txt" | as_list
			fi
			if grep -qE "$patch_re" "$out/conflicts.txt"; then
				echo
				echo "#### Engine patches"
				echo
				echo "Fix each, then \`scripts/engine-patches.sh refresh <upstream clone> NNNN\` (README.md, \"Nightly upstream sync\")."
				echo
				grep -E "$patch_re" "$out/conflicts.txt" | as_list
			fi
		else
			echo "None."
		fi
		echo
		# engine-patches.sh check's output, if it failed: file and patch names from upstream's tree, so in a code block,
		# backticks stripped, as the suite summary below.
		if [ -e "$out/check-failed.txt" ]; then
			echo "### Engine patch check"
			echo
			echo "\`scripts/engine-patches.sh check\` failed: \`deluge/src\` and \`deluge/lib\` are not upstream plus the series."
			echo
			echo '```'; tr -d '`' < "$out/check-failed.txt"; echo '```'
			echo
		fi
		echo "### PC suites"
		echo
		# The summary was written in the container upstream's code ran in: a code block, backticks stripped, so it
		# can't close the block, mention anyone or link anything.
		if [ -n "$summary" ] && [ -s "$summary" ]; then echo '```'; tr -d '`' < "$summary"; echo '```'
		else echo "No results: the PC suite run ended $outcome."; fi
		echo
		# The saved-song golden's byte test failing most likely means upstream changed what a song saves.
		if [ -n "$summary" ] && grep -qF ASongWithNothingPastSection23SavesTheSameBytesAsBeforeThePatch "$summary" 2> /dev/null; then
			echo "**Saved-song golden:** \`ASongWithNothingPastSection23SavesTheSameBytesAsBeforeThePatch\` failed, which most likely means upstream changed what a song saves. Check the difference is upstream's, then resave \`deluge/tests/unit/headless/card/SAVED/PRE0003.XML\` on this branch (README.md, \"Nightly upstream sync\", \"The saved-song golden\")."
			echo
		fi
		echo "### Before merging"
		echo
		echo "- [ ] Board: all five suites pass natively on the UNO Q (run by hand)"
		echo
		echo "On omarchy-black, with this branch checked out: \`./suites-run.sh\`"
	} > "$out/body.md"
}

publish() {
	out=$(cd "$1" && pwd)
	cd "$(git rev-parse --show-toplevel)"
	bundle=$out/upstream-sync.bundle
	if [ -e "$bundle" ]; then
		git fetch -q "$bundle" "+refs/heads/upstream-sync:refs/sync/upstream-sync"
		auth=$(printf 'x-access-token:%s' "$GH_TOKEN" | base64 | tr -d '\n')
		git -c "http.https://github.com/.extraheader=AUTHORIZATION: basic $auth" \
			push -q origin refs/sync/upstream-sync:refs/heads/upstream-sync
	fi
	n=$(open_pr)
	if [ -n "$n" ]; then
		[ -e "$bundle" ] || return 0
		gh pr edit "$n" --title "$(cat "$out/title.txt")" --body-file "$out/body.md"
	else
		gh pr create --head upstream-sync --base master --title "$(cat "$out/title.txt")" --body-file "$out/body.md"
	fi
}

cmd=${1:-}; [ $# -gt 0 ] && shift
case $cmd in
prepare) [ $# = 3 ] || { echo "usage: $0 prepare <upstream clone> <upstream commit> <out dir>" >&2; exit 2; }; prepare "$@" ;;
pr-text) [ $# -ge 2 ] || { echo "usage: $0 pr-text <out dir> <outcome> [summary.md]" >&2; exit 2; }; pr_text "$@" ;;
publish) [ $# = 1 ] || { echo "usage: $0 publish <out dir>" >&2; exit 2; }; publish "$@" ;;
*) echo "usage: $0 prepare|pr-text|publish ..." >&2; exit 2 ;;
esac
