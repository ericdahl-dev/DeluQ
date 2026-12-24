#!/bin/sh
# The flag A/B's passes (Dex ea1nswib, 3lvylvm2): each build's VoiceBench offline curve (the engine's render alone,
# timed; no sound card), the builds interleaved so drift falls on all of them alike. Copied beside scripts/bench-board.sh as
# bench-protocol.sh, so that it runs this: that one tunes the board for the run and puts it back after.
# Env: OUT (results folder), BUILDS (names under this folder's bin/, default all), ROUNDS (3), VOICES (16,64), SECONDS_
#   (2), CARD (a card image with the demo song: also times the song's render; empty: not), BENCH_ARGS
#   (bench-board.sh's CPU pins). Writes OUT/<build>-<round>.csv, .md and env.txt.
set -u
here=$(cd "$(dirname "$0")" && pwd)
: "${OUT:?OUT names the results folder}"; mkdir -p "$OUT"
BUILDS=${BUILDS:-$(ls "$here/bin" | sed -n 's/^VoiceBench-//p' | tr '\n' ' ')}
A="--mode offline --scenario all --settle 2.5 --voices ${VOICES:-16,64} --block 32,128 --seconds ${SECONDS_:-2}"
{ echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"; echo "machine: ${BENCH_MACHINE:-$(hostname)}"; echo "kernel: $(uname -r) $(uname -m)"
  echo "governor: $(cat /sys/devices/system/cpu/cpufreq/policy*/scaling_governor 2> /dev/null | sort -u | tr '\n' ' ')"; echo "loadavg: $(cat /proc/loadavg)"; echo "args: $A ${BENCH_ARGS:-}"
  (cd "$here/bin" && sha256sum VoiceBench-*); } > "$OUT/env.txt"
status=0; r=1; wav=/tmp/flags-ab-$$.wav
# One copy of the card for the whole run (each start-up writes to it a little; the live card is never touched).
if [ -n "${CARD:-}" ]; then
	cp "$CARD" "$OUT/run.img" || { echo "couldn't copy $CARD"; exit 1; }
	trap 'rm -f "$OUT/run.img" "$wav"' EXIT; trap 'exit 143' TERM INT HUP
fi
while [ $r -le "${ROUNDS:-3}" ]; do
	# Odd rounds forward, even rounds backward.
	order=$BUILDS; [ $((r % 2)) = 1 ] || order=$(echo $BUILDS | tr ' ' '\n' | sed '1!G;h;$!d' | tr '\n' ' ')
	for b in $order; do
		"$here/bin/VoiceBench-$b" $A ${BENCH_ARGS:-} --csv "$OUT/$b-$r.csv" > "$OUT/$b-$r.md" 2>&1 || { status=$?; echo "$b round $r: exit $status"; }
	done
	# The demo song itself, offline and as fast as it goes (HeadlessTests' SongRender), on a copy of the card: a short
	# render and a long one, so that start-up and loading, the same in both, cancel out (ab-summary.py).
	if [ -n "${CARD:-}" ]; then
		for b in $order; do for secs in ${SONG_SECONDS:-10 40}; do
			ms=$(HEADLESS_CARD="$OUT/run.img" HEADLESS_RENDER_WAV="$wav" HEADLESS_RENDER_SECONDS=$secs HEADLESS_HDMI_MIRROR=0 \
				taskset -c "${SONG_CPU:-3}" "$here/bin/HeadlessTests-$b" -sg SongRender 2> /dev/null | sed -n 's/^OK (.* \([0-9]*\) ms)$/\1/p')
			[ -n "$ms" ] || { status=1; echo "$b song $secs s, round $r: failed"; }
			echo "$b $r $secs ${ms:-failed} $(sha256sum "$wav" | cut -c1-16)" >> "$OUT/song.txt"
			rm -f "$wav"
		done; done
	fi
	echo "round $r done, loadavg $(cat /proc/loadavg)"; r=$((r + 1))
done
echo "loadavg_end: $(cat /proc/loadavg)" >> "$OUT/env.txt"
exit $status
