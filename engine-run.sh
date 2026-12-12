#!/bin/sh
# Cross-build RenderSpike with the firmware's real audio engine (-O2), copy it to the UNO Q, play through the EVO 4.
# Usage: ./engine-run.sh [seconds]
set -e
cd "$(dirname "$0")"
ssh devvm-deluge-port-spike 'cd /home/skeyelab/Projects/deluge-port-spike && docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -v $PWD:/src -w /src/deluge deluge-cross sh -c "cmake -S tests -B build-cross-engine -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_OPT=-O2 -DDELUGE_HOST_AUDIO_ENGINE=ON > /src/build-engine.log 2>&1 && ninja -C build-cross-engine -j12 RenderSpike >> /src/build-engine.log 2>&1" || { grep -m8 "error:\|undefined reference\|multiple definition" build-engine.log | cut -c1-220; exit 1; }'
scp -q deluge/build-cross-engine/unit/render_spike/RenderSpike arduino@192.168.3.74:deluge-run/RenderSpikeEngine
ssh arduino@192.168.3.74 "cd ~/deluge-run && G=\$(getent group audio | cut -d: -f3) && timeout 90 docker run --rm -u 1000:1000 --group-add \$G --device /dev/snd --cap-add SYS_NICE --cap-add IPC_LOCK --ulimit rtprio=95 --ulimit memlock=-1 -e HOME=/tmp -e RENDER_ENGINE=hw:EVO4 -e RENDER_SECONDS=${1:-8} -e HOST_AUDIO_TAP=/run/tap.raw -v ~/deluge-run:/run deluge-armhf /run/RenderSpikeEngine -v -sn LiveEngine 2>&1 | grep -vE '^\$' | tail -8"
