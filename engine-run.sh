#!/bin/sh
# Cross-build RenderSpike with the firmware's real audio engine (cross/board-build.cmake), copy it to the UNO Q, play through the sound card.
# It runs directly on the board (its armhf libraries, real-time rights from /etc/security/limits.d), under the board's
# lock (~/deluge-run/.board.lock: the board is shared), its tap in ~/deluge-run/tap.raw; DELUGE_DOCKER=1 runs it in
# deluge-armhf instead.
# Usage: ./engine-run.sh [seconds]   Env: DELUGE_DOCKER, HEADLESS_AUDIO (the sound card, default hw:EVO4)
set -e
cd "$(dirname "$0")"
. ./board-pause.sh
ssh devvm-deluge-port-spike 'cd '"$PWD"' && docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -v $PWD:/src -w /src/deluge deluge-cross sh -c "cmake -C /src/cross/board-build.cmake -S tests -B build-cross-engine -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_AUDIO_ENGINE=ON > /src/build-engine.log 2>&1 && ninja -C build-cross-engine -j12 RenderSpike >> /src/build-engine.log 2>&1" || { grep -m8 "error:\|undefined reference\|multiple definition" build-engine.log | cut -c1-220; exit 1; }'
# deluq-engine.service, if active, steps aside until this ends (board-pause.sh).
board_pause
scp -q deluge/build-cross-engine/unit/render_spike/RenderSpike arduino@192.168.3.74:deluge-run/RenderSpikeEngine
if [ "${DELUGE_DOCKER:-0}" = 1 ]; then
	RUN="G=\$(getent group audio | cut -d: -f3) && docker run --rm -u 1000:1000 --group-add \$G --device /dev/snd --cap-add SYS_NICE --cap-add IPC_LOCK --ulimit rtprio=95 --ulimit memlock=-1 -e HOME=/tmp -e RENDER_ENGINE=${HEADLESS_AUDIO:-hw:EVO4} -e RENDER_SECONDS=${1:-8} -e HOST_AUDIO_TAP=/run/tap.raw -v ~/deluge-run:/run deluge-armhf /run/RenderSpikeEngine"
else
	RUN="env HOME=/tmp RENDER_ENGINE=${HEADLESS_AUDIO:-hw:EVO4} RENDER_SECONDS=${1:-8} HOST_AUDIO_TAP=\$HOME/deluge-run/tap.raw ./RenderSpikeEngine"
fi
ssh arduino@192.168.3.74 "${BOARD_RUN_GUARD}cd ~/deluge-run && board_run_guard flock ~/deluge-run/.board.lock timeout 90 sh -c '$RUN -v -sn LiveEngine' 2>&1 | grep -vE '^\$' | tail -8"
