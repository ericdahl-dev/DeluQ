#!/bin/sh
# slow-windows.sh <HeadlessTests> <card.img> <folder for the results> [seconds]: what the slow renders are on the UNO Q (docs/studies/
# multicore.md, "Slow windows"). The card's song, 32 frames at a time, on CPU 2, with the core's counters read around each window
# (deluge/tests/unit/headless/slow_windows_tests.cpp): asleep between windows as live, awake between them, and with nothing
# between them; three rounds, in turns. Then: python3 -I slow-windows.py <folder>
# Only if rolling.py finds a tail worth a hunt (windows.sh first). Stop the engine service first, and start it after. It changes no setting and installs nothing. The runs that never sleep are
# ordinary threads: a real-time one would be throttled by the kernel for 50 ms of each second. The card is copied to /tmp for each
# run and the copy removed.
set -u
bin=$1; card=$2; out=$3; seconds=${4:-30}
[ -x "$bin" ] && [ -r "$card" ] || { echo "slow-windows.sh: <HeadlessTests> <card.img> <folder> [seconds]" >&2; exit 2; }
if pgrep -x deluq > /dev/null; then echo "slow-windows.sh: the engine (deluq) is running: stop its service first" >&2; exit 1; fi
mkdir -p "$out" || exit 1
T=$(mktemp -d) || exit 1
trap 'rm -f "$T/card.img" "$T/log"; rmdir "$T"' EXIT
trap 'exit 1' INT TERM
C=/sys/devices/system/cpu/cpu2
idle() { for s in "$C"/cpuidle/state*; do [ -r "$s/name" ] && echo "$(cat "$s/name") latency $(cat "$s/latency") us, entered $(cat "$s/usage"), $(cat "$s/time") us, off $(cat "$s/disable")"; done; }
{ uname -a; date -u; echo "governor $(cat $C/cpufreq/scaling_governor) at $(cat $C/cpufreq/scaling_cur_freq) kHz"; echo "perf_event_paranoid $(cat /proc/sys/kernel/perf_event_paranoid)"; idle; } > "$out/machine.txt" 2>&1
for round in 1 2 3; do
	for pace in sleep spin none; do
		cp "$card" "$T/card.img" || exit 1
		echo "round $round, $pace: idle before" >> "$out/machine.txt"; idle >> "$out/machine.txt" 2>&1
		DELUQ_LANES=1 HEADLESS_PACE=$pace HEADLESS_SLOW_WINDOWS="$out/$pace-$round.csv" HEADLESS_CARD="$T/card.img" \
			HEADLESS_RENDER_SECONDS="$seconds" HEADLESS_RENDER_WINDOW=32 HEADLESS_HDMI_MIRROR=0 HEADLESS_SLOW_CPU=2 HEADLESS_SLOW_COUNTERS=1 "$bin" -sg SlowWindows \
			> "$T/log" 2>&1 || { echo "round $round, $pace: it failed"; tail -5 "$T/log"; exit 1; }
		echo "round $round: $(grep -a counters "$T/log")"
	done
done
idle >> "$out/machine.txt" 2>&1
