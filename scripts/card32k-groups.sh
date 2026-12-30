#!/bin/sh
# HeadlessTests' groups that need a card like a real one's (32 KiB clusters), one a line: the one list that
# scripts/pc-suites.sh (Streaming32K, Card32K) and suites-run.sh (the same two, on the board) read. On the card of
# 512-byte clusters that the suites' other runs use, a test that needs the bigger ones returns early (noRealCard(),
# sampled_song.h) and counts as passed.
#   streaming  the sample streaming groups, and those that record and play from the card
#   rest       every other group with a test that calls noRealCard(), found in the sources so a new one is not forgotten:
#              45 tests in ten groups never ran in CI until 2026-12-26. Not Stress, which is scripts/stress.sh's.
# Usage: scripts/card32k-groups.sh streaming|rest
cd "$(dirname "$0")/.." || exit 2
STREAMING_32K="SampleStreaming SampledSynth AudioClip LinkClock AudioClipRecording ClipExport WavFiles PowerCut SavedMidway TakeEnds FailedTake"
case ${1:-} in
streaming) printf '%s\n' $STREAMING_32K ;;
rest)
	grep -l 'noRealCard()' deluge/tests/unit/headless/*_tests.cpp | xargs sed -nE 's/^TEST_GROUP\(([A-Za-z0-9_]+)\).*/\1/p' |
		sort -u | grep -vxF "$(printf '%s\n' Stress $STREAMING_32K)" ;;
*) echo "usage: $0 streaming|rest" >&2; exit 2 ;;
esac
