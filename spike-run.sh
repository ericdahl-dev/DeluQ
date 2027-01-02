#!/bin/sh
# Cross-build RenderSpike (its engine host profile, turned on by DELUGE_HOST_AUDIO_ENGINE) in the devvm, copy it to
# the UNO Q, run it there: directly (the board has the armhf libraries), under the board's lock
# (~/deluge-run/.board.lock: the board is shared); DELUGE_DOCKER=1 runs it in deluge-armhf instead.
# Usage: ./spike-run.sh [OPT] [VOICES...]   e.g. ./spike-run.sh -O2 1 8 16   (default -Og 1)   Env: DELUGE_DOCKER
set -e
. "$(dirname "$0")/board-env.sh"
. "$(dirname "$0")/board-pause.sh"
OPT=${1:--Og}; [ $# -gt 0 ] && shift; VOICES=${*:-1}
DIR=build-cross$( [ "$OPT" = "-Og" ] || echo "$OPT" | tr -d -- '-' | sed 's/^/-/' )
ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -v \$PWD:/src -w /src/deluge deluge-cross sh -c 'cmake -S tests -B $DIR -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cross/armhf.cmake -DDELUGE_HOST_OPT=$OPT -DDELUGE_HOST_AUDIO_ENGINE=ON > /src/build-cross.log 2>&1 && ninja -C $DIR -j12 RenderSpike >> /src/build-cross.log 2>&1' || { grep -m8 'error:\|undefined reference' build-cross.log | cut -c1-220; exit 1; }"
# deluq-engine.service, if active, steps aside until this ends (board-pause.sh).
board_pause
scp -q deluge/$DIR/unit/render_spike/RenderSpike $BOARD:deluge-run/RenderSpike
for v in $VOICES; do
  if [ "${DELUGE_DOCKER:-0}" = 1 ]; then
    RUN="docker run --rm -u 1000:1000 -e HOME=/tmp -e RENDER_VOICES=$v -e RENDER_WAV=/run/render_spike_${v}v.wav -v ~/deluge-run:/run deluge-armhf /run/RenderSpike"
  else
    RUN="env HOME=/tmp RENDER_VOICES=$v RENDER_WAV=\$HOME/deluge-run/render_spike_${v}v.wav ./RenderSpike"
  fi
  ssh $BOARD "${BOARD_RUN_GUARD}cd ~/deluge-run && board_run_guard flock ~/deluge-run/.board.lock $RUN 2>&1 | grep -E 'voices sounding|rendered|Failure|error' | tr '\n' ' '; echo" &
  board_wait
done
