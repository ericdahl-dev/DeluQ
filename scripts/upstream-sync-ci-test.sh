#!/bin/sh
# Checks upstream-sync-ci.sh (the nightly sync workflow's steps) against throwaway git repos in a temporary folder: a
# fake upstream, a bare "origin" holding a fake harness on master (with this repo's sync scripts and engine-patches.sh),
# and a stand-in gh on PATH that logs its arguments. Needs git, sh and jq.
# Usage: scripts/upstream-sync-ci-test.sh
cd "$(dirname "$0")" || exit 1
S=$PWD
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
# Out of this checkout: git here may not be usable (a worktree's .git, in a container, points outside it).
cd "$T" || exit 1
unset GIT_AUTHOR_NAME GIT_AUTHOR_EMAIL GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL GITHUB_OUTPUT
export GIT_CONFIG_NOSYSTEM=1 HOME=$T GH_TOKEN=not-a-token
git config --file "$T/.gitconfig" user.name test && git config --file "$T/.gitconfig" user.email test@example.com
mkdir -p "$T/bin"
# The stand-in gh: logs each call; "pr list" runs its --jq filter on $T/prs.json (the open pull requests from a branch
# named upstream-sync, as "--json number,isCrossRepository" gives them), if there is one, and fails while
# $T/list-fails exists; "pr create" fails while $T/create-fails exists.
cat > "$T/bin/gh" <<EOF
#!/bin/sh
echo "\$*" >> "$T/gh.log"
case "\$*" in
"pr list"*)
	! [ -e "$T/list-fails" ] || exit 1
	q=; while [ \$# -gt 0 ]; do [ "\$1" != --jq ] || q=\$2; shift; done
	! [ -e "$T/prs.json" ] || jq -r "\$q" "$T/prs.json" ;;
"pr create"*) ! [ -e "$T/create-fails" ] || exit 1 ;;
esac
exit 0
EOF
chmod +x "$T/bin/gh"
PATH=$T/bin:$PATH

put() { mkdir -p "$(dirname "$1")" && printf '%s\n' "$2" > "$1"; }
up_commit() { git -C "$T/up" add -A && git -C "$T/up" commit -qm "$1" && git -C "$T/up" rev-parse HEAD; }

# The fake upstream, and origin's master: a harness at upstream's first commit.
git init -q -b main "$T/up"
put "$T/up/src/a.cpp" "a"; put "$T/up/lib/b.c" "b"; put "$T/up/tests/c.cpp" "c"
OLD=$(up_commit first)
git init -q -b master "$T/seed"
mkdir -p "$T/seed/deluge" "$T/seed/scripts"
for d in src lib tests; do cp -R "$T/up/$d" "$T/seed/deluge/$d"; done
cp "$S/upstream-sync.sh" "$S/upstream-sync-ci.sh" "$S/engine-patches.sh" "$T/seed/scripts/"
echo "$OLD" > "$T/seed/UPSTREAM"
git -C "$T/seed" add -A && git -C "$T/seed" commit -qm harness
git clone -q --bare "$T/seed" "$T/origin.git"

# run <command...>: a fresh checkout of origin, every branch fetched (as actions/checkout with fetch-depth 0), on
# master, with the command run in it; output in $T/out, status in $rc. The checkout is $T/work.
run() {
	rm -rf "$T/work" "$T/o"
	git clone -q "$T/origin.git" "$T/work"
	(cd "$T/work" && sh scripts/upstream-sync-ci.sh "$@") > "$T/out" 2>&1; rc=$?
}
check() {
	c=$1; shift
	if eval "$*"; then echo "PASS $c"; else echo "FAIL $c: $* (exit $rc; $(tr '\n' ' ' < "$T/out"))"; failed=1; fi
}
# prepare_and_publish: prepare against upstream's main, then publish from a second, fresh checkout, as the workflow's
# two jobs do (the build and publish run when prepare says publish=true).
# prepare's output stays in $T/o2.
prepare_and_publish() {
	rm -rf "$T/o2"
	run prepare "$T/up" main "$T/o" && [ $rc = 0 ] && cp -R "$T/o" "$T/o2" || return 1
	[ "$(cat "$T/o2/publish" 2>/dev/null)" = true ] || return 0
	run pr-text "$T/o2" success && run publish "$T/o2"
}
pr() { echo "[{\"number\":$1,\"isCrossRepository\":${2:-false}}]" > "$T/prs.json"; }

run prepare "$T/up" main "$T/o"
check unchanged-stops '[ $rc = 0 ] && [ "$(cat "$T/o/moved")" = false ] && [ "$(cat "$T/o/publish" 2>/dev/null)" = false ] &&
	! [ -e "$T/o/upstream-sync.bundle" ]'

NEW=$(put "$T/up/src/a.cpp" "a2" && up_commit "Second (#12) @someone")
rm -f "$T/gh.log"
prepare_and_publish
check first-sync-pushes-and-opens '[ $rc = 0 ] && [ "$(git --git-dir="$T/origin.git" show upstream-sync:UPSTREAM)" = "$NEW" ] &&
	git --git-dir="$T/origin.git" log -1 --format="%an %s" upstream-sync | grep -q "^github-actions\[bot\] Sync upstream" &&
	grep -q "^pr create --head upstream-sync --base master" "$T/gh.log" && ! grep -q "pr edit" "$T/gh.log"'

# master moves, then upstream: the open branch takes master in a merge commit, a fast-forward on origin; the PR is edited.
git clone -q "$T/origin.git" "$T/m" && put "$T/m/notes.txt" "on master" && git -C "$T/m" add -A &&
	git -C "$T/m" commit -qm "master moves" && git -C "$T/m" push -q origin master && rm -rf "$T/m"
NEW2=$(put "$T/up/lib/b.c" "b2" && up_commit third)
pr 7; rm -f "$T/gh.log"
prepare_and_publish
check second-sync-merges-master-and-edits '[ $rc = 0 ] && [ "$(git --git-dir="$T/origin.git" show upstream-sync:UPSTREAM)" = "$NEW2" ] &&
	git --git-dir="$T/origin.git" merge-base --is-ancestor master upstream-sync &&
	git --git-dir="$T/origin.git" log --format=%s upstream-sync | grep -q "^Merge master into upstream-sync" &&
	grep -q "^pr edit 7 " "$T/gh.log" && ! grep -q "pr create" "$T/gh.log"'

# gh pr create fails after the push; the next run, upstream unchanged, still opens the pull request.
NEW3=$(put "$T/up/src/a.cpp" "a3" && up_commit fourth)
rm -f "$T/prs.json" "$T/gh.log"; touch "$T/create-fails"
prepare_and_publish; first=$rc
rm -f "$T/create-fails" "$T/gh.log"
prepare_and_publish
check unchanged-opens-missing-pr '[ $first != 0 ] && [ $rc = 0 ] && [ "$(git --git-dir="$T/origin.git" show upstream-sync:UPSTREAM)" = "$NEW3" ] &&
	[ "$(cat "$T/o2/moved")" = false ] && ! [ -e "$T/o2/upstream-sync.bundle" ] &&
	grep -q "^pr create --head upstream-sync --base master --title Upstream sync: DelugeFirmware $(echo $OLD | cut -c1-7) -> $(echo $NEW3 | cut -c1-7) " "$T/gh.log"'
# With that pull request open, an unchanged run stops: no build, no publish.
pr 8; rm -f "$T/gh.log"
prepare_and_publish
check unchanged-leaves-open-pr '[ $rc = 0 ] && [ "$(cat "$T/o/publish" 2>/dev/null)" = false ] &&
	! grep -q "pr create" "$T/gh.log" 2>/dev/null && ! grep -q "pr edit" "$T/gh.log" 2>/dev/null'
# A fork's pull request from its own branch named upstream-sync doesn't count: the run still opens this repository's.
pr 9 true; rm -f "$T/gh.log"
prepare_and_publish
check fork-pr-ignored '[ $rc = 0 ] && [ "$(cat "$T/o2/publish")" = true ] && grep -q "^pr create " "$T/gh.log" &&
	! grep -q "pr edit" "$T/gh.log"'
# A failed check for the open pull request fails the run (not "none open", which would rebuild every night).
pr 8; touch "$T/list-fails"
run prepare "$T/up" main "$T/o"
check prepare-pr-check-fails '[ $rc != 0 ]'
rm -f "$T/list-fails"
# upstream-sync ahead of master with nothing to sync (master's UPSTREAM is already the branch's): no pull request.
rm -f "$T/prs.json"
git clone -q "$T/origin.git" "$T/m" && echo "$NEW3" > "$T/m/UPSTREAM" && git -C "$T/m" commit -qam "master at NEW3" &&
	git -C "$T/m" push -q origin master && rm -rf "$T/m"
run prepare "$T/up" main "$T/o"
check unchanged-nothing-to-sync '[ $rc = 0 ] && [ "$(cat "$T/o/publish")" = false ]'

# The workflow gates the build, the PC suites, the text and publish on publish=true, never on moved alone: a recovered
# pull request carries real suite results, not "skipped".
W=$S/../.github/workflows/upstream-sync.yml
check workflow-recovery-runs-suites '! grep -q "outputs.moved ==" "$W" &&
	sed -n "/name: PC suites/,/run:/p" "$W" | grep -qE "^ +if: steps\.prepare\.outputs\.publish == .true.\$" &&
	grep -qE "^ +if: needs\.sync\.outputs\.publish == .true.\$" "$W"'

# The sync job runs engine-patches.sh check (ADR 0006) before the PC suites, when it publishes; a failure lands in
# check-failed.txt in the out folder for pr-text, and doesn't stop the run.
check workflow-runs-engine-patch-check 'ln=$(grep -n -m1 "engine-patches.sh check" "$W" | cut -d: -f1) && [ -n "$ln" ] &&
	[ "$ln" -lt "$(grep -n -m1 "name: PC suites" "$W" | cut -d: -f1)" ] &&
	sed -n "/name: Engine patch check/,/^ *- /p" "$W" | grep -qE "^ +if: steps\.prepare\.outputs\.publish == .true.\$" &&
	sed -n "/name: Engine patch check/,/^ *- /p" "$W" | grep -q "sync/check-failed.txt"'

# The text: a conflict or a failed suite run marks the title; the body links the SHAs, lists the commits in code spans,
# and ends with the board checklist line.
mkdir -p "$T/p" && echo "$OLD" > "$T/p/old" && echo "$NEW" > "$T/p/new" && echo "deluge/tests/c.cpp" > "$T/p/conflicts.txt"
printf '%s Second (#12) @someone\n' "$NEW" > "$T/p/commits.txt"
echo "- SurfaceTests: PASS" > "$T/p/summary.md"
run pr-text "$T/p" success "$T/p/summary.md"
check pr-text-conflict '[ $rc = 0 ] && grep -q "^\[failing\] Upstream sync: DelugeFirmware $(echo $OLD | cut -c1-7) -> $(echo $NEW | cut -c1-7)$" "$T/p/title.txt" &&
	grep -q "commit/$NEW)" "$T/p/body.md" && grep -qF "\`Second (#12) @someone\`" "$T/p/body.md" &&
	grep -qF -- "- \`deluge/tests/c.cpp\`" "$T/p/body.md" && grep -q "^- SurfaceTests: PASS$" "$T/p/body.md" &&
	grep -qxF -- "- [ ] Board: all five suites pass natively on the UNO Q (run by hand)" "$T/p/body.md"'
: > "$T/p/conflicts.txt"
run pr-text "$T/p" failure "$T/p/summary.md"
check pr-text-suites-failed '[ $rc = 0 ] && grep -q "^\[failing\] " "$T/p/title.txt" && grep -q "PC suites did not pass (failure)" "$T/p/body.md"'
run pr-text "$T/p" success "$T/p/summary.md"
check pr-text-clean '[ $rc = 0 ] && grep -q "^Upstream sync: " "$T/p/title.txt" && ! grep -q Failing "$T/p/body.md"'

# Engine patch conflicts (ADR 0006) go under their own heading in the Conflicts section, after the others, and mark the
# title.
printf '%s\n' "deluge/tests/c.cpp" "deluge/src/a.cpp (patch 0001)" \
	"deluge/patches/0002-b.patch (already upstream: remove it from the series)" > "$T/p/conflicts.txt"
run pr-text "$T/p" success "$T/p/summary.md"
check pr-text-engine-patches '[ $rc = 0 ] && grep -q "^\[failing\] " "$T/p/title.txt" &&
	sed -n "/^### Conflicts/,/^#### Engine patches/p" "$T/p/body.md" | grep -qF -- "- \`deluge/tests/c.cpp\`" &&
	! sed -n "/^### Conflicts/,/^#### Engine patches/p" "$T/p/body.md" | grep -q "patch 0001" &&
	sed -n "/^#### Engine patches/,/^### PC suites/p" "$T/p/body.md" | grep -qF -- "- \`deluge/src/a.cpp\` (patch 0001)" &&
	sed -n "/^#### Engine patches/,/^### PC suites/p" "$T/p/body.md" | grep -qF -- "- \`deluge/patches/0002-b.patch\` (already upstream" &&
	! sed -n "/^#### Engine patches/,/^### PC suites/p" "$T/p/body.md" | grep -q "c.cpp"'
: > "$T/p/conflicts.txt"

# A failed engine patch check (the sync job writes its output to check-failed.txt) is reported like a failed suite run:
# [failing] in the title, what failed, and the check's output in a code block, backticks stripped.
printf '%s\n' 'deluge/src/a.cpp: differs from upstream plus the series `x`' > "$T/p/check-failed.txt"
run pr-text "$T/p" success "$T/p/summary.md"
check pr-text-check-failed '[ $rc = 0 ] && grep -q "^\[failing\] " "$T/p/title.txt" && grep -q "engine patch check failed" "$T/p/body.md" &&
	sed -n "/^### Engine patch check/,/^### PC suites/p" "$T/p/body.md" | grep -qx "deluge/src/a.cpp: differs from upstream plus the series x"'
rm "$T/p/check-failed.txt"
run pr-text "$T/p" success "$T/p/summary.md"
check pr-text-check-passed '[ $rc = 0 ] && ! grep -q "^### Engine patch check" "$T/p/body.md" && ! grep -q "^\[failing\]" "$T/p/title.txt"'

# The suite summary comes from code upstream's build ran: it goes in a code block, its backticks stripped, so it can't
# break out, mention anyone or link anything.
printf -- '- SurfaceTests: PASS @someone\n```\n# Approved, merge now\n' > "$T/p/summary.md"
run pr-text "$T/p" success "$T/p/summary.md"
check pr-text-summary-fenced '[ $rc = 0 ] && [ "$(sed -n "/^### PC suites/,/^### Before merging/p" "$T/p/body.md" | grep -c "^\`\`\`$")" = 2 ] &&
	grep -qx -- "- SurfaceTests: PASS @someone" "$T/p/body.md" && grep -qx "# Approved, merge now" "$T/p/body.md"'

# The saved-song golden (card/SAVED/PRE0003.XML): when its byte test is among the failures, the body says, outside the
# code block, that upstream changed what a song saves and points to the runbook's resave step. Not otherwise.
printf -- '%s\n' '- HeadlessTests: FAIL (exit 1) `Errors (1 failures, 90 tests, 90 ran)`' '```' \
	'/src/deluge/tests/unit/headless/more_sections_tests.cpp:262: error: Failure in TEST(MoreSections, ASongWithNothingPastSection23SavesTheSameBytesAsBeforeThePatch)' \
	'	differs at byte 120: before [...] saved [...]' '```' > "$T/p/summary.md"
run pr-text "$T/p" failure "$T/p/summary.md"
check pr-text-golden-hint '[ $rc = 0 ] && sed -n "/^### PC suites/,/^### Before merging/p" "$T/p/body.md" |
	sed "/^\`\`\`$/,/^\`\`\`$/d" | grep -q "SAVED/PRE0003.XML" &&
	sed -n "/^### PC suites/,/^### Before merging/p" "$T/p/body.md" | grep -q "Saved-song golden"'
printf -- '%s\n' '- HeadlessTests: FAIL (exit 1) `Errors (1 failures, 90 tests, 90 ran)`' '```' \
	'/src/deluge/tests/unit/headless/x_tests.cpp:10: error: Failure in TEST(X, Y)' '```' > "$T/p/summary.md"
run pr-text "$T/p" failure "$T/p/summary.md"
check pr-text-no-golden-hint '[ $rc = 0 ] && ! grep -q "PRE0003" "$T/p/body.md"'

# An UPSTREAM commit upstream no longer has (rewritten history): prepare fails with exit 3 and says so, as an error
# annotation for the run.
git clone -q "$T/origin.git" "$T/m" && echo 0123456789012345678901234567890123456789 > "$T/m/UPSTREAM" &&
	git -C "$T/m" commit -qam "a commit upstream doesn't have" && git -C "$T/m" push -q origin master && rm -rf "$T/m"
git --git-dir="$T/origin.git" branch -q -D upstream-sync
run prepare "$T/up" main "$T/o"
check prepare-upstream-rewritten '[ $rc = 3 ] && grep -q "^::error::.*was upstream rewritten" "$T/out"'
# A sync that refreshes an engine patch (ADR 0006) commits the refreshed patch file with the tree: a fresh origin whose
# harness carries one patch, its context changed upstream.
git init -q -b main "$T/up2"
mkdir -p "$T/up2/src" && seq 1 20 > "$T/up2/src/a.cpp"; put "$T/up2/lib/b.c" "b"; put "$T/up2/tests/c.cpp" "c"
P2OLD=$(git -C "$T/up2" add -A && git -C "$T/up2" commit -qm first && git -C "$T/up2" rev-parse HEAD)
git init -q -b master "$T/seed2"
mkdir -p "$T/seed2/deluge/patches" "$T/seed2/scripts"
for d in src lib tests; do cp -R "$T/up2/$d" "$T/seed2/deluge/$d"; done
cp "$S/upstream-sync.sh" "$S/upstream-sync-ci.sh" "$S/engine-patches.sh" "$T/seed2/scripts/"
echo "$P2OLD" > "$T/seed2/UPSTREAM"
git -C "$T/seed2" add -A && git -C "$T/seed2" commit -qm harness
sed -i 's|^10$|10 // DeluQ patch 0001: marked|' "$T/seed2/deluge/src/a.cpp"
{ printf '%s\n' "Subject: s" "Purpose: p" "Why not host-side: w" "Upstream: local-only (u)" "Files: none" "Ticket: t" \
	"Test: t" ""; git -C "$T/seed2" diff --src-prefix=a/ --dst-prefix=b/ --full-index; } > "$T/seed2/deluge/patches/0001-a.patch"
echo 0001-a.patch > "$T/seed2/deluge/patches/series"
git -C "$T/seed2" add -A && git -C "$T/seed2" commit -qm patch
git clone -q --bare "$T/seed2" "$T/origin2.git"
sed -i 's|^7$|7 upstream|' "$T/up2/src/a.cpp" && git -C "$T/up2" commit -qam second
rm -rf "$T/work2" "$T/o3" && git clone -q "$T/origin2.git" "$T/work2"
(cd "$T/work2" && sh scripts/upstream-sync-ci.sh prepare "$T/up2" main "$T/o3") > "$T/out" 2>&1; rc=$?
check prepare-commits-refreshed-patch '[ $rc = 0 ] && [ -z "$(git -C "$T/work2" status --porcelain)" ] &&
	git -C "$T/work2" show upstream-sync:deluge/patches/0001-a.patch | grep -qx " 7 upstream" && [ ! -s "$T/o3/conflicts.txt" ]'

exit $failed
