#!/bin/sh
# Cross-build the suites in suites.txt for the UNO Q, strip them and ship them with suites-board.sh.
# One devvm build (deluge/build-cross-all, cross/board-build.cmake). ninja -k 0 reports every link error.
# The copy and run wait for ~/deluge-run/.board.lock. Each suite gets one summary line and a log in
# ~/deluge-run/suites/suite-<name>.txt (suite-<name>-<try>.txt for HeadlessTests and its groups).
# Check free space on ~/deluge-run's mount. Allow 256 MiB for the shipped images, 192 MiB for one
# working copy, plus the executables, recorded values, old files and output.
# The devvm needs dosfstools and mtools (mkfs.fat, mcopy), as headless-run.sh does.
# Each try uses a fresh copy of card.img (512-byte clusters) or card32k.img (FAT16, 32 KiB clusters, as a
# real card has), where HeadlessTests runs again the groups with a test that needs such a card (noRealCard(), sampled_song.h:
# it returns early on the first and counts as passed), as pc-suites.sh's Streaming32K, Takes32K and Card32K do. The groups are in
# scripts/card32k-groups.sh, shipped as groups-streaming32k.txt, groups-takes32k.txt and groups-card32k.txt.
# The suites are listed in suites.txt, which is copied to the board with suites-board.sh.
# Usage: ./suites-run.sh
# HEADLESS_AUDIO (default auto), HEADLESS_SECONDS (10), HEADLESS_PLAY_SECONDS (60)
# HEADLESS_TIMEOUT (600 s per HeadlessTests try), HEADLESS_RETRY_DELAY (20 s after a busy card, four tries at most)
# SUITES_TIMEOUT (1800 s for all suites on the board, including retries)
# BOARD_MIN_FREE_MB (600), DELUGE_DOCKER (1 runs the suites in deluge-armhf)
set -e
cd "$(dirname "$0")"
. ./board-env.sh
. ./board-pause.sh
B=build-cross-all
# The board's suites are the lines of suites.txt (its column 4 isn't -): their ninja targets, and where each builds under $B.
TARGETS=$(echo $(awk '$1 !~ /^#/ && NF && $4 != "-" { print $2 }' suites.txt))
EXECUTABLES=$(echo $(awk '$1 !~ /^#/ && NF && $4 != "-" { print $3 }' suites.txt))
BOARD_MIN_FREE_MB=${BOARD_MIN_FREE_MB:-600}
SUITES_TIMEOUT=${SUITES_TIMEOUT:-1800}
HEADLESS_RETRY_DELAY=${HEADLESS_RETRY_DELAY:-20}
case $SUITES_TIMEOUT in 0*|*[!0-9]*) echo "SUITES_TIMEOUT must be a positive whole number of seconds"; exit 1 ;; esac
case $HEADLESS_RETRY_DELAY in *[!0-9]*) echo "HEADLESS_RETRY_DELAY must be whole seconds"; exit 1 ;; esac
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
		HEADLESS_TIMEOUT=${HEADLESS_TIMEOUT:-600} SUITES_TIMEOUT=$SUITES_TIMEOUT HEADLESS_RETRY_DELAY=$HEADLESS_RETRY_DELAY sh ./suites-board.sh'" &
board_wait
