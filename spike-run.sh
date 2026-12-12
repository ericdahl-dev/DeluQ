#!/bin/sh
# Cross-build RenderSpike (its engine host profile, turned on by DELUGE_HOST_AUDIO_ENGINE) in the devvm, copy it to
# the UNO Q, run it there.
# Usage: ./spike-run.sh [OPT] [VOICES...]   e.g. ./spike-run.sh -O2 1 8 16   (default -Og 1)
set -e
OPT=${1:--Og}; [ $# -gt 0 ] && shift; VOICES=${*:-1}
DIR=build-cross$( [ "$OPT" = "-Og" ] || echo "$OPT" | tr -d -- '-' | sed 's/^/-/' )
ssh devvm-deluge-port-spike "cd /home/skeyelab/Projects/deluge-port-spike && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -v \$PWD:/src -w /src/deluge deluge-cross sh -c 'cmake -S tests -B $DIR -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_OPT=$OPT -DDELUGE_HOST_AUDIO_ENGINE=ON > /src/build-cross.log 2>&1 && ninja -C $DIR -j12 RenderSpike >> /src/build-cross.log 2>&1' || { grep -m8 'error:\|undefined reference' build-cross.log | cut -c1-220; exit 1; }"
scp -q deluge/$DIR/unit/render_spike/RenderSpike arduino@192.168.3.74:deluge-run/RenderSpike
for v in $VOICES; do
  ssh arduino@192.168.3.74 "cd ~/deluge-run && docker run --rm -u 1000:1000 -e HOME=/tmp -e RENDER_VOICES=$v -e RENDER_WAV=/run/render_spike_${v}v.wav -v ~/deluge-run:/run deluge-armhf /run/RenderSpike 2>&1 | grep -E 'voices sounding|rendered|Failure|error' | tr '\n' ' '; echo"
done
