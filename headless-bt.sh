#!/bin/sh
# Backtraces of HeadlessTests on the UNO Q, after it has run for N seconds (default 15): for a hang. Uses the copy
# headless-run.sh left there (symbols, no debug info). Still in deluge-armhf-gdb: the board runs armhf executables
# directly, but its own gdb would have to be gdb-multiarch (about 65 MB) to attach to one. Not under the board's lock:
# take it by hand (flock ~/deluge-run/.board.lock) if another run might be using the sound card.
# Usage: ./headless-bt.sh [seconds] [CppUTest args]   Env: HEADLESS_AUDIO (default auto)
. "$(dirname "$0")/board-env.sh"
S=${1:-15}; shift
ssh $BOARD "cd ~/deluge-run && G=\$(getent group audio | cut -d: -f3) && docker run --rm --init -u 1000:1000 --group-add \$G --device /dev/snd --cap-add SYS_NICE --cap-add IPC_LOCK --cap-add SYS_PTRACE --ulimit rtprio=95 --ulimit memlock=-1 -e HOME=/tmp -e HEADLESS_AUDIO=$HEADLESS_AUDIO -e HEADLESS_CARD=/run/card.img -e HEADLESS_SECONDS=${HEADLESS_SECONDS:-10} -v ~/deluge-run:/run -w /run deluge-armhf-gdb sh -c '/run/HeadlessTests -v $* & P=\$!; sleep $S; head -2 /proc/\$P/maps; gdb -batch /run/HeadlessTests -p \$P -ex \"thread apply all bt 25\" 2>&1 | grep -E \"^#|^Thread\"; kill -9 \$P'"
