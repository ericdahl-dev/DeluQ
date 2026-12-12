#!/bin/sh
# Every test executable from one configure: cross-build SurfaceTests, ParameterTests, InstrumentTests, RenderSpike and
# HeadlessTests for the UNO Q in one devvm build folder (deluge/build-cross-all, -O2, with the audio engine and the main
# loop on), strip them, copy them to the board under ~/deluge-run/suites/ with the card image and the instrument tests'
# recorded values, and run each suite there, one summary line per suite, each suite's output in suite-<name>.txt
# beside it. ninja -k 0 builds all it can and reports every link error; any error stops the script before anything is
# copied, so an executable that one build folder silently can't link shows up here.
# Nothing is copied unless the filesystem holding ~/deluge-run on the board (its own /home/arduino mount, not the nearly
# full root) has BOARD_MIN_FREE_MB free; the copy is about 83 MB. The suites write only there: root takes just the
# containers' small writable layers.
# The devvm needs dosfstools and mtools (mkfs.fat, mcopy), as headless-run.sh does.
# Usage: ./suites-run.sh   Env: HEADLESS_SECONDS, HEADLESS_PLAY_SECONDS, HEADLESS_TIMEOUT (as headless-run.sh),
#   BOARD_MIN_FREE_MB (default 150)
set -e
cd "$(dirname "$0")"
B=build-cross-all
TARGETS="SurfaceTests ParameterTests InstrumentTests RenderSpike HeadlessTests"
# Where each executable builds, under $B.
EXECUTABLES="unit/surface/SurfaceTests unit/parameters/ParameterTests unit/instruments/InstrumentTests \
unit/render_spike/RenderSpike unit/headless/HeadlessTests"
BOARD_MIN_FREE_MB=${BOARD_MIN_FREE_MB:-150}
BOARD=arduino@192.168.3.74
# RECORDED_DIR is compiled into InstrumentTests as the folder's path in the build container; the board's copy is
# mounted at that same path.
RECORDED=/src/deluge/tests/unit/instruments/recorded

ssh devvm-deluge-port-spike "cd /home/skeyelab/Projects/deluge-port-spike && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -e TZ=America/New_York -v \$PWD:/src -w /src/deluge deluge-cross sh -c 'cmake -S tests -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_OPT=-O2 -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON > /src/build-all.log 2>&1 && ninja -C $B -k 0 -j12 $TARGETS >> /src/build-all.log 2>&1 && mkdir -p $B/stripped && for e in $EXECUTABLES; do arm-linux-gnueabihf-strip --strip-debug -o $B/stripped/\$(basename \$e) $B/\$e || exit 1; done' || { grep -E 'error:|undefined reference|multiple definition|FAILED:' build-all.log | cut -c1-260 | head -24; exit 1; }
cd deluge && rm -f $B/card.img && mkfs.fat -C -F 32 -n DELUGE $B/card.img 65536 > /dev/null && mcopy -s -i $B/card.img tests/unit/headless/card/* ::"

# The free space where the suites go, in MB; anything but a number (no answer, a bad threshold) copies nothing.
free=$(ssh $BOARD "mkdir -p ~/deluge-run/suites/recorded && df -Pm ~/deluge-run/suites | awk 'NR == 2 { print \$4 }'") ||
	{ echo "Couldn't read the free space in ~/deluge-run on the board: nothing copied."; exit 1; }
for n in "$free" "$BOARD_MIN_FREE_MB"; do
	case "$n" in ''|*[!0-9]*)
		echo "Free space '$free' MB or BOARD_MIN_FREE_MB '$BOARD_MIN_FREE_MB' isn't a number: nothing copied."; exit 1 ;;
	esac
done
if [ "$free" -lt "$BOARD_MIN_FREE_MB" ]; then
	echo "The board's ~/deluge-run has $free MB free, under $BOARD_MIN_FREE_MB MB: nothing copied."; exit 1
fi
for t in $TARGETS; do scp -q deluge/$B/stripped/$t $BOARD:deluge-run/suites/$t; done
scp -q -C deluge/$B/card.img $BOARD:deluge-run/suites/card.img
scp -q deluge/tests/unit/instruments/recorded/* $BOARD:deluge-run/suites/recorded/

ssh $BOARD "RECORDED=$RECORDED HEADLESS_SECONDS=${HEADLESS_SECONDS:-10} HEADLESS_PLAY_SECONDS=${HEADLESS_PLAY_SECONDS:-60} HEADLESS_TIMEOUT=${HEADLESS_TIMEOUT:-150} sh -s" <<'BOARD'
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
report HeadlessTests $rc "$S/suite-HeadlessTests.txt" 'underruns|audio routine'
exit $failed
BOARD
