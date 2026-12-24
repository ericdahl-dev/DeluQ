#!/bin/sh
# windows.sh <HeadlessTests> <card.img> <folder for the results> [seconds] [rounds]: every render's time and length on the UNO Q, for upstream's
# code (1), the lanes' way on one thread (solo), 2 lanes and 3, in turns. Then: python3 -I rolling.py <folder>
# The card's song, 32 frames at a time at the sound card's pace, with no sound card: the main thread on CPU 2 at SCHED_FIFO 40 if it
# may, the helpers on 3 and 1. Stop the engine service first, and start it after: it stops if the engine runs. It changes no
# setting. The card is copied to /tmp, a RAM disk, for each run and the copy removed.
set -u
bin=$1; card=$2; out=$3; seconds=${4:-30}; rounds=${5:-3}
[ -x "$bin" ] && [ -r "$card" ] || { echo "windows.sh: <HeadlessTests> <card.img> <folder> [seconds] [rounds]" >&2; exit 2; }
if pgrep -x deluq > /dev/null; then echo "windows.sh: the engine (deluq) is running: stop its service first" >&2; exit 1; fi
mkdir -p "$out" || exit 1
T=$(mktemp -d) || exit 1
trap 'rm -f "$T/card.img" "$T/log"; rmdir "$T"' EXIT
trap 'exit 1' INT TERM
round=1
while [ "$round" -le "$rounds" ]; do
	for lanes in 1 solo 2 3; do
		cp "$card" "$T/card.img" || exit 1
		DELUQ_LANES=$lanes DELUQ_LANES_CPUS=2,3,1 HEADLESS_PACE=sleep HEADLESS_SLOW_WINDOWS="$out/lanes-$lanes-$round.csv" HEADLESS_SLOW_CPU=2 \
			HEADLESS_CARD="$T/card.img" HEADLESS_RENDER_SECONDS="$seconds" HEADLESS_RENDER_WINDOW=32 HEADLESS_HDMI_MIRROR=0 \
			"$bin" -sg SlowWindows > "$T/log" 2>&1 || { echo "round $round, $lanes: it failed"; tail -5 "$T/log"; exit 1; }
		echo "round $round, DELUQ_LANES=$lanes: $(grep -a counters "$T/log")"
		grep -a "lanes.*:" "$T/log" | sed 's/^/  /'
	done
	round=$((round + 1))
done
