#!/bin/sh
# The voice benchmark's protocol (Dex hfb41yd4, docs/benchmarks/voices.md): the VoiceBench passes of a run, and what
# the machine was doing around each, into one folder. bench-run.sh runs it on the board (through bench-board.sh), and
# on a PC it runs as it is. Reads the machine's state; changes nothing itself: a governor switch between passes is
# BENCH_SET_GOVERNOR's to make (bench-board.sh's), and without one it is only recorded.
#
#   MODE=short  the offline cost curve, then a coarse real-time ramp (limits as is and lifted) of raw, filtered, fm.
#   MODE=full   the offline curve; the full ramp (halving to 2 voices, the edge confirmed with 3 x 60 s) under the
#               performance governor, raw with a 5-minute hold at its edge; the ramp again under schedutil, capped
#               shorter. Without BENCH_SET_GOVERNOR only the first, under whatever governor there is.
#   MODE=dx7    the DX7 synth on each of its engines, and a wavetable synth: the offline curve, then a ramp to a limit
#               (up to 160 voices, no time cap), halving to 2 voices and confirming the edge with 3 x 60 s, limits as is
#               and lifted, under whatever governor there is (bench-board.sh's: performance).
#   MODE=filters  raw, and it with each filter by itself: the offline curve, then renders of 1 to 5, 15 to 17, 31 to 33 and
#               125 to 128 frames; the first render after a change of filter in held notes; what a chord's start costs;
#               and a coarse ramp, lifted, of voices with both filters and with a resonant low-pass.
#
# Env: VOICEBENCH (the program), OUT (the folder, made if missing), MODE (short), COMMIT (the source's commit, for
#   env.txt), BENCH_ARGS (more VoiceBench options, e.g. --allow-ordinary on a PC without real-time rights),
#   BENCH_SET_GOVERNOR (a command that takes a governor's name; without one, the full mode's schedutil pass is
#   skipped: it would repeat the first under the same governor), BENCH_HOST and BENCH_MACHINE (for env.txt: the host's
#   name, in a container, and a word on what it is), BENCH_ESTIMATE=1 (print the time it will take, from
#   VoiceBench --estimate for each pass, and run nothing), SYS and PROC (/sys and /proc; the tests point them at a
#   scratch copy).
# Writes: env.txt (machine, CPU, kernel, build, commit, date, mode, load, the busiest processes, the estimate and the
#   time taken), offline.csv, realtime-<governor>.csv, a
#   Markdown log of each pass (<pass>.md), and state-<pass>-before.txt / -after.txt (bench_state below).
set -u
: "${VOICEBENCH:?VOICEBENCH names the VoiceBench program}" "${OUT:?OUT names the results folder}"
MODE=${MODE:-short}
SYS=${SYS:-/sys}
PROC=${PROC:-/proc}
case "$MODE" in short|full|dx7|filters) ;; *) echo "bench-protocol.sh: MODE is short, full, dx7 or filters, not '$MODE'"; exit 2 ;; esac
mkdir -p "$OUT" || exit 1

# bench_state: what the machine is doing, read-only (method review B3): each cpufreq policy's governor, current
# frequency and time_in_state, each thermal zone, the real-time throttle, the load, and the engine service's and the
# HDMI kiosk's state.
bench_state() {
	echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
	echo "loadavg: $(cat "$PROC/loadavg" 2> /dev/null)"
	echo "sched_rt_runtime_us: $(cat "$PROC/sys/kernel/sched_rt_runtime_us" 2> /dev/null)"
	for p in "$SYS"/devices/system/cpu/cpufreq/policy*; do
		[ -d "$p" ] || continue
		echo "${p##*/}: governor $(cat "$p/scaling_governor" 2> /dev/null) cur_khz $(cat "$p/scaling_cur_freq" 2> /dev/null) cpus $(cat "$p/affected_cpus" 2> /dev/null)"
		[ -r "$p/stats/time_in_state" ] && sed "s/^/${p##*\/} time_in_state /" "$p/stats/time_in_state"
	done
	for z in "$SYS"/class/thermal/thermal_zone*; do
		[ -d "$z" ] || continue
		echo "${z##*/}: $(cat "$z/type" 2> /dev/null) $(cat "$z/temp" 2> /dev/null)"
	done
	echo "deluq-engine: $(systemctl is-active deluq-engine 2> /dev/null || true)"
	echo "kiosk (lightdm): $(systemctl is-active lightdm 2> /dev/null || true)"
}
governor() {
	g=$(cat "$SYS"/devices/system/cpu/cpufreq/policy*/scaling_governor 2> /dev/null | sort -u | tr '\n' ' ')
	g=${g% }
	echo "${g:-none}" | tr ' ' '+'
}

COMMON="--scenario raw,filtered,fm --settle 2.5"
[ "$MODE" = dx7 ] && COMMON="--scenario dx7-modern,dx7-mki,wavetable --settle 2.5"
[ "$MODE" = filters ] && COMMON="--settle 2.5"
OFFLINE="--mode offline --voices 8,16,32,64,96 --block 32,128 --seconds 2"
if [ "$MODE" = short ]; then
	PASSES="offline|$OFFLINE
realtime|--limits both --from 8 --step 8 --to 0 --time-cap 120 --no-bisect --confirm-runs 0 --seconds 5"
elif [ "$MODE" = filters ]; then
	# The odd lengths are those a tick cuts a render to, around where a filter changes its way of running.
	PASSES="offline|--scenario filters --mode offline --voices 16,64 --block 32,128 --seconds 1 --settle 1
lengths|--scenario filters --mode offline --voices 16 --block 1,2,3,4,5,15,16,17,31,32,33,125,126,127,128 --seconds 0.2 --settle 0.5
switch|--scenario raw --limits lifted --mode switch --voices 16 --block 1,16,128
note-on|--scenario filtered,lp24-res --limits lifted --mode note-on --voices 4,8,16 --block 32,128
realtime|--scenario filtered,lp24-res --limits lifted --from 64 --step 16 --to 256 --time-cap 0 --no-bisect --confirm-runs 0 --seconds 5"
elif [ "$MODE" = dx7 ]; then
	PASSES="offline|$OFFLINE
realtime|--limits both --from 8 --step 8 --to 160 --time-cap 0 --resolution 2 --confirm-runs 3 --confirm-seconds 60 --seconds 5"
else
	FULLRAMP="--limits both --from 8 --step 8 --to 0 --resolution 2 --confirm-runs 3 --confirm-seconds 60 --seconds 10"
	PASSES="offline|$OFFLINE
realtime@performance|--scenario raw $FULLRAMP --time-cap 240 --hold-seconds 300
realtime@performance|--scenario filtered,fm $FULLRAMP --time-cap 240
realtime@schedutil|$FULLRAMP --time-cap 120"
	[ -n "${BENCH_SET_GOVERNOR:-}" ] || PASSES=$(echo "$PASSES" | grep -v '@schedutil')
fi

# estimate: the run's upper bound in seconds, the sum of VoiceBench --estimate over the passes (retries aside).
estimate() {
	echo "$PASSES" | while IFS='|' read -r name args; do
		# shellcheck disable=SC2086
		"$VOICEBENCH" $COMMON $args ${BENCH_ARGS:-} --estimate | sed -n 's/.*at most \([0-9]*\) s.*/\1/p'
	done | { total=0; while read -r s; do total=$((total + s)); done; echo $total; }
}
EST=$(estimate)
echo "$MODE: at most $EST s ($((EST / 60)) min), retries aside"
[ "${BENCH_ESTIMATE:-0}" = 1 ] && exit 0
START=$(date +%s)

{
	echo "host: ${BENCH_HOST:-$(hostname)}"
	echo "machine: ${BENCH_MACHINE:-}"
	echo "mode: $MODE"
	echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
	echo "commit: ${COMMIT:-unknown}"
	echo "kernel: $(uname -r) $(uname -m)"
	echo "governor: $(governor)"
	echo "loadavg: $(cat "$PROC/loadavg" 2> /dev/null)"
	echo "bench_args: ${BENCH_ARGS:-}"
	echo "estimate_s: $EST"
	# The busiest processes at the start (ps by CPU, this run's aside), so a disturbed run can be told apart.
	# BENCH_BUSIEST: the same, given from outside a container, whose ps sees only its own processes.
	echo "busiest: ${BENCH_BUSIEST:-$(ps -eo pcpu=,comm= --sort=-pcpu 2> /dev/null | head -5 | awk '{ printf "%s%s %s%%", (NR > 1 ? ", " : ""), $2, $1 }')}"
} > "$OUT/env.txt"
first=1
status=0
echo "$PASSES" | {
	while IFS='|' read -r name args; do
		gov=""
		case "$name" in *@*) gov=${name#*@}; name=${name%@*} ;; esac
		if [ -n "$gov" ] && [ -n "${BENCH_SET_GOVERNOR:-}" ]; then
			$BENCH_SET_GOVERNOR "$gov" || echo "couldn't set the governor to $gov: running under $(governor)"
		fi
		[ "$name" = realtime ] && name="realtime-$(governor)"
		tag=$name
		n=1; while [ -e "$OUT/state-$tag-before.txt" ]; do n=$((n + 1)); tag="$name-$n"; done
		bench_state > "$OUT/state-$tag-before.txt"
		envflag=""; [ $first = 1 ] && envflag="--env $OUT/env.txt"; first=0
		# Each pass appends to its CSV, written with its header first by VoiceBench; a second pass of the same name
		# (the full mode's two performance passes) goes to a file of its own and is joined after.
		# shellcheck disable=SC2086
		"$VOICEBENCH" $COMMON $args ${BENCH_ARGS:-} --csv "$OUT/$tag.csv" $envflag > "$OUT/$tag.md" 2>&1 || status=$?
		bench_state > "$OUT/state-$tag-after.txt"
		if [ "$tag" != "$name" ] && [ -f "$OUT/$name.csv" ]; then
			tail -n +2 "$OUT/$tag.csv" >> "$OUT/$name.csv" && rm -f "$OUT/$tag.csv"
		fi
		echo "$tag: done (status $status)"
	done
	echo "took_s: $(($(date +%s) - START))" >> "$OUT/env.txt"
	exit $status
}
