#!/bin/sh
# The voice benchmark on the UNO Q (Dex hfb41yd4, docs/benchmarks/voices.md): cross-builds VoiceBench (cross/board-build.cmake, the bench
# profile: the null card, no sound card, no card) on the devvm, strips it, copies it with
# scripts/bench-board.sh and scripts/bench-protocol.sh to the board's ~/deluge-run/bench/, and runs bench-board.sh
# there under the board's lock and BOARD_RUN_GUARD. The results come back to docs/benchmarks/data/uno-q-<date>-<mode>/
# (env.txt, a CSV a pass, the board's state before and after each); then python3 -I scripts/bench-summary.py puts them
# in voices.md's tables.
#
# BENCH_MODE=short (the default; at most ~15 min): the offline cost curve and a coarse real-time ramp, as is and
#   lifted, of raw, filtered and fm. BENCH_MODE=full (at most ~53 min): halving to 2 voices, the edge confirmed with
#   3 x 60 s, a 5-minute hold, and the ramp again under schedutil. bench-board.sh prints the estimate as it starts.
#   BENCH_MODE=dx7 (~33 min, and some minutes more for each long run that fails and moves the edge down): the DX7 synth on
#   its Modern and MkI engines and a wavetable synth, to a limit with the edge confirmed: does the UNO Q play as many DX7
#   voices as the Deluge?
#   BENCH_MODE=filters (at most ~10 min): what each filter costs a voice, offline, also in renders of odd lengths and as
#   the filter is changed, the start of filtered chords, and a coarse real-time ramp of filtered voices, lifted.
# BENCH_TUNE=1 (the default; Eric, 2026-12-22): for the run only, the governor to performance and IRQs and the services
#   off the engine's CPU, all put back as the run ends however it ends, each value printed (bench-board.sh).
#   BENCH_TUNE=0: the board as it is.
#
# It stops nothing by itself. If deluq-engine.service is active it refuses, and says how to stop it; with
# BENCH_PAUSE_ENGINE=1 it stops it for the run and starts it again after (board-pause.sh). The EVO 4 isn't opened:
# the null card stands in for it.
#
# Usage: ./bench-run.sh
# Env: BENCH_MODE, BENCH_TUNE, BENCH_PAUSE_ENGINE, BENCH_TIMEOUT (seconds; default 1800 short and filters, 4800 full and dx7),
#   BOARD_MIN_FREE_MB (default 100), BENCH_DATA (where the results go; default docs/benchmarks/data).
# Checked by board-scripts-test.sh.
set -e
cd "$(dirname "$0")"
. ./board-env.sh
. ./board-pause.sh
B=build-cross-bench
case "${BENCH_MODE:=short}" in
short|filters) : "${BENCH_TIMEOUT:=1800}" ;;
full|dx7) : "${BENCH_TIMEOUT:=4800}" ;;
*) echo "bench-run.sh: BENCH_MODE is short, full, dx7 or filters, not '$BENCH_MODE'"; exit 1 ;;
esac
case "${BENCH_TUNE:=1}" in 0|1) ;; *) echo "bench-run.sh: BENCH_TUNE is 0 or 1, not '$BENCH_TUNE'"; exit 1 ;; esac
for v in "$BENCH_TIMEOUT" "${BOARD_MIN_FREE_MB:=100}"; do
	case "$v" in ''|*[!0-9]*) echo "bench-run.sh: '$v' isn't a whole number (BENCH_TIMEOUT or BOARD_MIN_FREE_MB)"; exit 1 ;; esac
done
COMMIT=$(git rev-parse --short HEAD 2> /dev/null || echo unknown)
case "$COMMIT" in *[!0-9a-z]*) COMMIT=unknown ;; esac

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

ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -v \$PWD:/src -w /src/deluge deluge-cross sh -c 'cmake -C /src/cross/board-build.cmake -S tests -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON > /src/build-bench.log 2>&1 && ninja -C $B -j12 VoiceBench >> /src/build-bench.log 2>&1 && mkdir -p $B/stripped && arm-linux-gnueabihf-strip --strip-debug -o $B/stripped/VoiceBench $B/unit/bench/VoiceBench' || { grep -E 'error:|undefined reference|multiple definition|FAILED:' build-bench.log | cut -c1-260 | head -24; exit 1; }"

free=$(ssh -n $BOARD "mkdir -p ~/deluge-run/bench && df -Pm ~/deluge-run/bench | awk 'NR == 2 { print \$4 }'") ||
	{ echo "Couldn't read the free space in ~/deluge-run on the board: nothing copied."; exit 1; }
case "$free" in ''|*[!0-9]*) echo "Free space '$free' MB isn't a number: nothing copied."; exit 1 ;; esac
if [ "$free" -lt "$BOARD_MIN_FREE_MB" ]; then
	echo "The board's ~/deluge-run has $free MB free, under $BOARD_MIN_FREE_MB MB: nothing copied."; exit 1
fi
scp -q deluge/$B/stripped/VoiceBench scripts/bench-board.sh scripts/bench-protocol.sh $BOARD:deluge-run/bench/

# deluq-engine.service, if active, steps aside until this ends (BENCH_PAUSE_ENGINE=1 only: board-pause.sh).
if [ "${BENCH_PAUSE_ENGINE:-0}" = 1 ]; then board_pause; else board_traps; fi

# timeout's TERM lets bench-board.sh put the board back; KILL only 60 s later: putting back takes 10 s and more.
out=uno-q-$(date +%Y%m%d)-$BENCH_MODE
ssh $BOARD "flock -n ~/deluge-run/.board.lock true || echo \"waiting for the board's lock (~/deluge-run/.board.lock)\" >&2; ${BOARD_RUN_GUARD}BOARD_KILL_AFTER=60; mkdir -p ~/deluge-run/bench/$out && cd ~/deluge-run/bench && board_run_guard flock ~/deluge-run/.board.lock timeout -s TERM -k 60 $BENCH_TIMEOUT env HOME=/tmp MODE=$BENCH_MODE BENCH_TUNE=$BENCH_TUNE COMMIT=$COMMIT OUT=$out sh bench-board.sh" &
board_wait || status=$?
DATA=${BENCH_DATA:-docs/benchmarks/data}
mkdir -p "$DATA/$out"
scp -q "$BOARD:deluge-run/bench/$out/*" "$DATA/$out/" || true
echo "results: $DATA/$out (python3 -I scripts/bench-summary.py puts them in docs/benchmarks/voices.md)"
exit ${status:-0}
