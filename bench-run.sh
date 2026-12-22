#!/bin/sh
# The voice benchmark on the UNO Q (Dex hfb41yd4, docs/benchmarks/voices.md): cross-builds VoiceBench (-O2, the bench
# profile: the paced null codec, no sound card, no card) on the devvm, strips it, copies it to the board's
# ~/deluge-run/bench/, and runs it there under the board's lock and BOARD_RUN_GUARD: the real-time ramp (limits as is
# and lifted), then the offline cost curve at 32- and 128-frame blocks. The results come back to
# deluge/build-cross-bench/results-<time>/ (a Markdown table and a CSV a pass, the board's uptime before each), and the
# tables are printed.
#
# It stops nothing by itself. If deluq-engine.service is active it refuses, and says how to stop it; with
# BENCH_PAUSE_ENGINE=1 it stops it for the run and starts it again after (board-pause.sh). The EVO 4 isn't opened:
# the null codec stands in for it.
#
# Usage: ./bench-run.sh
# Env: BENCH_SCENARIOS (default all: raw,filtered,fm), BENCH_FROM (8), BENCH_TO (160), BENCH_STEP (8), BENCH_SECONDS
#   (3), BENCH_SETTLE (2), BENCH_OFFLINE (1: the offline curves too; 0: only the real-time ramp), BENCH_PAUSE_ENGINE,
#   BENCH_TIMEOUT (seconds, default 3600), BOARD_MIN_FREE_MB (default 100).
# Checked by board-scripts-test.sh.
set -e
cd "$(dirname "$0")"
. ./board-pause.sh
B=build-cross-bench
BOARD=arduino@192.168.3.74
for v in "${BENCH_FROM:=8}" "${BENCH_TO:=160}" "${BENCH_STEP:=8}" "${BENCH_TIMEOUT:=3600}" \
	"${BOARD_MIN_FREE_MB:=100}" "${BENCH_OFFLINE:=1}"; do
	case "$v" in ''|*[!0-9]*) echo "bench-run.sh: '$v' isn't a whole number (BENCH_* or BOARD_MIN_FREE_MB)"; exit 1 ;; esac
done
for v in "${BENCH_SECONDS:=3}" "${BENCH_SETTLE:=2}"; do
	case "$v" in ''|*[!0-9.]*) echo "bench-run.sh: '$v' isn't a number of seconds"; exit 1 ;; esac
done
case "${BENCH_SCENARIOS:=all}" in *[!a-z,]*) echo "bench-run.sh: BENCH_SCENARIOS '$BENCH_SCENARIOS' isn't a list of names"; exit 1 ;; esac

# The engine service first: refuse before building anything unless told to pause it.
if [ "${BENCH_PAUSE_ENGINE:-0}" != 1 ]; then
	state=$(ssh -n $BOARD "systemctl is-active deluq-engine 2> /dev/null" || true)
	case "$state" in active|activating)
		echo "deluq-engine.service is $state on the board: the benchmark would stop the sound. Stop it first:"
		echo "  ssh $BOARD sudo systemctl stop deluq-engine"
		echo "or let this script stop it and start it again after: BENCH_PAUSE_ENGINE=1 ./bench-run.sh"
		exit 1 ;;
	esac
fi

ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -v \$PWD:/src -w /src/deluge deluge-cross sh -c 'cmake -S tests -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_OPT=-O2 -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON > /src/build-bench.log 2>&1 && ninja -C $B -j12 VoiceBench >> /src/build-bench.log 2>&1 && mkdir -p $B/stripped && arm-linux-gnueabihf-strip --strip-debug -o $B/stripped/VoiceBench $B/unit/bench/VoiceBench' || { grep -E 'error:|undefined reference|multiple definition|FAILED:' build-bench.log | cut -c1-260 | head -24; exit 1; }"

free=$(ssh -n $BOARD "mkdir -p ~/deluge-run/bench && df -Pm ~/deluge-run/bench | awk 'NR == 2 { print \$4 }'") ||
	{ echo "Couldn't read the free space in ~/deluge-run on the board: nothing copied."; exit 1; }
case "$free" in ''|*[!0-9]*) echo "Free space '$free' MB isn't a number: nothing copied."; exit 1 ;; esac
if [ "$free" -lt "$BOARD_MIN_FREE_MB" ]; then
	echo "The board's ~/deluge-run has $free MB free, under $BOARD_MIN_FREE_MB MB: nothing copied."; exit 1
fi
scp -q deluge/$B/stripped/VoiceBench $BOARD:deluge-run/bench/VoiceBench

# deluq-engine.service, if active, steps aside until this ends (BENCH_PAUSE_ENGINE=1 only: board-pause.sh).
[ "${BENCH_PAUSE_ENGINE:-0}" = 1 ] && board_pause

ARGS="--scenario $BENCH_SCENARIOS --from $BENCH_FROM --to $BENCH_TO --step $BENCH_STEP --seconds $BENCH_SECONDS --settle $BENCH_SETTLE"
# Each pass: VoiceBench's table to <name>.md, its rows to <name>.csv, the board's uptime first (it is shared).
PASSES="realtime:--limits both"
[ "$BENCH_OFFLINE" = 1 ] && PASSES="$PASSES;offline-32:--mode offline --block 32;offline-128:--mode offline --block 128"
RUN=""
IFS=';'; for p in $PASSES; do
	RUN="$RUN uptime > ${p%%:*}.md; env HOME=/tmp ../VoiceBench $ARGS ${p#*:} --csv ${p%%:*}.csv >> ${p%%:*}.md 2>&1;"
done; unset IFS

out=results-$(date +%Y%m%d-%H%M%S)
ssh $BOARD "flock -n ~/deluge-run/.board.lock true || echo \"waiting for the board's lock (~/deluge-run/.board.lock)\" >&2; ${BOARD_RUN_GUARD}mkdir -p ~/deluge-run/bench/$out && cd ~/deluge-run/bench/$out && board_run_guard flock ~/deluge-run/.board.lock timeout -s KILL $BENCH_TIMEOUT sh -c '$RUN'"
mkdir -p "deluge/$B/$out"
scp -q "$BOARD:deluge-run/bench/$out/*" "deluge/$B/$out/" || true
for f in "deluge/$B/$out"/*.md; do [ -f "$f" ] && { echo "== $(basename "$f" .md)"; cat "$f"; }; done
echo "results: deluge/$B/$out"
