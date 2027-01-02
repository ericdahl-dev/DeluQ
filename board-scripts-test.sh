#!/bin/sh
# Checks what headless-run.sh, engine-run.sh, spike-run.sh and bench-run.sh send to the board, without the devvm or the board: a
# stand-in ssh on PATH logs each command for the board (and does nothing for the devvm), stand-in scp and tar do
# nothing. By default each must run its executable directly under the board's lock, no docker; with DELUGE_DOCKER=1,
# in deluge-armhf as before.
# Run on the devvm: ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -v \$PWD:/src -w /src deluge-host sh board-scripts-test.sh"
cd "$(dirname "$0")" || exit 1
failed=0
export BOARD=arduino@board.test
T=$(mktemp -d)
mkdir -p "$T/bin" "$T/home/deluge-run"
# bench-run.sh's results go here, not into the repo.
export BENCH_DATA=$T/data
# The stand-in ssh: -n reads no input. A command for the board is logged; one that asks systemctl runs, with the
# stand-in systemctl and sudo below; suites-run.sh's and hdmi-kiosk.sh's free-space questions get 1000 MB; the run
# itself (it takes the board's lock) exits with $T/run-rc's status, or with $T/hang there, waits to be interrupted.
cat > "$T/bin/ssh" <<EOF
#!/bin/sh
n=0; [ "\$1" = -n ] && { n=1; shift; }
[ \$n = 1 ] || cat > /dev/null
case "\$1" in arduino@*) ;; *) echo "\$*" >> "$T/devvm.log"; exit 0 ;; esac
shift
echo "\$*" >> "$T/board.log"
case "\$*" in
*systemctl*) HOME=$T/home PATH=$T/sys:\$PATH sh -c "\$*" ;;
*'df -Pm'*) echo 1000 ;;
*'df -Pk'*) echo 1000000 ;;
*board.lock*)
	[ -e "$T/hang" ] && { echo \$\$ > "$T/running"; exec sleep 30; }
	exit \$(cat "$T/run-rc" 2>/dev/null || echo 0) ;;
esac
exit 0
EOF
printf '#!/bin/sh\nexit 0\n' > "$T/bin/scp"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/tar"
# The board's systemctl and sudo, for deluq-engine.service: its state in $T/engine (none: not installed), each call
# logged as SYSTEMCTL <args>.
mkdir -p "$T/sys"
cat > "$T/sys/systemctl" <<EOF
#!/bin/sh
echo "SYSTEMCTL \$*" >> "$T/board.log"
s=\$(cat "$T/engine" 2>/dev/null || echo inactive)
case "\$1" in
is-active) echo "\$s"; [ "\$s" = active ] ;;
stop) [ -e "$T/engine" ] && echo inactive > "$T/engine" ;;
start) flock -n "$T/home/deluge-run/.board.lock" true || echo "started while locked" >> "$T/board.log"
	[ -e "$T/engine" ] && echo active > "$T/engine" ;;
esac
EOF
printf '#!/bin/sh\n[ "$1" = -n ] && shift\nexec "$@"\n' > "$T/sys/sudo"
chmod +x "$T/bin/ssh" "$T/bin/scp" "$T/bin/tar" "$T/sys/systemctl" "$T/sys/sudo"

# expect <case> <script and args> <docker: 0|1> <patterns the board's commands must hold...>
expect() {
	c=$1; cmd=$2; d=$3; shift 3
	rm -f "$T/board.log"
	PATH=$T/bin:$PATH DELUGE_DOCKER=$d HOST_AUDIO_TAP= sh $cmd > "$T/out.txt" 2>&1
	bad=""
	[ -s "$T/board.log" ] || bad="nothing sent to the board ($(tail -2 "$T/out.txt" | tr '\n' ' '))"
	if [ $d = 0 ]; then grep -q docker "$T/board.log" 2>/dev/null && bad="$bad; runs docker"
	else grep -q 'docker run .*deluge-armhf' "$T/board.log" 2>/dev/null || bad="$bad; no docker run of deluge-armhf"; fi
	# The run itself, not the 'flock -n ... true' probe that says it's waiting.
	grep -qE 'flock ~/deluge-run/.board.lock (sh|timeout|env|docker)' "$T/board.log" 2>/dev/null || bad="$bad; doesn't run under the board's lock"
	grep -q 'board_run_guard flock ~/deluge-run/.board.lock' "$T/board.log" 2>/dev/null || bad="$bad; the run isn't under board_run_guard"
	# The patterns may span the command's lines: match them against it as one line.
	tr '\n' ' ' < "$T/board.log" > "$T/board1.log" 2>/dev/null
	for p in "$@"; do grep -qE -- "$p" "$T/board1.log" 2>/dev/null || bad="$bad; no '$p'"; done
	if [ -z "$bad" ]; then echo "PASS $c"; else echo "FAIL $c: ${bad#; }"; failed=1; fi
}

# board_build <script and args>: the devvm is asked for the board's build (cross/board-build.cmake), the one deployed.
board_build() {
	rm -f "$T/devvm.log"
	PATH=$T/bin:$PATH HOST_AUDIO_TAP= sh $1 > "$T/out.txt" 2>&1
	if grep -q -- 'cmake -C /src/cross/board-build.cmake ' "$T/devvm.log" 2> /dev/null; then echo "PASS board-build ${1%% *}"
	else echo "FAIL board-build ${1%% *}: $(cat "$T/devvm.log" 2> /dev/null)"; failed=1; fi
}
for s in "headless-run.sh -sg HeadlessBoot" "engine-run.sh 5" suites-run.sh bench-run.sh; do board_build "$s"; done

SUITES_TIMEOUT=321 HEADLESS_RETRY_DELAY=7 expect suites-limits "suites-run.sh" 0 'SUITES_TIMEOUT=321' 'HEADLESS_RETRY_DELAY=7'
expect headless-native "headless-run.sh -sg HeadlessBoot" 0 \
	'HEADLESS_CARD=\$HOME/deluge-run/card.img' 'HEADLESS_AUDIO=auto HEADLESS_SECONDS=10 HEADLESS_PLAY_SECONDS=60' \
	'timeout -s KILL 150 \./HeadlessTests -v -sg HeadlessBoot' 'tar -xzmf - &&.*ulimit -c 0 && .*\} &&[[:space:]]+env HOME=/tmp' \
	'\[ "\$r" = unlimited \] \|\| \[ "\$r" -ge 80 \] \|\| \{ echo "no rtprio: limits.d not applied"'
export HEADLESS_AUDIO=auto # another sound card
expect headless-any-card "headless-run.sh -sg HeadlessBoot" 0 'HEADLESS_AUDIO=auto '
expect engine-any-card "engine-run.sh 5" 0 'RENDER_ENGINE=auto '
unset HEADLESS_AUDIO
expect headless-docker "headless-run.sh -sg HeadlessBoot" 1 '--ulimit rtprio=95 --ulimit memlock=-1' \
	'deluge-armhf timeout -s KILL 150 /run/HeadlessTests -v -sg HeadlessBoot'
expect engine-native "engine-run.sh 5" 0 \
	'RENDER_ENGINE=auto RENDER_SECONDS=5 HOST_AUDIO_TAP=\$HOME/deluge-run/tap.raw' '\./RenderSpikeEngine -v -sn LiveEngine'
expect engine-docker "engine-run.sh 5" 1 'deluge-armhf /run/RenderSpikeEngine -v -sn LiveEngine'
expect spike-native "spike-run.sh -O2 1" 0 'RENDER_VOICES=1 RENDER_WAV=\$HOME/deluge-run/render_spike_1v.wav' '\./RenderSpike'
expect spike-docker "spike-run.sh -O2 1" 1 'deluge-armhf /run/RenderSpike'

# The headless session publishes to the HDMI kiosk by default (Eric, 2026-12-13); HEADLESS_HDMI_MIRROR=0 turns it off.
expect headless-mirror-on-by-default "headless-run.sh -sg HeadlessPlayback" 0 'HEADLESS_HDMI_MIRROR=1 '
export HEADLESS_HDMI_MIRROR=0
expect headless-mirror-off "headless-run.sh -sg HeadlessPlayback" 0 'HEADLESS_HDMI_MIRROR=0 '
unset HEADLESS_HDMI_MIRROR

# The Push 2's MIDI (quut810b): on with its display unless HEADLESS_PUSH2_MIDI=0; HEADLESS_PUSH2_LOG=1 prints each message
# from it, and HEADLESS_TAIL keeps more of the run's output than its last 40 lines.
expect headless-push2-midi-default "headless-run.sh -sg HeadlessPlayback" 0 'HEADLESS_PUSH2_MIDI=1 HEADLESS_PUSH2_LOG=0' \
	'tail -40;'
export HEADLESS_PUSH2_MIDI=0 HEADLESS_PUSH2_LOG=1 HEADLESS_TAIL=200
expect headless-push2-midi-off-log-on "headless-run.sh -sg HeadlessPlayback" 0 'HEADLESS_PUSH2_MIDI=0 HEADLESS_PUSH2_LOG=1' \
	'tail -200;'
unset HEADLESS_PUSH2_MIDI HEADLESS_PUSH2_LOG HEADLESS_TAIL
# The firmware's thread is real-time unless HEADLESS_REALTIME=0 (ADR 0009), to compare the two on the board.
expect headless-realtime-default "headless-run.sh -sg HeadlessPlayback" 0 'HEADLESS_REALTIME=1 '
export HEADLESS_REALTIME=0
expect headless-realtime-off "headless-run.sh -sg HeadlessPlayback" 0 'HEADLESS_REALTIME=0 '
unset HEADLESS_REALTIME
# HEADLESS_TAIL goes into the board's command line: anything but a number stops the script before it sends anything.
rm -f "$T/board.log"
if HEADLESS_TAIL='40; touch /tmp/x' PATH=$T/bin:$PATH sh headless-run.sh -sg HeadlessPlayback > "$T/out.txt" 2>&1; then
	echo "FAIL headless-tail-not-a-number: exited 0"; failed=1
elif [ -s "$T/board.log" ]; then echo "FAIL headless-tail-not-a-number: sent to the board"; failed=1
elif ! grep -q 'HEADLESS_TAIL' "$T/out.txt"; then echo "FAIL headless-tail-not-a-number: no message naming HEADLESS_TAIL"; failed=1
else echo "PASS headless-tail-not-a-number"; fi

# hdmi-kiosk.sh desktop and kiosk-only (1eik2uul): one command each, on the board, applied at once (lightdm restarts).
# kiosk-only builds and copies the engine (deluq, drxaap06, and the card image) with the kiosk.
# board_says <case> <script and args> <patterns...>
board_says() {
	c=$1; cmd=$2; shift 2
	rm -f "$T/board.log"
	PATH=$T/bin:$PATH sh $cmd > "$T/out.txt" 2>&1
	{ tr '\n' ' ' < "$T/board.log" > "$T/board1.log"; } 2> /dev/null
	bad=""
	for p in "$@"; do grep -qE -- "$p" "$T/board1.log" 2>/dev/null || bad="$bad; no '$p'"; done
	if [ -z "$bad" ]; then echo "PASS $c"; else echo "FAIL $c: ${bad#; }"; failed=1; fi
}
board_says kiosk-desktop "hdmi-kiosk.sh desktop" 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh desktop now'
board_says kiosk-only "hdmi-kiosk.sh kiosk-only" 'tar -xzmf - -C ~/deluq-kiosk/\.new' 'sh ~/deluq-kiosk/\.new/hdmi-kiosk-board.sh kiosk-only now'

# p4g1abf1: deluq-engine.service (ADR 0008) holds the board's lock 300 s at a time. Each run script stops it, only if
# it is active (or between two runs, activating), before it takes the board, and starts it again when it is done: after
# a pass, a failure or a Ctrl-C. Not active or not installed, nothing changes.
# pause <case> <engine: active|activating|inactive|none> <run: an exit status, or int for Ctrl-C> <script and args>
pause() {
	c=$1; e=$2; how=$3; cmd=$4
	rm -f "$T/board.log" "$T/engine" "$T/hang" "$T/running" "$T/run-rc"
	[ "$e" = none ] || echo "$e" > "$T/engine"
	if [ "$how" = int ]; then
		touch "$T/hang"
		# Ctrl-C: SIGINT to the script's whole process group, as the terminal sends it. setsid gives it a group of its
		# own; env puts SIGINT back to its default, which a shell ignores in a background job.
		PATH=$T/bin:$PATH DELUGE_DOCKER=0 HOST_AUDIO_TAP= setsid env --default-signal=INT sh $cmd < /dev/null > "$T/out.txt" 2>&1 &
		pid=$!
		i=0; while [ ! -e "$T/running" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
		kill -INT -$pid 2>/dev/null
		wait $pid; rc=$?
	else
		echo "$how" > "$T/run-rc"
		PATH=$T/bin:$PATH DELUGE_DOCKER=0 HOST_AUDIO_TAP= sh $cmd < /dev/null > "$T/out.txt" 2>&1; rc=$?
	fi
	bad=""
	# Line numbers in the board's log: the stop, the run (the first command that takes the lock), the start.
	set -- $(awk '/^SYSTEMCTL stop deluq-engine/ && !s { s = NR } /board\.lock/ && !r { r = NR }
		/^SYSTEMCTL start deluq-engine/ { t = NR } END { print s + 0, r + 0, t + 0 }' "$T/board.log" 2>/dev/null)
	stop=${1:-0}; run=${2:-0}; start=${3:-0}
	[ "$run" -gt 0 ] || bad="$bad; nothing run under the board's lock ($(tail -2 "$T/out.txt" | tr '\n' ' '))"
	# kes4doxa: the run goes through the guard (below) that stops it when its ssh drops.
	grep -q 'board_run_guard flock ~/deluge-run/.board.lock' "$T/board.log" 2>/dev/null ||
		bad="$bad; the run isn't under board_run_guard"
	case $e in
	active|activating)
		[ "$stop" -gt 0 ] && [ "$stop" -lt "$run" ] || bad="$bad; deluq-engine not stopped before the run"
		[ "$start" -gt "$run" ] || bad="$bad; deluq-engine not started again after the run"
		[ "$(cat "$T/engine" 2>/dev/null)" = active ] || bad="$bad; deluq-engine left $(cat "$T/engine" 2>/dev/null)"
		;;
	*)
		[ "$stop$start" = 00 ] || bad="$bad; deluq-engine stopped or started (stop at $stop, start at $start)"
		;;
	esac
	case $how in
	0) [ $rc = 0 ] || bad="$bad; exit $rc, not 0" ;;
	*) [ $rc != 0 ] || bad="$bad; exit 0 after a failed or interrupted run" ;;
	esac
	if [ -z "$bad" ]; then echo "PASS $c"; else echo "FAIL $c: ${bad#; }"; failed=1; fi
}
pause pause-headless "active" 0 "headless-run.sh -sg HeadlessPlayback"
pause pause-suites "active" 0 "suites-run.sh"
pause pause-engine "active" 0 "engine-run.sh 5"
pause pause-spike "active" 0 "spike-run.sh -O2 1 8"
pause pause-between-runs "activating" 0 "headless-run.sh -sg HeadlessPlayback"
pause pause-failed-run "active" 1 "headless-run.sh -sg HeadlessPlayback"
pause pause-failed-suites "active" 1 "suites-run.sh"
pause pause-ctrl-c "active" int "headless-run.sh -sg HeadlessPlayback"
pause pause-ctrl-c-suites "active" int "suites-run.sh"
pause no-pause-inactive "inactive" 0 "headless-run.sh -sg HeadlessPlayback"
pause no-pause-not-installed "none" 0 "suites-run.sh"

check() { if [ -z "$2" ]; then echo "PASS $1"; else echo "FAIL $1: ${2#; }"; failed=1; fi; }
# bench-run.sh (hfb41yd4): the voice benchmark stops nothing by itself. With deluq-engine.service active it refuses,
# before building or sending anything, and says how to stop it; BENCH_PAUSE_ENGINE=1 pauses it as the other run
# scripts do. Not active, it runs scripts/bench-board.sh under the lock and the guard.
for e in active activating; do
	rm -f "$T/board.log" "$T/run-rc" "$T/hang"; echo $e > "$T/engine"
	PATH=$T/bin:$PATH sh bench-run.sh < /dev/null > "$T/out.txt" 2>&1; rc=$?
	bad=""
	[ $rc != 0 ] || bad="exited 0"
	grep -q 'board\.lock' "$T/board.log" 2>/dev/null && bad="$bad; ran under the board's lock"
	grep -q '^SYSTEMCTL stop' "$T/board.log" 2>/dev/null && bad="$bad; stopped deluq-engine"
	grep -q 'sudo systemctl stop deluq-engine' "$T/out.txt" || bad="$bad; doesn't say how to stop it"
	grep -q 'BENCH_PAUSE_ENGINE=1' "$T/out.txt" || bad="$bad; doesn't name BENCH_PAUSE_ENGINE=1"
	[ "$(cat "$T/engine")" = $e ] || bad="$bad; left deluq-engine $(cat "$T/engine")"
	check bench-refuses-engine-$e "$bad"
done
export BENCH_PAUSE_ENGINE=1
pause pause-bench "active" 0 "bench-run.sh"
pause pause-failed-bench "active" 1 "bench-run.sh"
unset BENCH_PAUSE_ENGINE
pause bench-engine-inactive "inactive" 0 "bench-run.sh"
rm -f "$T/engine" "$T/run-rc"
# The run: bench-board.sh, short and tuned by default, its time limit from the mode, into a folder for the results.
expect bench-native "bench-run.sh" 0 'BOARD_KILL_AFTER=60' \
	'cd ~/deluge-run/bench && board_run_guard flock ~/deluge-run/.board.lock timeout -s TERM -k 60 1800 env HOME=/tmp MODE=short BENCH_TUNE=1 COMMIT=[0-9a-f]* OUT=uno-q-[0-9]*-short sh bench-board\.sh'
grep -q "results: $T/data/uno-q-[0-9]*-short" "$T/out.txt" || { echo "FAIL bench-native: doesn't say where the results went"; failed=1; }
BENCH_MODE=full BENCH_TUNE=0 expect bench-full-untuned "bench-run.sh" 0 \
	'timeout -s TERM -k 60 4800 env HOME=/tmp MODE=full BENCH_TUNE=0 .*OUT=uno-q-[0-9]*-full sh bench-board\.sh'
# Its settings go into the board's command line: anything else stops it before it sends anything.
# The dx7 mode: the DX7 and wavetable scenarios only, to a limit; its own time limit and folder.
BENCH_MODE=dx7 expect bench-dx7 "bench-run.sh" 0 \
	'timeout -s TERM -k 60 4800 env HOME=/tmp MODE=dx7 BENCH_TUNE=1 .*OUT=uno-q-[0-9]*-dx7 sh bench-board\.sh'
# The filters mode: raw and it with each filter; as long as short.
BENCH_MODE=filters expect bench-filters "bench-run.sh" 0 \
	'timeout -s TERM -k 60 1800 env HOME=/tmp MODE=filters BENCH_TUNE=1 .*OUT=uno-q-[0-9]*-filters sh bench-board\.sh'
for v in "BENCH_MODE=long" "BENCH_MODE=short;touch" "BENCH_TUNE=yes"; do
	rm -f "$T/board.log"
	if env "$v" PATH=$T/bin:$PATH sh bench-run.sh > "$T/out.txt" 2>&1; then
		echo "FAIL bench-setting-checked ($v): exited 0"; failed=1
	elif [ -s "$T/board.log" ]; then echo "FAIL bench-setting-checked ($v): sent to the board"; failed=1
	else echo "PASS bench-setting-checked ($v)"; fi
done
# scripts/bench-board.sh (hfb41yd4): the benchmark's board side tunes the board for the run (governor performance,
# IRQs and the services off the engine's CPU) and puts every value back however the run ends, printing each. Here
# against a stand-in /sys and /proc (4 CPUs, one cpufreq policy on ondemand, three IRQs, one of which can't move), a
# stand-in systemctl for the slices, a stand-in sudo, and a stand-in VoiceBench that notes what it ran under.
B=$T/bench
board_standin() {
	rm -rf "$B"; mkdir -p "$B/sys/devices/system/cpu/cpufreq/policy0" "$B/proc/irq/0" "$B/proc/irq/10" "$B/proc/irq/11"
	for c in 0 1 2 3; do mkdir -p "$B/sys/devices/system/cpu/cpu$c"; done
	echo ondemand > "$B/sys/devices/system/cpu/cpufreq/policy0/scaling_governor"
	echo "0 1 2 3" > "$B/sys/devices/system/cpu/cpufreq/policy0/affected_cpus"
	echo 0 > "$B/proc/irq/0/smp_affinity_list"; echo 0-3 > "$B/proc/irq/10/smp_affinity_list"
	echo 0-1 > "$B/proc/irq/11/smp_affinity_list"; echo "0.10 0.20 0.30 1/100 1" > "$B/proc/loadavg"
	: > "$B/slice-system.slice"; echo 0-3 > "$B/slice-init.scope"
	mkdir -p "$B/proc/77"; echo 'napi/dummy#-0' > "$B/proc/77/comm"
	printf 'Name:\tnapi/dummy#-0\nCpus_allowed_list:\t3\n' > "$B/proc/77/status"
	printf '#!/bin/sh\necho "$*" >> "%s/taskset"\n' "$B" > "$B/taskset-bin"
	cat > "$B/systemctl" <<EOF
#!/bin/sh
echo "SYSTEMCTL \$*" >> "$B/log"
case "\$1" in
show) cat "$B/slice-\$5" ;;
set-property) echo "\${4#AllowedCPUs=}" > "$B/slice-\$3" ;;
esac
EOF
	cat > "$B/sudo" <<'EOF'
#!/bin/sh
case "$*" in */irq/0/*) exit 1 ;; esac
exec "$@"
EOF
	cat > "$B/vb" <<EOF
#!/bin/sh
csv=""; env=""; est=0
case "\$*" in *--estimate*) ;; *) echo "\$*" >> "$B/args" ;; esac
while [ \$# -gt 0 ]; do case "\$1" in --csv) csv=\$2; shift ;; --env) env=\$2; shift ;; --estimate) est=1 ;; esac; shift; done
[ \$est = 1 ] && { echo "<!-- VoiceBench: at most 10 s (0.2 min), retries aside -->"; exit 0; }
echo "\$(cat "$B/sys/devices/system/cpu/cpufreq/policy0/scaling_governor") \$(cat "$B/proc/irq/10/smp_affinity_list") \$(cat "$B/slice-system.slice")" >> "$B/during"
[ -n "\$env" ] && echo "cpu: Stand-in" >> "\$env"
[ -n "\$csv" ] && printf 'scenario,mode\nraw,realtime\n' > "\$csv"
[ -e "$B/vb-hang" ] && { touch "$B/running"; sleep 30; }
exit \$(cat "$B/vb-rc" 2> /dev/null || echo 0)
EOF
	chmod +x "$B/systemctl" "$B/sudo" "$B/vb"
}
bench_board() {
	SYS=$B/sys PROC=$B/proc SUDO="sh $B/sudo" SYSTEMCTL="sh $B/systemctl" TASKSET="sh $B/taskset-bin" VOICEBENCH=$B/vb OUT=$B/out \
		sh scripts/bench-board.sh
}
# restored <out>: every value is back, and the output says so.
restored() {
	r=""
	[ "$(cat "$B/sys/devices/system/cpu/cpufreq/policy0/scaling_governor")" = ondemand ] || r="$r; governor not put back"
	[ "$(cat "$B/proc/irq/10/smp_affinity_list")" = 0-3 ] || r="$r; IRQ 10 not put back"
	[ "$(cat "$B/proc/irq/11/smp_affinity_list")" = 0-1 ] || r="$r; IRQ 11 not put back"
	[ "$(cat "$B/proc/irq/0/smp_affinity_list")" = 0 ] || r="$r; IRQ 0 changed"
	[ -z "$(cat "$B/slice-system.slice")" ] || r="$r; system.slice not put back"
	[ "$(cat "$B/slice-init.scope")" = 0-3 ] || r="$r; init.scope not put back"
	for said in 'restored: policy0 governor ondemand' 'restored: IRQ 10 CPUs 0-3' 'restored: IRQ 11 CPUs 0-1' \
		'restored: system.slice AllowedCPUs=(all)' 'restored: init.scope AllowedCPUs=0-3'; do
		grep -qF "$said" "$1" || r="$r; doesn't say '$said'"
	done
	echo "$r"
}
board_standin
bench_board > "$T/out.txt" 2>&1; rc=$?
bad=$(restored "$T/out.txt")
[ $rc = 0 ] || bad="$bad; exited $rc ($(tail -2 "$T/out.txt" | tr '\n' ' '))"
[ "$(tr '\n' '/' < "$B/taskset")" = '-pc 0-2 77/-pc 3 77/' ] || bad="$bad; the Wi-Fi's thread: $(tr '\n' '/' < "$B/taskset")"
grep -qx 'performance 0-2 0-2' "$B/during" 2>/dev/null || bad="$bad; VoiceBench didn't run tuned ($(head -1 "$B/during" 2>/dev/null))"
grep -q 'at most' "$T/out.txt" || bad="$bad; no time estimate at the start"
[ -s "$B/out/realtime-performance.csv" ] && [ -s "$B/out/offline.csv" ] && [ -s "$B/out/env.txt" ] ||
	bad="$bad; results missing ($(ls "$B/out" 2>/dev/null | tr '\n' ' '))"
grep -q '^host: uno-q' "$B/out/env.txt" 2>/dev/null || bad="$bad; env.txt doesn't name the board"
# The estimate (2 passes x the stand-in's 10 s) and the time taken, for the summary's Runs table.
grep -qx 'estimate_s: 20' "$B/out/env.txt" 2>/dev/null || bad="$bad; env.txt has no estimate_s: 20"
grep -q '^took_s: [0-9][0-9]*$' "$B/out/env.txt" 2>/dev/null || bad="$bad; env.txt has no took_s"
# What else was busy on the machine at the start (ps, by CPU), so a disturbed run can be told apart.
grep -q '^busiest: ' "$B/out/env.txt" 2>/dev/null || bad="$bad; env.txt has no busiest line"
check bench-board-tunes-and-restores "$bad"

board_standin; echo 1 > "$B/vb-rc"
bench_board > "$T/out.txt" 2>&1; rc=$?
bad=$(restored "$T/out.txt")
[ $rc != 0 ] || bad="$bad; exited 0 after VoiceBench failed"
check bench-board-restores-after-a-failure "$bad"

for sig in TERM INT HUP; do
	board_standin; touch "$B/vb-hang"
	# env puts SIGINT back to its default, which a shell ignores in a background job (as pause() above does).
	env --default-signal=INT SYS=$B/sys PROC=$B/proc SUDO="sh $B/sudo" SYSTEMCTL="sh $B/systemctl" TASKSET="sh $B/taskset-bin" VOICEBENCH=$B/vb \
		OUT=$B/out sh scripts/bench-board.sh > "$T/out.txt" 2>&1 &
	pid=$!
	i=0; while [ ! -e "$B/running" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
	# board_run_guard's TERM leaves 2 s before its KILL: the board must be put back by then.
	kill -$sig $pid 2>/dev/null; sleep 1.5
	bad=$(restored "$T/out.txt")
	wait $pid; rc=$?
	[ $rc != 0 ] || bad="$bad; exited 0"
	pkill -f "$B/vb" 2>/dev/null
	check bench-board-restores-on-$sig "$bad"
done

# A run killed while it puts the board back (2026-12-25, twice): the services come first, so they are back; and the next
# run takes what the killed one left on the other CPUs for what it is, and puts it back to all of them.
board_standin
bench_board > "$T/out.txt" 2>&1
bad=""
[ "$(grep -m 1 '^restored: ' "$T/out.txt")" = 'restored: system.slice AllowedCPUs=(all)' ] ||
	bad="$bad; first back was $(grep -m 1 '^restored: ' "$T/out.txt")"
board_standin
echo 0-2 > "$B/slice-system.slice"; echo 0-2 > "$B/slice-init.scope"; echo 0-2 > "$B/proc/irq/11/smp_affinity_list"
bench_board > "$T/out.txt" 2>&1
[ -z "$(cat "$B/slice-system.slice")" ] || bad="$bad; system.slice left on $(cat "$B/slice-system.slice")"
[ -z "$(cat "$B/slice-init.scope")" ] || bad="$bad; init.scope left on $(cat "$B/slice-init.scope")"
[ "$(cat "$B/proc/irq/11/smp_affinity_list")" = 0-3 ] || bad="$bad; IRQ 11 left on $(cat "$B/proc/irq/11/smp_affinity_list")"
grep -q 'system.slice was on CPUs 0-2 already' "$T/out.txt" || bad="$bad; didn't say what it found"
check bench-board-after-a-killed-run "$bad"

board_standin
BENCH_TUNE=0 bench_board > "$T/out.txt" 2>&1; rc=$?
bad=""
[ $rc = 0 ] || bad="exited $rc"
grep -q 'set-property' "$B/log" 2>/dev/null && bad="$bad; moved a slice"
grep -qv '^ondemand 0-3 $' "$B/during" && bad="$bad; changed the board ($(sort -u "$B/during" | tr '\n' ','))"
check bench-board-untuned "$bad"

# The full mode's last pass runs under schedutil, set by the protocol through bench-board.sh; then the board's own
# governor is back.
board_standin
MODE=full bench_board > "$T/out.txt" 2>&1; rc=$?
bad=$(restored "$T/out.txt")
[ $rc = 0 ] || bad="$bad; exited $rc"
[ "$(cut -d' ' -f1 "$B/during" | tr '\n' ' ')" = "performance performance performance schedutil " ] ||
	bad="$bad; passes ran under $(cut -d' ' -f1 "$B/during" | tr '\n' ' ')"
[ -s "$B/out/realtime-schedutil.csv" ] || bad="$bad; no realtime-schedutil.csv"
check bench-board-full-two-governors "$bad"

# What each mode asks VoiceBench to play: short and full the first three scenarios, dx7 the DX7 and wavetable ones, whose
# ramps have a top (160) and no time cap, and confirm their edge, filters each filter by itself offline,
# one ramp and the chords.
for m in short full dx7 filters; do
	board_standin
	MODE=$m bench_board > "$T/out.txt" 2>&1; rc=$?
	bad=""; [ $rc = 0 ] || bad="exited $rc"
	case $m in
	dx7)
		[ "$(grep -c -- '--scenario dx7-modern,dx7-mki,wavetable ' "$B/args")" = 2 ] || bad="$bad; not the three new scenarios in both passes"
		grep -- '--limits both' "$B/args" | grep -q -- '--to 160 .*--confirm-runs 3 --confirm-seconds 60' || bad="$bad; no top and confirm runs"
		grep -- '--limits both' "$B/args" | grep -q -- '--time-cap 0' || bad="$bad; the ramp has a time cap" ;;
	filters)
		[ "$(grep -c -- '--scenario filters ' "$B/args")" = 2 ] || bad="$bad; not each filter in the two offline passes"
		grep -- '--scenario filters ' "$B/args" | grep -q -- '--block 1,2,3,4,5,15,16,17,31,32,33,125,126,127,128 ' || bad="$bad; no odd lengths"
		grep -q -- '--mode switch' "$B/args" || bad="$bad; no changes of filter"
		grep -- '--limits lifted' "$B/args" | grep -q -- '--scenario filtered,lp24-res ' || bad="$bad; no ramp of the filtered voices"
		grep -- '--mode note-on' "$B/args" | grep -q -- '--scenario filtered,lp24-res ' || bad="$bad; no chords' starts" ;;
	*) ! grep -q 'dx7\|wavetable\|--scenario all' "$B/args" || bad="$bad; plays more than raw, filtered and fm" ;;
	esac
	check bench-board-$m-scenarios "$bad"
done

# kes4doxa: a Ctrl-C (or any drop) ends the ssh, not the run on the board, which kept the board's lock until
# HEADLESS_TIMEOUT. board-pause.sh's BOARD_RUN_GUARD, put in front of each run's command for the board, defines
# board_run_guard <command...>: it runs the command in a session of its own and stops that session (TERM, then KILL)
# when the ssh session's process (the remote shell's parent) is gone. Checked here with a stand-in for that process.
G=$(. ./board-pause.sh; printf '%s' "$BOARD_RUN_GUARD")
check() { if [ -z "$2" ]; then echo "PASS $1"; else echo "FAIL $1: ${2#; }"; failed=1; fi; }
# gone <pid> <seconds>: true once the process is gone (or a zombie), within the seconds given.
gone() {
	i=0
	while [ $i -lt $(($2 * 10)) ]; do
		s=$(awk '{ print $3 }' /proc/$1/stat 2>/dev/null) || return 0
		[ "$s" = Z ] && return 0
		sleep 0.1; i=$((i + 1))
	done
	return 1
}
# TERM to the background launcher alone, with the lock still held briefly after ssh exits.
bad=""
echo active > "$T/engine"; rm -f "$T/running" "$T/board.log"; touch "$T/hang"
PATH=$T/bin:$PATH setsid sh suites-run.sh </dev/null > "$T/out.txt" 2>&1 &
pid=$!
i=0; while [ ! -s "$T/running" ] && [ $i -lt 60 ]; do sleep 0.05; i=$((i + 1)); done
if [ -s "$T/running" ]; then
	child=$(cat "$T/running")
	exec 8>"$T/home/deluge-run/.board.lock"; flock 8
	kill -TERM "$pid"
	gone "$child" 2 || { bad="ssh survived TERM to the launcher"; kill -TERM "$child"; }
	i=0; while ! grep -q "waiting for the board's lock" "$T/out.txt" && [ $i -lt 20 ]; do sleep 0.05; i=$((i + 1)); done
	flock -u 8; exec 8>&-
	wait "$pid"; rc=$?
	[ "$rc" = 143 ] || bad="$bad; exit $rc"
	grep -q 'started while locked' "$T/board.log" && bad="$bad; started while locked"
	grep -q "waiting for the board's lock" "$T/out.txt" || bad="$bad; no wait message"
	[ "$(cat "$T/engine")" = active ] || bad="$bad; service left stopped"
else bad="ssh never ran"; kill -KILL -"$pid" 2>/dev/null; fi
check pause-term-launcher "$bad"
rm -f "$T/hang"
bad=""
[ -n "$G" ] || bad="no BOARD_RUN_GUARD in board-pause.sh"
# The ssh drops: its stand-in (the remote shell's parent) is killed while the run sleeps; the run and its children go,
# a child in a process group of its own too: timeout makes one, as the runs' timeout -s KILL 150 does (on the board,
# 2026-12-13, a group kill left it and HeadlessTests running, holding the lock).
rm -f "$T/pid" "$T/child"
sh -c 'sh -c "$1" & wait' _ "$G board_run_guard sh -c 'echo \$\$ > $T/pid; timeout -s KILL 30 sleep 30 & echo \$! > $T/child; wait'" \
	< /dev/null > /dev/null 2>&1 &
sshd=$!
i=0; while { [ ! -s "$T/pid" ] || [ ! -s "$T/child" ]; } && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
if [ -s "$T/pid" ] && [ -s "$T/child" ]; then
	kill -KILL $sshd; wait $sshd 2>/dev/null
	gone "$(cat "$T/pid")" 5 || bad="$bad; the run still going 5 s after its ssh dropped"
	gone "$(cat "$T/child")" 5 || bad="$bad; the run's child still going 5 s after its ssh dropped"
	kill -KILL "$(cat "$T/pid")" "$(cat "$T/child")" 2>/dev/null
else bad="$bad; the guarded command never started"; kill -KILL $sshd 2>/dev/null; fi
check guard-ssh-drop "$bad"
# TERM ends flock. Its exit must not cancel the watcher's KILL of a stubborn grandchild.
bad=""
cat > "$T/stubborn" <<EOF
trap 'echo TERM > "$T/term"' TERM
echo \$\$ > "$T/stubborn.pid"
while :; do sleep 1; done
EOF
# A slow process scan must not stretch a grace period into many polls.
cat > "$T/bin/pkill" <<EOF
#!/bin/sh
[ "\$1" != -0 ] || sleep 4
exec $(command -v pkill) "\$@"
EOF
chmod +x "$T/bin/pkill"
PATH=$T/bin:$PATH sh -c 'sh -c "$1" & wait' _ "$G board_run_guard flock $T/lock timeout -s KILL 15 sh $T/stubborn" \
	</dev/null >/dev/null 2>&1 &
sshd=$!
i=0; while [ ! -s "$T/stubborn.pid" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
kill -KILL "$sshd"; wait "$sshd" 2>/dev/null
if [ -s "$T/stubborn.pid" ]; then
	child=$(cat "$T/stubborn.pid")
	group=$(ps -o pgid= -p "$child" | tr -d ' ')
	flock -w 5 "$T/lock" true || bad="lock still held after 5 s"
	[ -s "$T/term" ] || bad="$bad; TERM never reached the test"
	gone "$child" 1 || bad="$bad; no KILL after TERM"
	[ -z "$bad" ] || kill -KILL -"$group" 2>/dev/null
else bad="test never started"; fi
check guard-stubborn "$bad"
# With the ssh there, the run is left alone: its exit status and its input go through, and it ends when it ends.
bad=""
[ -n "$G" ] || bad="no BOARD_RUN_GUARD in board-pause.sh"
sh -c "$G board_run_guard sh -c 'exit 3'" < /dev/null > /dev/null 2>&1; rc=$?
[ $rc = 3 ] || bad="$bad; exit $rc, not the run's 3"
out=$(echo through | sh -c "$G board_run_guard cat" 2>&1)
[ "$out" = through ] || bad="$bad; input not passed to the run (got '$out')"
# A background job inherits ignored INT unless the guard restores it.
sh -c "$G board_run_guard sh -c 'trap \"exit 130\" INT; kill -INT \$\$; exit 0'" </dev/null 2>/dev/null; rc=$?
[ "$rc" = 130 ] || bad="$bad; guarded shell ignored INT (exit $rc)"
check guard-run-untouched "$bad"
# Without BOARD, and without ~/.config/deluq/board, a run script says how to set it and goes nowhere; with the file, BOARD is
# its first line; the environment wins over the file.
bad=""
out=$(env -u BOARD HOME="$T/nohome" sh ./suites-run.sh 2>&1); rc=$?
[ $rc != 0 ] || bad="exit 0"
case $out in *"BOARD=user@host"*"~/.config/deluq/board"*) ;; *) bad="$bad; no message (got '$out')" ;; esac
mkdir -p "$T/home/.config/deluq" && printf 'me@fromfile\nsecond line\n' > "$T/home/.config/deluq/board"
[ "$(env -u BOARD HOME="$T/home" sh -c '. ./board-env.sh; echo $BOARD')" = me@fromfile ] || bad="$bad; the file's first line isn't BOARD"
[ "$(BOARD=me@env HOME="$T/home" sh -c '. ./board-env.sh; echo $BOARD')" = me@env ] || bad="$bad; the environment doesn't win"
[ "$(env -u HEADLESS_AUDIO sh -c '. ./board-env.sh; echo $HEADLESS_AUDIO')" = auto ] || bad="$bad; the card isn't auto"
check board-env "$bad"
rm -rf "$T"
exit $failed
