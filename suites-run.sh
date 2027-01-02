#!/bin/sh
# Every test executable from one configure: cross-build SurfaceTests, ParameterTests, InstrumentTests, RenderSpike and
# HeadlessTests for the UNO Q in one devvm build folder (deluge/build-cross-all, cross/board-build.cmake, with the audio engine and the main
# loop on), strip them, copy them to the board under ~/deluge-run/suites/ with the card image and the instrument tests'
# recorded values and old files, and run each suite there (suites-board.sh), one summary line per suite, each suite's output in
# suite-<name>.txt beside it. The board is shared: the copy and the run wait for its lock, ~/deluge-run/.board.lock. ninja -k 0 builds all it can and reports every link error; any error stops the script before anything is
# copied, so an executable that one build folder silently can't link shows up here.
# Nothing is copied unless the filesystem holding ~/deluge-run on the board (its own /home/arduino mount, not the nearly
# full root) has BOARD_MIN_FREE_MB free; the copy is about 83 MB. The suites write only there. They run directly on the
# board (its armhf libraries, and real-time rights from /etc/security/limits.d); DELUGE_DOCKER=1 runs them in the
# deluge-armhf container instead.
# The devvm needs dosfstools and mtools (mkfs.fat, mcopy), as headless-run.sh does.
# Two card images go: card.img, whose 512-byte clusters HeadlessTests runs on, and card32k.img (FAT16, 32 KiB clusters, as a
# real card has), where HeadlessTests runs again the groups with a test that needs such a card (noRealCard(), sampled_song.h:
# it returns early on the first and counts as passed), as pc-suites.sh's Streaming32K, Takes32K and Card32K do. The groups are in
# scripts/card32k-groups.sh, shipped as groups-streaming32k.txt, groups-takes32k.txt and groups-card32k.txt.
# The suites are listed in suites.txt, which is copied to the board with suites-board.sh.
# Usage: ./suites-run.sh   Env: HEADLESS_AUDIO (the sound card, default auto), HEADLESS_SECONDS, HEADLESS_PLAY_SECONDS, HEADLESS_TIMEOUT (each HeadlessTests run's limit, default 600 s: it took 167 s on the board on 2026-12-21, and
#   the suite has grown since; a run stopped at its limit says so, with the test it was in),
#   BOARD_MIN_FREE_MB (default 150), DELUGE_DOCKER (1: run the suites in deluge-armhf)
set -e
cd "$(dirname "$0")"
. ./board-env.sh
. ./board-pause.sh
B=build-cross-all
# The board's suites are the lines of suites.txt (its column 4 isn't -): their ninja targets, and where each builds under $B.
TARGETS=$(echo $(awk '$1 !~ /^#/ && NF && $4 != "-" { print $2 }' suites.txt))
EXECUTABLES=$(echo $(awk '$1 !~ /^#/ && NF && $4 != "-" { print $3 }' suites.txt))
BOARD_MIN_FREE_MB=${BOARD_MIN_FREE_MB:-150}
# Where InstrumentTests looks for its recorded values, compiled in: the board's copy (DELUGE_DOCKER=1 mounts it there).
RECORDED=/home/arduino/deluge-run/suites/recorded
# The same for the files old firmware saved, which its mod FX level tests load.
OLD_FILES=/home/arduino/deluge-run/suites/old_files

ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -e TZ=America/New_York -v \$PWD:/src -w /src/deluge deluge-cross sh -c 'cmake -C /src/cross/board-build.cmake -S tests -B $B -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON -DINSTRUMENT_RECORDED_DIR=$RECORDED -DINSTRUMENT_OLD_FILES_DIR=$OLD_FILES > /src/build-all.log 2>&1 && ninja -C $B -k 0 -j12 $TARGETS >> /src/build-all.log 2>&1 && mkdir -p $B/stripped && for e in $EXECUTABLES; do arm-linux-gnueabihf-strip --strip-debug -o $B/stripped/\$(basename \$e) $B/\$e || exit 1; done' || { grep -E 'error:|undefined reference|multiple definition|FAILED:' build-all.log | cut -c1-260 | head -24; exit 1; }
cd deluge && rm -f $B/card.img && mkfs.fat -C -F 32 -n DELUGE $B/card.img 65536 > /dev/null && mcopy -s -i $B/card.img tests/unit/headless/card/* :: && rm -f $B/card32k.img && mkfs.fat -C -F 16 -s 64 -n DELUGE $B/card32k.img 196608 > /dev/null && mcopy -s -i $B/card32k.img tests/unit/headless/card/* ::"
mkdir -p deluge/$B && sh scripts/card32k-groups.sh streaming > deluge/$B/groups-streaming32k.txt
sh scripts/card32k-groups.sh takes > deluge/$B/groups-takes32k.txt
sh scripts/card32k-groups.sh rest > deluge/$B/groups-card32k.txt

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
# The board is shared: the copy and the run take its lock, ~/deluge-run/.board.lock, waiting for whoever has it. One
# ssh carries everything, as a tar, and runs suites-board.sh there. deluq-engine.service, if active, steps aside until
# this ends (board-pause.sh).
board_pause
tar -czf - -C "$PWD/deluge/$B/stripped" $TARGETS -C "$PWD/deluge/$B" card.img card32k.img groups-streaming32k.txt groups-takes32k.txt groups-card32k.txt -C "$PWD/deluge/tests/unit/instruments" \
	recorded old_files -C "$PWD" suites-board.sh suites.txt |
	ssh $BOARD "flock -n ~/deluge-run/.board.lock true || echo \"waiting for the board's lock (~/deluge-run/.board.lock)\" >&2; ${BOARD_RUN_GUARD}board_run_guard flock ~/deluge-run/.board.lock sh -c 'cd ~/deluge-run/suites && tar -xzmf - && RECORDED=$RECORDED OLD_FILES=$OLD_FILES DELUGE_DOCKER=${DELUGE_DOCKER:-0} \
		HEADLESS_AUDIO=$HEADLESS_AUDIO HEADLESS_SECONDS=${HEADLESS_SECONDS:-10} HEADLESS_PLAY_SECONDS=${HEADLESS_PLAY_SECONDS:-60} \
		HEADLESS_TIMEOUT=${HEADLESS_TIMEOUT:-600} sh ./suites-board.sh'"
