#!/bin/sh
# The board half of suites-run.sh, which copies it to ~/deluge-run/suites with the executables and runs it there under
# the board's lock: each suite in deluge-armhf, one summary line per suite, each suite's output in suite-<name>.txt.
# Env (from suites-run.sh): RECORDED, HEADLESS_SECONDS, HEADLESS_PLAY_SECONDS, HEADLESS_TIMEOUT
cd ~/deluge-run/suites || exit 1
S=$PWD
G=$(getent group audio | cut -d: -f3)
failed=0
# report <suite> <exit status> <output file> [extra lines' pattern]: PASS/FAIL, CppUTest's count line, what the suite
# prints of its audio.
report() {
	counts=$(grep -E '^(OK|Errors) \(' "$3" | tail -1)
	extra=""
	[ -n "$4" ] && extra=$(grep -E "$4" "$3" | tr '\n' ' ' | sed 's/ *$//')
	if [ "$2" = 0 ] && [ -n "$counts" ]; then verdict=PASS; else verdict="FAIL (exit $2)"; failed=1; fi
	echo "$1: $verdict ${counts:-no CppUTest summary}${extra:+ | $extra}"
	[ "$verdict" = PASS ] || grep -vE '^$' "$3" | tail -15 | sed 's/^/    /'
}
pure() {
	t=$1; shift
	docker run --rm -u 1000:1000 --ulimit core=0 -e HOME=/tmp -v "$S":/run -w /run "$@" deluge-armhf timeout -s KILL 600 /run/$t > "$S/suite-$t.txt" 2>&1
}
for t in SurfaceTests ParameterTests; do
	pure $t && rc=0 || rc=$?
	report $t $rc "$S/suite-$t.txt"
done
pure InstrumentTests -v "$S/recorded:$RECORDED:ro" && rc=0 || rc=$?
report InstrumentTests $rc "$S/suite-InstrumentTests.txt"
# As spike-run.sh runs it: one voice, offline, into a WAV.
pure RenderSpike -e RENDER_VOICES=1 -e RENDER_WAV=/run/render_spike_1v.wav && rc=0 || rc=$?
report RenderSpike $rc "$S/suite-RenderSpike.txt" 'voices sounding|rendered'
# As headless-run.sh runs it: real-time, through the EVO 4, which may be busy for a while after another run.
for try in 1 2 3 4; do
	docker run --rm --init --ulimit core=0 -u 1000:1000 --group-add $G --device /dev/snd --cap-add SYS_NICE --cap-add IPC_LOCK \
		--ulimit rtprio=95 --ulimit memlock=-1 -e HOME=/tmp -e HEADLESS_AUDIO=hw:EVO4 -e HEADLESS_CARD=/run/card.img \
		-e HEADLESS_SECONDS=$HEADLESS_SECONDS -e HEADLESS_PLAY_SECONDS=$HEADLESS_PLAY_SECONDS -v "$S":/run -w /run \
		deluge-armhf timeout -s KILL $HEADLESS_TIMEOUT /run/HeadlessTests -v > "$S/suite-HeadlessTests.txt" 2>&1 \
		&& rc=0 || rc=$?
	grep -qi busy "$S/suite-HeadlessTests.txt" && [ $try -lt 4 ] || break
	echo "HeadlessTests: EVO 4 busy, retrying in 20 s"; sleep 20
done
report HeadlessTests $rc "$S/suite-HeadlessTests.txt" 'underruns|audio routine|real-time'
exit $failed
