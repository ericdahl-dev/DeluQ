#!/bin/sh
# Every test executable from one configure: cross-build SurfaceTests, ParameterTests, InstrumentTests, RenderSpike and
# HeadlessTests for the UNO Q in one devvm build folder (deluge/build-cross-all, -O2, with the audio engine and the main
# loop on), strip them, copy them to the board under ~/deluge-run/suites/ with the card image and the instrument tests'
# recorded values, and run each suite there, one summary line per suite. A link error in any one stops the build, so
# an executable that one build folder silently can't link shows up here.
# The devvm needs dosfstools and mtools (mkfs.fat, mcopy), as headless-run.sh does.
# Usage: ./suites-run.sh   Env: HEADLESS_SECONDS, HEADLESS_PLAY_SECONDS, HEADLESS_TIMEOUT (as headless-run.sh)
set -e
cd "$(dirname "$0")"
B=build-cross-all
TARGETS="SurfaceTests ParameterTests InstrumentTests RenderSpike HeadlessTests"
BOARD=arduino@192.168.3.74
# RECORDED_DIR is compiled into InstrumentTests as the folder's path in the build container; the board's copy is
# mounted at that same path.
RECORDED=/src/deluge/tests/unit/instruments/recorded

ssh devvm-deluge-port-spike "cd /home/skeyelab/Projects/deluge-port-spike && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -e TZ=America/New_York -v \$PWD:/src -w /src/deluge deluge-cross sh -c 'cmake -S tests -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_OPT=-O2 -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON > /src/build-all.log 2>&1 && ninja -C $B -k 0 -j12 $TARGETS >> /src/build-all.log 2>&1 && mkdir -p $B/stripped && for t in $TARGETS; do arm-linux-gnueabihf-strip --strip-debug -o $B/stripped/\$t \$(find $B/unit -type f -name \$t) || exit 1; done' || { grep -E 'error:|undefined reference|multiple definition|FAILED:' build-all.log | cut -c1-260 | head -24; exit 1; }
cd deluge && rm -f $B/card.img && mkfs.fat -C -F 32 -n DELUGE $B/card.img 65536 > /dev/null && mcopy -s -i $B/card.img tests/unit/headless/card/* ::"

ssh $BOARD "mkdir -p ~/deluge-run/suites/recorded"
for t in $TARGETS; do scp -q deluge/$B/stripped/$t $BOARD:deluge-run/suites/$t; done
scp -q -C deluge/$B/card.img $BOARD:deluge-run/suites/card.img
scp -q deluge/tests/unit/instruments/recorded/* $BOARD:deluge-run/suites/recorded/

ssh $BOARD "RECORDED=$RECORDED HEADLESS_SECONDS=${HEADLESS_SECONDS:-10} HEADLESS_PLAY_SECONDS=${HEADLESS_PLAY_SECONDS:-60} HEADLESS_TIMEOUT=${HEADLESS_TIMEOUT:-150} sh -s" <<'BOARD'
cd ~/deluge-run/suites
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
	docker run --rm -u 1000:1000 --ulimit core=0 -e HOME=/tmp -v "$S":/run -w /run "$@" deluge-armhf timeout -s KILL 600 /run/$t > /tmp/suite-$t.txt 2>&1
}
for t in SurfaceTests ParameterTests; do
	pure $t && rc=0 || rc=$?
	report $t $rc /tmp/suite-$t.txt
done
pure InstrumentTests -v "$S/recorded:$RECORDED:ro" && rc=0 || rc=$?
report InstrumentTests $rc /tmp/suite-InstrumentTests.txt
# As spike-run.sh runs it: one voice, offline, into a WAV.
pure RenderSpike -e RENDER_VOICES=1 -e RENDER_WAV=/run/render_spike_1v.wav && rc=0 || rc=$?
report RenderSpike $rc /tmp/suite-RenderSpike.txt 'voices sounding|rendered'
# As headless-run.sh runs it: real-time, through the EVO 4, which may be busy for a while after another run.
for try in 1 2 3 4; do
	docker run --rm --init --ulimit core=0 -u 1000:1000 --group-add $G --device /dev/snd --cap-add SYS_NICE --cap-add IPC_LOCK \
		--ulimit rtprio=95 --ulimit memlock=-1 -e HOME=/tmp -e HEADLESS_AUDIO=hw:EVO4 -e HEADLESS_CARD=/run/card.img \
		-e HEADLESS_SECONDS=$HEADLESS_SECONDS -e HEADLESS_PLAY_SECONDS=$HEADLESS_PLAY_SECONDS -v "$S":/run -w /run \
		deluge-armhf timeout -s KILL $HEADLESS_TIMEOUT /run/HeadlessTests -v > /tmp/suite-HeadlessTests.txt 2>&1 \
		&& rc=0 || rc=$?
	grep -qi busy /tmp/suite-HeadlessTests.txt && [ $try -lt 4 ] || break
	echo "HeadlessTests: EVO 4 busy, retrying in 20 s"; sleep 20
done
report HeadlessTests $rc /tmp/suite-HeadlessTests.txt 'underruns|audio routine'
exit $failed
BOARD
