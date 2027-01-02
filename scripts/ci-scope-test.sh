#!/bin/sh
# Checks ci-scope.sh in scratch git repositories laid out as actions/checkout leaves a pull request: HEAD is the merge of
# the branch into its base. Needs sh and git.
# Usage: scripts/ci-scope-test.sh
cd "$(dirname "$0")" || exit 1
SCOPE=$PWD/ci-scope.sh; ROOT=$(cd .. && pwd)
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
G="git -c user.name=t -c user.email=t@example.com -c commit.gpgsign=false"

# expect <case> <run|skip> <event>: ci-scope.sh's answer in the current folder.
expect() {
	got=$(sh "$SCOPE" "$3" 2> /dev/null); rc=$?
	if [ $rc = 0 ] && [ "$got" = "suites=$2" ]; then echo "PASS $1"; else echo "FAIL $1: '$got' (exit $rc), not suites=$2"; failed=1; fi
}

# pr <case> <run|skip> <file...>: a pull request that changes these files (added, or changed where the base has them),
# while the base moved on in the engine.
pr() {
	c=$1; want=$2; shift 2
	mkdir "$T/$c" && cd "$T/$c" && $G init -q -b master
	mkdir -p deluge/src docs && echo a > deluge/src/moved.cpp && echo a > docs/a.md && $G add . && $G commit -qm base
	$G checkout -qb branch
	for f in "$@"; do mkdir -p "$(dirname "$f")"; echo changed >> "$f"; done
	$G add . && $G commit -qm change
	$G checkout -q master && echo b > deluge/src/moved.cpp && $G commit -qam "base moves on"
	$G merge -q --no-ff -m merge branch
	expect "$c" "$want" pull_request
}

pr site skip site/index.html
pr docs skip docs/manual.md docs/benchmarks/data/run/offline.csv
pr markdown skip README.md GLOSSARY.md
pr engine-readme skip deluge/tests/unit/firmware/README.md
pr engine-source run deluge/src/a.cpp
pr docs-and-source run docs/manual.md deluge/tests/unit/a_tests.cpp
pr workflow run .github/workflows/pc-suites.yml
pr script run scripts/pc-suites.sh
pr script-for-docs run docs/a.md scripts/bench-summary.py
# The card image is made from everything in card/, and the rest of deluge/ is the build's.
pr card-markdown run deluge/tests/unit/headless/card/README.md
pr engine-other-markdown run deluge/tests/unit/notes.md
# Looks like a doc's path, isn't one.
pr lookalike run docs.cpp
pr odd-name run "$(printf 'deluge/src/docs\n.md')"

# A file moved out of the engine into docs/ is a change to the engine.
mkdir "$T/moved" && cd "$T/moved" && $G init -q -b master
mkdir -p deluge/src docs && seq 50 > deluge/src/a.cpp && $G add . && $G commit -qm base
$G checkout -qb branch && $G mv deluge/src/a.cpp docs/a.md && $G commit -qm move
$G checkout -q master && $G merge -q --no-ff -m merge branch
expect moved-out-of-the-engine run pull_request

# Anything unclear runs everything.
cd "$T/site" || exit 1
expect push-to-master run push
expect no-event run ""
git clone -q --depth 1 "file://$T/site" "$T/shallow" && cd "$T/shallow" && expect no-parents-to-compare run pull_request
cd "$T/site" && $G checkout -q branch && expect not-a-merge run pull_request
$G checkout -q master && $G commit -q --allow-empty -m side && $G checkout -qb empty && $G commit -q --allow-empty -m e &&
	$G checkout -q master && $G merge -q --no-ff -m merge empty && expect nothing-changed run pull_request
mkdir "$T/none" && cd "$T/none" && GIT_CEILING_DIRECTORIES=$T && export GIT_CEILING_DIRECTORIES && expect not-a-repository run pull_request

# What is skipped must not read what may change: no string in the suites' sources, their build or the tests that run in the
# image names a path in docs/ or site/. If one must, ci-scope.sh has to run everything for that file.
cd "$ROOT" || exit 1
reads=$(grep -rnE --include='*.cpp' --include='*.h' --include='*.cmake' --include=CMakeLists.txt \
	'^[^#/]*["/ ](docs|site)/' deluge/tests/unit deluge/tests/section_reorder deluge/tests/CMakeLists.txt | grep -vE '//.*(docs|site)/'
	grep -nE '^[^#]*(docs|site)/' scripts/pc-suites.sh board-scripts-test.sh hdmi-kiosk-board-test.sh board-tuning-test.sh scripts/card-image-test.sh scripts/card-image.sh)
if [ -z "$reads" ]; then echo "PASS suites-read-no-docs"; else echo "FAIL suites-read-no-docs:"; echo "$reads"; failed=1; fi

# Both required jobs always start (no paths filter), and ask before the suites.
for w in pc-suites armhf-cross; do
	f=.github/workflows/$w.yml
	if ! grep -qE '^ *paths(-ignore)?:' $f && grep -q 'sh scripts/ci-scope.sh' $f && grep -q "fetch-depth: 2" $f
	then echo "PASS $w-asks"; else echo "FAIL $w-asks"; failed=1; fi
	# Every step after the question is skipped with the suites: by the answer, or by the suites' step not having run.
	# (The job summary's steps run always, and pass with nothing to show.)
	open=$(awk '
		function done() { if (asked && step != "" && !gated) print step }
		# A job that runs something in an image has to ask. The last one only looks at how the others ended.
		function over() { done(); if (image && !asked) print "a job that never asks: " job }
		/^  [a-z-]+:$/ { over(); job = $1; asked = 0; image = 0; step = "" }
		/^ +docker run|build-push-action/ { image = 1 }
		/^      - / { done(); if (scope) asked = 1; scope = 0; step = $0; gated = 0 }
		/^        id: scope$/ { scope = 1 }
		/^        if: .*(steps\.scope\.outputs\.suites != .skip.|\.outcome != .skipped.|steps\.trim\.outputs\.save == .true.)/ || /GITHUB_STEP_SUMMARY.*\|\| true/ { gated = 1 }
		END { over() }' $f)
	if [ -z "$open" ]; then echo "PASS $w-skips-every-step"; else echo "FAIL $w-skips-every-step: $open"; failed=1; fi
done
exit $failed
