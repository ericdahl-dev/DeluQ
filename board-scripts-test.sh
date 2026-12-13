#!/bin/sh
# Checks what headless-run.sh, engine-run.sh and spike-run.sh send to the board, without the devvm or the board: a
# stand-in ssh on PATH logs each command for the board (and does nothing for the devvm), stand-in scp and tar do
# nothing. By default each must run its executable directly under the board's lock, no docker; with DELUGE_DOCKER=1,
# in deluge-armhf as before.
# Run on the devvm: ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -v \$PWD:/src -w /src deluge-host sh board-scripts-test.sh"
cd "$(dirname "$0")" || exit 1
failed=0
T=$(mktemp -d)
mkdir -p "$T/bin"
cat > "$T/bin/ssh" <<EOF
#!/bin/sh
cat > /dev/null
case "\$1" in arduino@*) shift; echo "\$*" >> "$T/board.log" ;; esac
exit 0
EOF
printf '#!/bin/sh\nexit 0\n' > "$T/bin/scp"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/tar"
chmod +x "$T/bin/ssh" "$T/bin/scp" "$T/bin/tar"

# expect <case> <script and args> <docker: 0|1> <patterns the board's commands must hold...>
expect() {
	c=$1; cmd=$2; d=$3; shift 3
	rm -f "$T/board.log"
	PATH=$T/bin:$PATH DELUGE_DOCKER=$d HOST_AUDIO_TAP= sh $cmd > "$T/out.txt" 2>&1
	bad=""
	[ -s "$T/board.log" ] || bad="nothing sent to the board ($(tail -2 "$T/out.txt" | tr '\n' ' '))"
	if [ $d = 0 ]; then grep -q docker "$T/board.log" 2>/dev/null && bad="$bad; runs docker"
	else grep -q 'docker run .*deluge-armhf' "$T/board.log" 2>/dev/null || bad="$bad; no docker run of deluge-armhf"; fi
	# The run itself, not the 'flock -n ... true' probe that says it's waiting.
	grep -qE 'flock ~/deluge-run/.board.lock (sh|timeout|env|docker)' "$T/board.log" 2>/dev/null || bad="$bad; doesn't run under the board's lock"
	# The patterns may span the command's lines: match them against it as one line.
	tr '\n' ' ' < "$T/board.log" > "$T/board1.log" 2>/dev/null
	for p in "$@"; do grep -qE -- "$p" "$T/board1.log" 2>/dev/null || bad="$bad; no '$p'"; done
	if [ -z "$bad" ]; then echo "PASS $c"; else echo "FAIL $c: ${bad#; }"; failed=1; fi
}

expect headless-native "headless-run.sh -sg HeadlessBoot" 0 \
	'HEADLESS_CARD=\$HOME/deluge-run/card.img' 'HEADLESS_AUDIO=hw:EVO4 HEADLESS_SECONDS=10 HEADLESS_PLAY_SECONDS=60' \
	'timeout -s KILL 150 \./HeadlessTests -v -sg HeadlessBoot' 'tar -xzmf - &&.*ulimit -c 0 && .*\} &&[[:space:]]+env HOME=/tmp' \
	'\[ "\$r" = unlimited \] \|\| \[ "\$r" -ge 80 \] \|\| \{ echo "no rtprio: limits.d not applied"'
expect headless-docker "headless-run.sh -sg HeadlessBoot" 1 '--ulimit rtprio=95 --ulimit memlock=-1' \
	'deluge-armhf timeout -s KILL 150 /run/HeadlessTests -v -sg HeadlessBoot'
expect engine-native "engine-run.sh 5" 0 \
	'RENDER_ENGINE=hw:EVO4 RENDER_SECONDS=5 HOST_AUDIO_TAP=\$HOME/deluge-run/tap.raw' '\./RenderSpikeEngine -v -sn LiveEngine'
expect engine-docker "engine-run.sh 5" 1 'deluge-armhf /run/RenderSpikeEngine -v -sn LiveEngine'
expect spike-native "spike-run.sh -O2 1" 0 'RENDER_VOICES=1 RENDER_WAV=\$HOME/deluge-run/render_spike_1v.wav' '\./RenderSpike'
expect spike-docker "spike-run.sh -O2 1" 1 'deluge-armhf /run/RenderSpike'

# The headless session publishes to the HDMI kiosk by default (Eric, 2026-12-13); HEADLESS_HDMI_MIRROR=0 turns it off.
expect headless-mirror-on-by-default "headless-run.sh -sg HeadlessPlayback" 0 'HEADLESS_HDMI_MIRROR=1 '
export HEADLESS_HDMI_MIRROR=0
expect headless-mirror-off "headless-run.sh -sg HeadlessPlayback" 0 'HEADLESS_HDMI_MIRROR=0 '
unset HEADLESS_HDMI_MIRROR

# hdmi-kiosk.sh desktop and kiosk-only (1eik2uul): one command each, on the board, applied at once (lightdm restarts).
# kiosk-only copies the engine (HeadlessTests and the card image) with the kiosk.
# board_says <case> <script and args> <patterns...>
board_says() {
	c=$1; cmd=$2; shift 2
	rm -f "$T/board.log"
	PATH=$T/bin:$PATH sh $cmd > "$T/out.txt" 2>&1
	{ tr '\n' ' ' < "$T/board.log" > "$T/board1.log"; } 2> /dev/null
	bad=""
	for p in "$@"; do grep -qE -- "$p" "$T/board1.log" 2>/dev/null || bad="$bad; no '$p'"; done
	if [ -z "$bad" ]; then echo "PASS $c"; else echo "FAIL $c: ${bad#; }"; failed=1; fi
}
board_says kiosk-desktop "hdmi-kiosk.sh desktop" 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh desktop now'
board_says kiosk-only "hdmi-kiosk.sh kiosk-only" 'mv -f [^;]*HeadlessTests[^;]*card\.img' 'sh ~/deluq-kiosk/hdmi-kiosk-board.sh kiosk-only now'
rm -rf "$T"
exit $failed
