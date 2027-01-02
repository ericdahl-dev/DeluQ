#!/bin/sh
# The board half of suites-run.sh, which copies it to ~/deluge-run/suites with the executables and runs it there under
# the board's lock: each suite run directly (the board has the armhf libraries; /etc/security/limits.d gives arduino
# real-time rights), one summary line per suite, output in suite-<name>[-<try>].txt. DELUGE_DOCKER=1 runs each in
# the deluge-armhf container instead, as before the board had the armhf libraries.
# Env (from suites-run.sh): RECORDED (where InstrumentTests looks for its recorded values: the container mounts them
#   there), OLD_FILES (the same for the files old firmware saved), HEADLESS_AUDIO (default auto), HEADLESS_SECONDS, HEADLESS_PLAY_SECONDS, HEADLESS_TIMEOUT,
#   HEADLESS_RETRY_DELAY, SUITES_TIMEOUT, DELUGE_DOCKER
# suites.txt (copied with this script) says which suites are pure. Checked off the board by suites-board-test.sh.
cd ~/deluge-run/suites || exit 1
S=$PWD
ulimit -c 0
# Without real-time rights (rtprio 80, what the audio thread asks for) HeadlessTests falls back to SCHED_OTHER and
# still passes: natively, stop if limits.d isn't applied (the container gets them from its docker run options).
r=$(ulimit -r)
if [ "${DELUGE_DOCKER:-0}" != 1 ] && [ "$r" != unlimited ] && ! [ "$r" -ge 80 ] 2>/dev/null; then
	echo "no rtprio: limits.d not applied" >&2; exit 1
fi
total=${SUITES_TIMEOUT:-1800}
delay=${HEADLESS_RETRY_DELAY:-20}
case $total in 0*|*[!0-9]*) echo "invalid SUITES_TIMEOUT: $total" >&2; exit 1 ;; esac
set -- $(awk '$1 !~ /^#/ && NF && $4 == "pure" { print $1 }' "$S/suites.txt") RenderSpike HeadlessTests Streaming32K Takes32K Card32K
job= card= watcher= container=
cleanup() {
	trap '' TERM INT HUP USR1 PIPE
	[ -z "$watcher" ] || kill "$watcher" 2>/dev/null
	if [ -n "$job" ]; then
		# timeout leads its group. A copy, sleep or docker client may have no group of its own.
		kill -KILL -"$job" 2>/dev/null || kill -KILL "$job" 2>/dev/null
		wait "$job" 2>/dev/null
	fi
	[ -z "$card" ] || rm -f "$card"
	if [ -n "$container" ]; then
		timeout -s KILL 5 docker rm -f "$container" >/dev/null 2>&1 ||
			echo "Couldn't confirm removal of $container" >&2
	fi
}
expired() {
	echo "$name: FAIL (Stopped at the total limit of $total s)" >&2
	for left in $pending; do echo "$left: NOT RUN"; done
	exit 124
}
trap cleanup EXIT
trap 'exit 143' TERM
trap 'exit 130' INT
trap 'exit 129' HUP
trap 'exit 141' PIPE
trap expired USR1
# Watch the original parent even when run by hand. Use the board's monotonic clock.
(
	read -r now rest < /proc/uptime
	end=$((${now%.*} + total))
	trap 'kill "$tick" 2>/dev/null; exit' TERM
	while :; do
		sleep 1 & tick=$!
		wait "$tick"
		read -r pid comm state parent rest < /proc/$$/stat || exit
		[ "$parent" = "$PPID" ] || { kill -HUP "$$"; exit; }
		read -r now rest < /proc/uptime
		[ "${now%.*}" -lt "$end" ] || { kill -USR1 "$$"; exit; }
	done
) &
watcher=$!

# run <log> <command...>. Only redirect the child so traps can report during wait.
run() {
	log=$1; shift
	if [ "$1" = docker ]; then
		container="deluq-suites-$$-$name-${try:-1}"
		shift 2
		set -- docker run --name "$container" "$@"
	fi
	"$@" > "$log" 2>&1 & job=$!
	wait "$job"; status=$?
	job= container=
	return "$status"
}
# in_docker <docker run options> -- <VAR=value...>: docker run's start for a suite in deluge-armhf, this folder at /run,
# each VAR=value as -e with this folder's path in it made /run.
in_docker() {
	o=""; while [ "$1" != -- ]; do o="$o $1"; shift; done; shift
	for a in "$@"; do o="$o -e $(echo "$a" | sed "s|$S|/run|g")"; done
	echo "docker run --rm --ulimit core=0 -u 1000:1000 -e HOME=/tmp -v $S:/run -w /run$o deluge-armhf"
}
failed=0
# report <suite> <exit status> <output file> [extra lines' pattern]: PASS/FAIL, CppUTest's count line, what the suite
# prints of its audio.
report() {
	counts=$(grep -E '^(OK|Errors) \(' "$3" | tail -1)
	extra=""
	[ -n "$4" ] && extra=$(grep -E "$4" "$3" | tr '\n' ' ' | sed 's/ *$//')
	# A run of no tests (all filtered out, say) is no pass: pc-suites.sh refuses one too.
	if [ "$2" = 0 ] && [ -n "$counts" ] && ! echo "$counts" | grep -qE '^OK \((0 tests|[0-9]+ tests, 0 ran)'; then verdict=PASS
	else verdict="FAIL (exit $2)"; failed=1; fi
	echo "$1: $verdict ${counts:-no CppUTest summary}${extra:+ | $extra}"
	[ "$verdict" = PASS ] || {
		# 137: timeout -s KILL stopped the run at its time limit, not a test that failed.
		[ "$2" != 137 ] || echo "    Stopped at its limit of ${limit:-?} s, in $(grep -aoE '^TEST\([A-Za-z0-9_]+, [A-Za-z0-9_]+\)' "$3" | tail -1)"
		grep -vE '^$' "$3" | tail -15 | sed 's/^/    /'
	}
}
# pure <suite> [VAR=value...]: a suite that needs no audio device.
pure() {
	t=$1; shift; limit=600
	if [ "${DELUGE_DOCKER:-0}" = 1 ]; then
		v=""; [ $t = InstrumentTests ] && v="-v $S/recorded:$RECORDED:ro -v $S/old_files:$OLD_FILES:ro"
		run "$S/suite-$t.txt" $(in_docker $v -- "$@") timeout -s KILL 600 /run/$t
	else run "$S/suite-$t.txt" env HOME=/tmp "$@" timeout -s KILL 600 "$S/$t"; fi
}
# headless <name> <card image> [-sg <group>...]: HeadlessTests as headless-run.sh runs it: real-time, through the sound card,
# which may be busy for a while after another run. With groups, those only.
headless() {
	name=$1; source=$2; shift 2; limit=${HEADLESS_TIMEOUT:-600}
	for try in 1 2 3 4; do
		out="$S/suite-$name-$try.txt"
		card="${source%.img}-$name-$try.img"
		if ! run "$out" cp "$source" "$card"; then
			rc=1
		else
			H="HEADLESS_AUDIO=${HEADLESS_AUDIO:-auto} HEADLESS_CARD=$card HEADLESS_SECONDS=$HEADLESS_SECONDS HEADLESS_PLAY_SECONDS=$HEADLESS_PLAY_SECONDS"
			if [ "${DELUGE_DOCKER:-0}" = 1 ]; then
				run "$out" $(in_docker --init --group-add "$(getent group audio | cut -d: -f3)" --device /dev/snd --cap-add SYS_NICE \
					--cap-add IPC_LOCK --ulimit rtprio=95 --ulimit memlock=-1 -- $H) \
					timeout -s KILL "$limit" /run/HeadlessTests -v "$@"
			else
				run "$out" env HOME=/tmp $H timeout -s KILL "$limit" "$S/HeadlessTests" -v "$@"
			fi
			rc=$?
		fi
		rm -f "$card" || exit 1
		card=
		# ALSA open or setup, including auto selection and HeadlessPlayback's whyNot.
		[ "$try" -lt 4 ] && grep -av 'host_audio: passed over:' "$out" |
			grep -Eq '(host_audio: .*(: |periods \()|sound card .* not there( after [0-9.]+ s)? \(.*)Device or resource busy([;)]|$)' || break
		echo "$name: the sound card is busy, retrying in $delay s"
		run /dev/null sleep "$delay"
	done
	report "$name" "$rc" "$out" 'underruns|audio routine|real-time'
}

while [ "$#" -gt 0 ]; do
	name=$1; shift
	pending=$*
	case $name in
	RenderSpike)
		pure RenderSpike RENDER_VOICES=1 RENDER_WAV="$S/render_spike_1v.wav"
		report RenderSpike $? "$S/suite-RenderSpike.txt" 'voices sounding|rendered' ;;
	HeadlessTests) headless "$name" "$S/card.img" ;;
	Streaming32K|Takes32K|Card32K)
		# The groups that need a real card's 32 KiB clusters (scripts/card32k-groups.sh).
		list="$S/groups-$(echo "$name" | tr 'A-Z' 'a-z').txt"
		if [ ! -s "$list" ] || [ ! -s "$S/card32k.img" ]; then
			echo "$name: FAIL (no $list, or no $S/card32k.img, to run on)"; failed=1; continue
		fi
		headless "$name" "$S/card32k.img" $(sed 's/^/-sg /' "$list") ;;
	*)
		pure "$name"
		report "$name" $? "$S/suite-$name.txt" ;;
	esac
done
exit "$failed"
