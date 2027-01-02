#!/bin/sh
# Checks suites-board.sh without the board: stand-in suites (shell scripts that log how they were run and print a
# CppUTest summary) in a scratch HOME, a stand-in docker that logs it was called, and a stand-in for the real-time limit
# (ulimit -r) each case gives, so the caller's own limit doesn't matter (docker's default is 0, which a non-root user
# can't raise). By default the suites must run natively, no docker; with DELUGE_DOCKER=1, through docker as before.
# Run on the devvm:
#   ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -v \$PWD:/src -w /src deluge-host sh suites-board-test.sh"
cd "$(dirname "$0")" || exit 1
SCRIPT=$PWD/suites-board.sh
MANIFEST=$PWD/suites.txt
# The suites the board runs: suites.txt's lines whose board column isn't -.
BOARD_SUITES=$(echo $(awk '$1 !~ /^#/ && NF && $4 != "-" { print $1 }' "$MANIFEST"))
N_SUITES=$(echo $BOARD_SUITES | wc -w)
failed=0
fail() { echo "FAIL $case: $*"; failed=1; }

# setup: a scratch HOME with the suites folder, the stand-ins, and docker on PATH.
setup() {
	T=$(mktemp -d)
	S=$T/deluge-run/suites
	mkdir -p "$S/recorded" "$S/old_files" "$T/bin"
	# No 20 s sleeps even against the old script.
	printf '#!/bin/sh\n[ "$1" = 20 ] || exec /bin/sleep "$@"\n' > "$T/bin/sleep"; chmod +x "$T/bin/sleep"
	cp "$MANIFEST" "$S/suites.txt"
	# What suites-run.sh ships beside the card images: the groups to run again on the card of 32 KiB clusters.
	printf 'SampleStreaming\nAudioClip\n' > "$S/groups-streaming32k.txt"
	echo original > "$S/card.img"
	echo a card of 32 KiB clusters > "$S/card32k.img"
	printf 'SavedMidway\nFailedTake\n' > "$S/groups-takes32k.txt"
	printf 'KitSongSwap\nTakes\n' > "$S/groups-card32k.txt"
	for t in $BOARD_SUITES; do
		cat > "$S/$t" <<EOF
#!/bin/sh
echo "$t args=\$* HOME=\$HOME RENDER_WAV=\${RENDER_WAV:-} HEADLESS_AUDIO=\${HEADLESS_AUDIO:-} HEADLESS_CARD=\${HEADLESS_CARD:-} HEADLESS_SECONDS=\${HEADLESS_SECONDS:-} HEADLESS_PLAY_SECONDS=\${HEADLESS_PLAY_SECONDS:-}" >> "$T/ran.log"
if [ "$t" = HeadlessTests ]; then
	if [ -n "\$SAMPLES" ]; then
		cat "\$HEADLESS_CARD" >> "$T/cards"
		echo changed > "\$HEADLESS_CARD"
		case "\$*" in
		-v) echo "firmware thread NOT real-time (1): on a busy host the audio routine may be held off"
		    echo "TEST(CommandPath, AVolumeTurnedWhileTheCardIsBusy)"
		    echo "storage: Device or resource busy"
		    echo "host_audio: passed over: Other USB: Device or resource busy" ;;
		*SampleStreaming*) reason="host_audio: open hw:1: Device or resource busy" ;;
		*SavedMidway*) reason="host_audio: USB Audio: Device or resource busy" ;;
		*KitSongSwap*) reason="sound card (any USB interface) not there (USB Audio: Device or resource busy)" ;;
		esac
		if [ -n "\$reason" ] && [ ! -e "$T/\$2-\$3" ]; then
			touch "$T/\$2-\$3"; echo "\$reason"; exit 1
		fi
	fi
	if [ -n "\$HANG" ]; then
		trap '' TERM HUP INT
		echo "\$\$ \$PPID" > "$T/test"
		exec sleep 12
	fi
fi
if [ "\${SLOW:-}" = $t ]; then echo "TEST(Slow, one) starts"; sleep 5; fi
if [ "\${ZERO:-}" = $t ]; then echo "OK (0 tests, 0 ran, 0 checks, 0 ignored, 0 filtered out, 0 ms)"
else echo "OK (1 tests, 1 ran, 1 checks, 0 ignored, 0 filtered out, 1 ms)"; fi
EOF
		chmod +x "$S/$t"
	done
	printf '#!/bin/sh\necho "docker $*" >> "%s/docker.log"\necho "OK (1 tests, 1 ran, 1 checks, 0 ignored, 0 filtered out, 1 ms)"\n' "$T" > "$T/bin/docker"
	chmod +x "$T/bin/docker"
}
# run <rtprio> [VAR=value...]: suites-board.sh with the env, its ulimit -r answering <rtprio> (as limits.d would give
# the board's arduino) and every other ulimit the real one.
run() {
	r=$1; shift
	HOME=$T PATH=$T/bin:$PATH RECORDED=/r OLD_FILES=/o HEADLESS_RETRY_DELAY=0 HEADLESS_SECONDS=7 HEADLESS_PLAY_SECONDS=8 HEADLESS_TIMEOUT=30 env --default-signal=INT "$@" sh -c '
		echo $$ > "$HOME/runner"
		exec 9>"$HOME/lock"; flock 9
		rtprio=$1; script=$2; shift 2
		ulimit() { if [ "$*" = -r ]; then echo "$rtprio"; else command ulimit "$@"; fi; }
		. "$script"' sh "$r" "$SCRIPT" > "$T/out.txt" 2>&1
}

case=native; setup; run 95 env
[ -e "$T/docker.log" ] && fail "docker was called: $(head -1 "$T/docker.log" | cut -c1-160)"
for t in $BOARD_SUITES; do
	grep -q "^$t: PASS" "$T/out.txt" || fail "no '$t: PASS' line"
	grep -q "^$t " "$T/ran.log" 2>/dev/null || fail "$t didn't run"
done
grep -q "^RenderSpike .*HOME=/tmp RENDER_WAV=$S/render_spike_1v.wav" "$T/ran.log" 2>/dev/null || fail "RenderSpike's WAV isn't $S/render_spike_1v.wav"
grep -q "^HeadlessTests args=-v HOME=/tmp .*HEADLESS_AUDIO=auto HEADLESS_CARD=$S/card-.*\.img HEADLESS_SECONDS=7 HEADLESS_PLAY_SECONDS=8" \
	"$T/ran.log" 2>/dev/null || fail "HeadlessTests ran without -v, auto, a copy of $S/card.img or the env's seconds"
# The card of 32 KiB clusters: the groups noRealCard() tests need run again on it, as pc-suites.sh's Streaming32K,
# Takes32K and Card32K do. On the card of 512-byte clusters those tests return early and count as passed (Dex fcf8cb8r).
for n in Streaming32K:SampleStreaming:AudioClip Takes32K:SavedMidway:FailedTake Card32K:KitSongSwap:Takes; do
	name=${n%%:*}; g1=$(echo "$n" | cut -d: -f2); g2=$(echo "$n" | cut -d: -f3)
	grep -q "^$name: PASS" "$T/out.txt" || fail "no '$name: PASS' line"
	grep -q "^HeadlessTests args=-v -sg $g1 -sg $g2 HOME=/tmp .*HEADLESS_CARD=$S/card32k.*\.img " "$T/ran.log" 2>/dev/null ||
		fail "$name: HeadlessTests didn't run '-sg $g1 -sg $g2' on a copy of $S/card32k.img"
done
[ $failed = 0 ] && echo "PASS $case"
rm -rf "$T"

# A suite that ran no test is no pass (pc-suites.sh refuses one too): "OK (0 tests" in any suite fails the run.
case=zero-tests; failed_before=$failed; failed=0; setup; run 95 env ZERO=ParameterTests
grep -q "^ParameterTests: FAIL" "$T/out.txt" || fail "a run of 0 tests is called: $(grep '^ParameterTests' "$T/out.txt")"
[ $failed = 0 ] && echo "PASS $case"
[ $failed_before = 0 ] || failed=1
rm -rf "$T"

# A run that hits its limit says so, with the test it was in, and fails.
case=limit-hit; failed_before=$failed; failed=0; setup; run 95 env SLOW=HeadlessTests HEADLESS_TIMEOUT=1
grep -q "^HeadlessTests: FAIL (exit 137)" "$T/out.txt" || fail "a killed run is called: $(grep '^HeadlessTests' "$T/out.txt")"
grep -q "Stopped at its limit of 1 s, in TEST(Slow, one)" "$T/out.txt" || fail "doesn't say the limit was hit: $(grep -i limit "$T/out.txt")"
[ $failed = 0 ] && echo "PASS $case"
[ $failed_before = 0 ] || failed=1
rm -rf "$T"

# Without the groups' lists the 32K runs can't happen: that is a failure, not a skip.
case=no-groups; failed_before=$failed; failed=0; setup; rm -f "$S/groups-streaming32k.txt"; run 95 env
grep -q "^Streaming32K: FAIL" "$T/out.txt" || fail "no Streaming32K failure without its group list: $(grep '^Streaming32K' "$T/out.txt")"
[ $failed = 0 ] && echo "PASS $case"
[ $failed_before = 0 ] || failed=1
rm -rf "$T"

# Natively without real-time rights (limits.d not applied): the suites would pass on SCHED_OTHER, so nothing runs.
case=no-rtprio; failed_before=$failed; failed=0; setup; run 0 env
[ -e "$T/ran.log" ] && fail "ran without rtprio: $(head -1 "$T/ran.log" | cut -c1-80)"
grep -q "no rtprio: limits.d not applied" "$T/out.txt" || fail "doesn't say limits.d isn't applied"
[ $failed = 0 ] && echo "PASS $case"
[ $failed_before = 0 ] || failed=1
rm -rf "$T"

# Natively with an rtprio limit below the audio thread's SCHED_FIFO 80 (codec_ring.cpp): it would drop to
# SCHED_OTHER all the same, so nothing runs.
case=low-rtprio; failed_before=$failed; failed=0; setup; run 50 env
[ -e "$T/ran.log" ] && fail "ran with rtprio 50: $(head -1 "$T/ran.log" | cut -c1-80)"
grep -q "no rtprio: limits.d not applied" "$T/out.txt" || fail "doesn't say limits.d isn't applied"
[ $failed = 0 ] && echo "PASS $case"
[ $failed_before = 0 ] || failed=1
rm -rf "$T"

# The fallback: DELUGE_DOCKER=1 runs every suite in deluge-armhf, as before, and nothing natively.
case=docker; failed_before=$failed; failed=0; setup; run 0 env DELUGE_DOCKER=1
n=$(grep -c ' deluge-armhf ' "$T/docker.log" 2>/dev/null)
[ "${n:-0}" = "$((N_SUITES + 3))" ] || fail "${n:-0} docker runs of deluge-armhf, not $N_SUITES and the three on the 32 KiB card"
[ -e "$T/ran.log" ] && fail "ran natively: $(head -1 "$T/ran.log" | cut -c1-80)"
grep -q -- "-v $S/recorded:/r:ro .*deluge-armhf timeout -s KILL 600 /run/InstrumentTests" "$T/docker.log" 2>/dev/null ||
	fail "InstrumentTests' docker run doesn't mount the recorded values at RECORDED"
grep -q -- "-v $S/old_files:/o:ro .*deluge-armhf timeout -s KILL 600 /run/InstrumentTests" "$T/docker.log" 2>/dev/null ||
	fail "InstrumentTests' docker run doesn't mount the old files at OLD_FILES"
grep -q -- "--ulimit rtprio=95 --ulimit memlock=-1 .*-e HEADLESS_CARD=/run/card-.*\.img .* deluge-armhf timeout -s KILL 30 /run/HeadlessTests -v" \
	"$T/docker.log" 2>/dev/null || fail "HeadlessTests' docker run lost its real-time rights, card or timeout"
[ $failed = 0 ] && echo "PASS $case"
[ $failed_before = 0 ] || failed=1
rm -rf "$T"

# Only ALSA's EBUSY, including auto selection and HeadlessPlayback's whyNot, earns another try.
case=busy; failed_before=$failed; failed=0; setup
run 95 env SAMPLES=1
[ "$(grep -c '^HeadlessTests args=-v HOME' "$T/ran.log")" = 1 ] || fail "retried the warning or test name"
[ "$(grep -c '^HeadlessTests ' "$T/ran.log")" = 7 ] || fail "expected one run and three pairs"
for name in Streaming32K Takes32K Card32K; do
	grep -q 'Device or resource busy' "$S/suite-$name-1.txt" && grep -q '^OK' "$S/suite-$name-2.txt" ||
		fail "$name lost a try's output"
	grep -q "^$name: PASS" "$T/out.txt" || fail "$name didn't report the last try"
done
[ "$(cat "$S/card.img")" = original ] && [ "$(cat "$S/card32k.img")" = "a card of 32 KiB clusters" ] &&
	[ "$(grep -c '^a card of 32' "$T/cards")" = 6 ] || fail "reused or wrote a shipped image"
[ "$(find "$S" -name '*.img' | wc -l)" = 2 ] || fail "left a copy behind"
[ $failed = 0 ] && echo "PASS $case"
[ $failed_before = 0 ] || failed=1
rm -rf "$T"

# The same budget covers pure suites and the wait before a retry.
for case in deadline-pure deadline-delay; do
	failed_before=$failed; failed=0; setup
	if [ "$case" = deadline-pure ]; then
		run 95 env SLOW=SurfaceTests SUITES_TIMEOUT=1; rc=$?
		grep -q '^ParameterTests: NOT RUN' "$T/out.txt" || fail "started the next suite"
	else
		run 95 env SAMPLES=1 SUITES_TIMEOUT=1 HEADLESS_RETRY_DELAY=4; rc=$?
		grep -q 'retrying in 4 s' "$T/out.txt" && [ ! -e "$S/suite-Streaming32K-2.txt" ] || fail "missed the retry wait"
	fi
	[ "$rc" = 124 ] && grep -q '^Card32K: NOT RUN' "$T/out.txt" || fail "no deadline failure (exit $rc)"
	[ $failed = 0 ] && echo "PASS $case"
	[ $failed_before = 0 ] || failed=1
	rm -rf "$T"
done

# The runner holds fd 9 as under flock. The test ignores TERM in timeout's process group.
for stop in TERM INT HUP parent deadline docker; do
	case=stop-$stop; failed_before=$failed; failed=0; setup
	d=0; total=30
	if [ "$stop" = docker ]; then
		d=1
		# The daemon's child lives outside docker run's process group.
		cat > "$T/bin/docker" <<EOF
#!/bin/sh
case "\$1" in
run)
	case "\$*" in *HeadlessTests*)
		while [ "\$#" -gt 0 ] && [ "\$1" != --name ]; do shift; done
		echo "\$2" > "$T/name"
		setsid sleep 12 & echo "\$! 0" > "$T/test"; wait ;;
	*) echo "OK (1 tests, 1 ran)" ;; esac ;;
rm) [ "\$*" = "rm -f \$(cat "$T/name")" ] && kill -KILL "\$(cut -d' ' -f1 "$T/test")" ;;
esac
EOF
	fi
	[ "$stop" != deadline ] || total=1
	run 95 env DELUGE_DOCKER=$d HANG=1 SUITES_TIMEOUT=$total &
	parent=$!
	i=0; while [ ! -s "$T/test" ] && [ $i -lt 60 ]; do sleep 0.05; i=$((i + 1)); done
	if [ -s "$T/test" ]; then
		read testpid group < "$T/test"
		runner=$(cat "$T/runner")
		case $stop in
		parent) kill -KILL "$parent"; wait "$parent" 2>/dev/null ;;
		deadline) : ;;
		docker) kill -TERM "$runner" ;;
		*) kill -"$stop" "$runner" ;;
		esac
		if ! flock -w 3 "$T/lock" true; then
			fail "lock held"
			[ "$group" = 0 ] || kill -KILL -"$group" 2>/dev/null
			kill -KILL "$runner" 2>/dev/null
		fi
		if [ -r "/proc/$testpid/stat" ] && [ "$(awk '{print $3}' "/proc/$testpid/stat")" != Z ]; then
			fail "test survived"; kill -KILL "$testpid" 2>/dev/null
		fi
		[ "$stop" = parent ] || { wait "$parent" 2>/dev/null && fail "exited 0"; }
		if [ "$stop" = deadline ]; then
			grep -q 'total limit of 1 s' "$T/out.txt" || fail "didn't say time was up"
			for name in Streaming32K Takes32K Card32K; do
				grep -q "^$name: NOT RUN" "$T/out.txt" || fail "$name not named"
			done
		fi
		[ "$(find "$S" -name '*.img' | wc -l)" = 2 ] || fail "left a copy behind"
	else fail "test didn't start"; kill -KILL "$parent" 2>/dev/null; fi
	[ $failed = 0 ] && echo "PASS $case"
	[ $failed_before = 0 ] || failed=1
	rm -rf "$T"
done
exit $failed
