#!/bin/sh
# The voice benchmark's board side (Dex hfb41yd4): bench-run.sh copies this, scripts/bench-protocol.sh and VoiceBench
# to ~/deluge-run/bench/ and runs it there, under the board's lock. It tunes the board for the run, runs the protocol,
# and puts the board back as it was, however the run ends.
#
# Tuning (BENCH_TUNE=1, the default; Eric, 2026-12-22): for the run only, nothing that outlasts a reboot, and every
# change undone at the end (EXIT, INT, TERM, HUP, or a failure), printing each value it put back:
#   - every cpufreq policy's governor to performance (the full mode's second pass sets schedutil itself);
#   - every IRQ that can move, off the engine's CPU (ENGINE_CPU, default the last), through smp_affinity_list;
#   - the network drivers' receive threads (napi/*), the Wi-Fi's, which board-tuning.sh keeps on the last core;
#   - system.slice and init.scope (the services) off it too: systemctl set-property --runtime AllowedCPUs=.
# user.slice is left alone: the ssh session running this and the HDMI kiosk's are there. The EVO 4 is never opened.
# BENCH_TUNE=0: nothing changed, only recorded.
#
# Usage: sh bench-board.sh            (the run: MODE, OUT and the rest from the environment)
#        sh bench-board.sh governor G (sets every policy's governor to G: the protocol's BENCH_SET_GOVERNOR)
# Env: MODE (short|full|dx7|filters), OUT (results folder), VOICEBENCH (default ./VoiceBench), COMMIT, BENCH_TUNE (1),
#   ENGINE_CPU, and for the tests SYS, PROC, SUDO (default sudo -n), SYSTEMCTL (default systemctl) and TASKSET (default taskset).
# Checked by board-scripts-test.sh.
set -u
SYS=${SYS:-/sys}
PROC=${PROC:-/proc}
SUDO=${SUDO-sudo -n}
SYSTEMCTL=${SYSTEMCTL:-systemctl}
TASKSET=${TASKSET:-taskset}
PROTOCOL_PID=""
HERE=$(cd "$(dirname "$0")" && pwd)

set_governor() {
	for p in "$SYS"/devices/system/cpu/cpufreq/policy*; do
		[ -e "$p/scaling_governor" ] || continue
		echo "$1" | $SUDO tee "$p/scaling_governor" > /dev/null || echo "couldn't set ${p##*/} to $1" >&2
	done
}
if [ "${1:-}" = governor ]; then
	set_governor "$2"
	exit 0
fi

: "${OUT:?OUT names the results folder}"
mkdir -p "$OUT" || exit 1
CPUS=$(ls -d "$SYS"/devices/system/cpu/cpu[0-9]* 2> /dev/null | wc -l)
[ "$CPUS" -ge 2 ] || CPUS=2
ENGINE_CPU=${ENGINE_CPU:-$((CPUS - 1))}
if [ "$ENGINE_CPU" = $((CPUS - 1)) ]; then
	OTHERS=0-$((CPUS - 2))
else
	OTHERS=""
	i=0; while [ $i -lt "$CPUS" ]; do [ $i = "$ENGINE_CPU" ] || OTHERS="$OTHERS${OTHERS:+,}$i"; i=$((i + 1)); done
fi
SAVED="$OUT/tune-saved.txt"
restored=0

# stop_protocol: the passes, if still running (VoiceBench first: it holds a CPU at real-time priority).
stop_protocol() {
	[ -n "$PROTOCOL_PID" ] || return 0
	pkill -TERM -P "$PROTOCOL_PID" 2> /dev/null
	kill -TERM "$PROTOCOL_PID" 2> /dev/null
	PROTOCOL_PID=""
}

# say: to the output and to the results' tune.log, which outlives a dropped ssh.
say() {
	echo "$*" >> "$OUT/tune.log"
	echo "$*" 2> /dev/null
}

# restore: everything tune changed, back as it was, from the saved file; each value printed. Once. The services first, and
# only the IRQs that moved: a run cut off is killed a while after it is told to stop (bench-run.sh), and each value here
# takes a tenth of a second on the board. On 2026-12-25 two runs were killed among the IRQs, and the services, the engine's
# among them, stayed off the last core for hours.
restore() {
	[ "$restored" = 0 ] || return 0
	restored=1
	trap '' PIPE INT TERM HUP
	stop_protocol
	[ -f "$SAVED" ] || return 0
	{ grep '^slice\|^thread' "$SAVED"; grep -v '^slice\|^thread' "$SAVED"; } > "$SAVED.order"
	while read -r kind what old; do
		case $kind in
		governor)
			echo "$old" | $SUDO tee "$what/scaling_governor" > /dev/null &&
				say "restored: ${what##*/} governor $old" ;;
		irq)
			[ "$(cat "$PROC/irq/$what/smp_affinity_list" 2> /dev/null)" != "$old" ] || continue
			echo "$old" | $SUDO tee "$PROC/irq/$what/smp_affinity_list" > /dev/null 2>&1 &&
				say "restored: IRQ $what CPUs $old" ;;
		thread)
			$SUDO $TASKSET -pc "$old" "$what" > /dev/null &&
				say "restored: network thread $what CPUs $old" ;;
		slice)
			[ "$old" = - ] && old=""
			$SUDO $SYSTEMCTL set-property --runtime "$what" "AllowedCPUs=$old" &&
				say "restored: $what AllowedCPUs=${old:-(all)}" ;;
		esac
	done < "$SAVED.order"
	rm -f "$SAVED.order"
	mv -f "$SAVED" "$OUT/tune-restored.txt"
}

tune() {
	: > "$SAVED"
	for p in "$SYS"/devices/system/cpu/cpufreq/policy*; do
		[ -f "$p/scaling_governor" ] || continue
		echo "governor $p $(cat "$p/scaling_governor")" >> "$SAVED"
	done
	for a in "$PROC"/irq/[0-9]*/smp_affinity_list; do
		[ -f "$a" ] || continue
		n=${a%/smp_affinity_list}; n=${n##*/}
		old=$(cat "$a")
		if [ "$old" = "$OTHERS" ]; then
			say "IRQ $n was on CPUs $OTHERS already, left so by a run that was cut off: it goes back to all"
			old=0-$((CPUS - 1))
		fi
		echo "irq $n $old" >> "$SAVED"
	done
	for s in system.slice init.scope; do
		old=$($SYSTEMCTL show -p AllowedCPUs --value "$s" 2> /dev/null)
		if [ "$old" = "$OTHERS" ]; then
			say "$s was on CPUs $OTHERS already, left so by a run that was cut off: it goes back to all"
			old=""
		fi
		echo "slice $s ${old:--}" >> "$SAVED"
	done
	for c in "$PROC"/[0-9]*/comm; do
		case "$(cat "$c" 2> /dev/null)" in napi/*) ;; *) continue ;; esac
		c=${c%/comm}
		echo "thread ${c##*/} $(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$c/status")" >> "$SAVED"
	done
	# Saved first, then changed: an interrupted change is still undone.
	trap 'restore' EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM
	trap 'exit 129' HUP
	set_governor performance
	moved=0; stuck=0
	for a in "$PROC"/irq/[0-9]*/smp_affinity_list; do
		[ -f "$a" ] || continue
		if echo "$OTHERS" | $SUDO tee "$a" > /dev/null 2>&1; then moved=$((moved + 1)); else stuck=$((stuck + 1)); fi
	done
	for s in system.slice init.scope; do
		$SUDO $SYSTEMCTL set-property --runtime "$s" "AllowedCPUs=$OTHERS" || echo "couldn't move $s off CPU $ENGINE_CPU" >&2
	done
	for t in $(sed -n 's/^thread \([0-9]*\) .*/\1/p' "$SAVED"); do
		$SUDO $TASKSET -pc "$OTHERS" "$t" > /dev/null || echo "couldn't move network thread $t off CPU $ENGINE_CPU" >&2
	done
	say "tuned: governor performance, $moved IRQs moved to CPUs $OTHERS ($stuck can't move), services on CPUs $OTHERS"
}

if [ "${BENCH_TUNE:-1}" = 1 ]; then
	tune
else
	echo "not tuned (BENCH_TUNE=0): the board as it is"
	trap 'exit 130' INT
	trap 'exit 143' TERM
	trap 'exit 129' HUP
	trap stop_protocol EXIT
fi
export VOICEBENCH=${VOICEBENCH:-$HERE/VoiceBench} OUT MODE=${MODE:-short} COMMIT=${COMMIT:-unknown} SYS PROC \
	BENCH_HOST=uno-q BENCH_MACHINE="UNO Q (4 x Cortex-A53), board" \
	BENCH_ARGS="--cpu $ENGINE_CPU --pacer-cpu $((ENGINE_CPU > 0 ? ENGINE_CPU - 1 : 1))"
[ "${BENCH_TUNE:-1}" = 1 ] && export BENCH_SET_GOVERNOR="sh $HERE/bench-board.sh governor"
# In the background and waited for, so a signal's trap runs at once, not when the pass ends.
sh "$HERE/bench-protocol.sh" &
PROTOCOL_PID=$!
wait $PROTOCOL_PID
status=$?
PROTOCOL_PID=""
exit $status
