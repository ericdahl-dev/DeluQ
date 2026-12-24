#!/bin/sh
# Whether a CI run builds and runs the engine suites, or skips them because nothing it changes can reach them: a pull
# request that changes only the site, docs or Markdown. pc-suites.yml and armhf-cross.yml ask it inside their jobs, not
# with a paths filter: both are required checks, and a required check that never starts blocks the merge.
# Prints suites=run or suites=skip (for $GITHUB_OUTPUT), and why on stderr. Always exits 0: anything unclear is a run.
# The scripts' tests, the benchmark tables' checks and the engine patch check don't ask; they run every time.
# Run in the checkout of a pull request: HEAD is GitHub's merge of the branch into its base, so what the pull request
# changes is HEAD against its first parent (actions/checkout with fetch-depth: 2).
# Usage: scripts/ci-scope.sh <event name>
# Tests: scripts/ci-scope-test.sh.

answer() { echo "ci-scope: $2" >&2; echo "suites=$1"; exit 0; }

# reaches_suites <path>: whether a change to this file can change what the suites build or do. Only what is known not to
# returns 1. docs/ holds scripts and data too, but only the checks that run every time use them. In deluge/ only the
# READMEs are safe: the rest is the build's, and everything in card/ goes on the card image the suites play from.
reaches_suites() {
	case $1 in
	deluge/tests/unit/headless/card/*) return 0 ;;
	deluge/*/README.md) return 1 ;;
	deluge/*) return 0 ;;
	site/* | docs/* | *.md) return 1 ;;
	esac
	return 0
}

[ "${1:-}" = pull_request ] || answer run "not a pull request (${1:-no event}): everything runs"
git rev-parse -q --verify 'HEAD^2' > /dev/null 2>&1 || answer run "HEAD isn't a pull request's merge: everything runs"
# --no-renames: a file moved out of the engine shows as deleted there. An odd name comes quoted, and matches nothing safe.
files=$(git diff --no-renames --name-only 'HEAD^1' HEAD 2> /dev/null) || answer run "the diff failed: everything runs"
[ -n "$files" ] || answer run "no changed files found: everything runs"
hit=$(printf '%s\n' "$files" | while IFS= read -r f; do if reaches_suites "$f"; then echo "$f"; break; fi; done)
[ -z "$hit" ] || answer run "$hit can reach the engine suites: everything runs"
answer skip "only the site, docs and Markdown change: the engine suites are skipped"
