#!/bin/sh
# board-run.sh <HeadlessTests> <card.img> [seconds] [rounds]: what the voices' lanes give on the UNO Q (docs/studies/multicore.md): the card's
# SONGS/HEADLESS.XML rendered at the sound card's pace, 32 frames at a time, with no sound card, by 1 lane as upstream does it, the
# lanes' way on 1 thread ("solo"), 2 lanes and 3, in turns. Stop the engine service first, and start it after: it says so and
# stops if it runs. It changes no setting; the card is copied to /tmp, a RAM disk, for each run and the copy removed.
# The main thread is on CPU 2 and the helpers on 3 and 1: device interrupts are CPU 0's. SCHED_FIFO 40, as the engine, if it may.
# Each line: the song's load, its windows' renders against their length (median, 99 %, 99.9 %, worst), the lanes' own figures, and
# the start of the sound's hash: solo, 2 and 3 must be the same.
set -u
bin=$1; card=$2; seconds=${3:-30}; rounds=${4:-3}
[ -x "$bin" ] && [ -r "$card" ] || { echo "board-run.sh: <HeadlessTests> <card.img> [seconds] [rounds]" >&2; exit 2; }
if pgrep -x deluq > /dev/null; then echo "board-run.sh: the engine (deluq) is running: stop its service first" >&2; exit 1; fi
T=$(mktemp -d) || exit 1
trap 'rm -f "$T/card.img" "$T/out.wav" "$T/log"; rmdir "$T"' EXIT
trap 'exit 1' INT TERM
fifo="chrt -f 40"; $fifo true 2> /dev/null || { fifo=""; echo "(SCHED_FIFO refused: ordinary threads)"; }
round=1
while [ "$round" -le "$rounds" ]; do
	for lanes in 1 solo 2 3; do
		cp "$card" "$T/card.img" || exit 1
		DELUQ_LANES=$lanes DELUQ_LANES_CPUS=2,3,1 HEADLESS_CARD="$T/card.img" HEADLESS_RENDER_WAV="$T/out.wav" HEADLESS_RENDER_PACED=1 \
			HEADLESS_RENDER_SECONDS="$seconds" HEADLESS_RENDER_WINDOW=32 HEADLESS_HDMI_MIRROR=0 $fifo taskset -c 2 "$bin" -sg SongRender \
			> "$T/log" 2>&1 || { echo "round $round, $lanes: it failed"; tail -5 "$T/log"; exit 1; }
		echo "round $round, DELUQ_LANES=$lanes, sound $(sha256sum "$T/out.wav" | cut -c1-12)"
		grep -E "^rendered|^each window|lanes" "$T/log" | sed 's/^/  /'
	done
	round=$((round + 1))
done
