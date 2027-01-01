#!/bin/sh
# The board half of suites-run.sh, which copies it to ~/deluge-run/suites with the executables and runs it there under
# the board's lock: each suite run directly (the board has the armhf libraries; /etc/security/limits.d gives arduino
# real-time rights), one summary line per suite, each suite's output in suite-<name>.txt. DELUGE_DOCKER=1 runs each in
# the deluge-armhf container instead, as before the board had the armhf libraries.
# Env (from suites-run.sh): RECORDED (where InstrumentTests looks for its recorded values: the container mounts them
#   there), OLD_FILES (the same for the files old firmware saved), HEADLESS_AUDIO (default auto), HEADLESS_SECONDS, HEADLESS_PLAY_SECONDS, HEADLESS_TIMEOUT, DELUGE_DOCKER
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
		$(in_docker $v -- "$@") timeout -s KILL 600 /run/$t > "$S/suite-$t.txt" 2>&1
	else env HOME=/tmp "$@" timeout -s KILL 600 "$S/$t" > "$S/suite-$t.txt" 2>&1; fi
}
# The suites that need nothing of their own are those suites.txt marks pure (column 4); the others follow, each with its own.
for t in $(awk '$1 !~ /^#/ && NF && $4 == "pure" { print $1 }' "$S/suites.txt"); do
	pure $t && rc=0 || rc=$?
	report $t $rc "$S/suite-$t.txt"
done
# As spike-run.sh runs it: one voice, offline, into a WAV.
pure RenderSpike RENDER_VOICES=1 RENDER_WAV="$S/render_spike_1v.wav" && rc=0 || rc=$?
report RenderSpike $rc "$S/suite-RenderSpike.txt" 'voices sounding|rendered'
# headless <name> <card image> [-sg <group>...]: HeadlessTests as headless-run.sh runs it: real-time, through the sound card,
# which may be busy for a while after another run. With groups, those only.
headless() {
	name=$1; card=$2; shift 2; limit=$HEADLESS_TIMEOUT
	H="HEADLESS_AUDIO=${HEADLESS_AUDIO:-auto} HEADLESS_CARD=$card HEADLESS_SECONDS=$HEADLESS_SECONDS HEADLESS_PLAY_SECONDS=$HEADLESS_PLAY_SECONDS"
	for try in 1 2 3 4; do
		if [ "${DELUGE_DOCKER:-0}" = 1 ]; then
			$(in_docker --init --group-add "$(getent group audio | cut -d: -f3)" --device /dev/snd --cap-add SYS_NICE \
				--cap-add IPC_LOCK --ulimit rtprio=95 --ulimit memlock=-1 -- $H) \
				timeout -s KILL $HEADLESS_TIMEOUT /run/HeadlessTests -v "$@" > "$S/suite-$name.txt" 2>&1 && rc=0 || rc=$?
		else
			env HOME=/tmp $H timeout -s KILL $HEADLESS_TIMEOUT "$S/HeadlessTests" -v "$@" > "$S/suite-$name.txt" 2>&1 \
				&& rc=0 || rc=$?
		fi
		grep -qi busy "$S/suite-$name.txt" && [ $try -lt 4 ] || break
		echo "$name: the sound card is busy, retrying in 20 s"; sleep 20
	done
	report $name $rc "$S/suite-$name.txt" 'underruns|audio routine|real-time'
}
headless HeadlessTests "$S/card.img"
# The card above has 512-byte clusters; a real one's are 32 KiB, and the tests that need those (noRealCard(), sampled_song.h:
# sampled synths, audio clips, takes, kit swaps, WAV files, about a hundred) return early on it and count as passed. So the
# groups that have such tests run again on a card like a real one, as pc-suites.sh's Streaming32K, Takes32K and Card32K do. suites-run.sh
# ships the card (card32k.img) and the lists of groups (scripts/card32k-groups.sh), each run on a copy of its own.
for name in Streaming32K Takes32K Card32K; do
	list="$S/groups-$(echo $name | tr 'A-Z' 'a-z').txt"
	if [ ! -s "$list" ] || [ ! -s "$S/card32k.img" ]; then
		echo "$name: FAIL (no $list, or no $S/card32k.img, to run on)"; failed=1; continue
	fi
	cp "$S/card32k.img" "$S/card32k-$name.img"
	headless $name "$S/card32k-$name.img" $(sed 's/^/-sg /' "$list")
	rm -f "$S/card32k-$name.img"
done
exit $failed
