#!/bin/sh
# Cross-build HeadlessTests (the firmware's start-up and scheduler, headless, -O2) in the devvm, copy it (stripped) to
# the UNO Q with the card image (the folder deluge/tests/unit/headless/card made into a FAT32 disk image), and run it
# there through the EVO 4, under the board's lock (~/deluge-run/.board.lock: the board is shared). The devvm needs
# dosfstools and mtools (mkfs.fat, mcopy).
# Usage: ./headless-run.sh [CppUTest args, e.g. -sg HeadlessBoot]   Env: HEADLESS_SECONDS, HEADLESS_PLAY_SECONDS, HEADLESS_TIMEOUT, HOST_AUDIO_TAP (e.g. /run/tap.raw)
set -e
cd "$(dirname "$0")"
ssh devvm-deluge-port-spike 'cd /home/skeyelab/Projects/deluge-port-spike && docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -v $PWD:/src -w /src/deluge deluge-cross sh -c "cmake -S tests -B build-cross-main -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_OPT=-O2 -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON > /src/build-main.log 2>&1 && ninja -C build-cross-main -j12 HeadlessTests >> /src/build-main.log 2>&1 && arm-linux-gnueabihf-strip --strip-debug -o build-cross-main/HeadlessTests.stripped build-cross-main/unit/headless/HeadlessTests" || { grep -m12 "error:\|undefined reference\|multiple definition" build-main.log | cut -c1-260; exit 1; }
cd deluge && rm -f build-cross-main/card.img && mkfs.fat -C -F 32 -n DELUGE build-cross-main/card.img 65536 > /dev/null && mcopy -s -i build-cross-main/card.img tests/unit/headless/card/* ::'
# The board is shared: the copy and the run take its lock, ~/deluge-run/.board.lock, waiting for whoever has
# it. One ssh carries HeadlessTests and the card image as a tar. The run's output goes to ~/deluge-run/headless-out.txt
# (removed after) so the script exits with HeadlessTests' status, not tail's: a failing or killed run exits nonzero.
tar -czf - -C deluge/build-cross-main --transform 's,^HeadlessTests\.stripped$,HeadlessTests,' HeadlessTests.stripped card.img |
ssh arduino@192.168.3.74 "flock -n ~/deluge-run/.board.lock true || echo \"waiting for the board's lock (~/deluge-run/.board.lock)\" >&2; flock ~/deluge-run/.board.lock sh -c 'cd ~/deluge-run && tar -xzmf - &&
	G=\$(getent group audio | cut -d: -f3) && docker run --rm --init -u 1000:1000 --group-add \$G --device /dev/snd \
		--cap-add SYS_NICE --cap-add IPC_LOCK --ulimit rtprio=95 --ulimit memlock=-1 -e HOME=/tmp -e HEADLESS_AUDIO=hw:EVO4 \
		-e HEADLESS_CARD=/run/card.img -e HEADLESS_SECONDS=${HEADLESS_SECONDS:-10} \
		-e HEADLESS_PLAY_SECONDS=${HEADLESS_PLAY_SECONDS:-60} -e HOST_AUDIO_TAP=${HOST_AUDIO_TAP:-} -v ~/deluge-run:/run \
		-w /run deluge-armhf timeout -s KILL ${HEADLESS_TIMEOUT:-150} /run/HeadlessTests -v $* > ~/deluge-run/headless-out.txt 2>&1
	rc=\$?; grep -vE \"^\\\$\" ~/deluge-run/headless-out.txt | tail -40; rm -f ~/deluge-run/headless-out.txt; exit \$rc'"
