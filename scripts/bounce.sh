#!/bin/sh
# bounce.sh: renders a song on the card to a WAV file, faster than real time, with an engine of its own (deluq-bounce,
# deluge/tests/unit/bounce), beside the live engine (Dex liw2iywv). Run it on the board (or any Linux host with
# deluq-bounce built for it). docs/manual.md, "Bounce".
#   bounce.sh [--tail <seconds>] [--card <card.img>] <song> [<out.wav>] [<bars>]
#   bounce.sh --tracks | --clips [--all-audio] [--tail <seconds>] [--card <card.img>] <song> [<folder>] [<bars>]
# --tracks: a folder with a WAV for each track that sounds, a kit's drums each by itself, the reverb's and HAZE's, in place of the mix. A bare name goes in
#   $DELUQ_SHARE/EXPORTS; left out, EXPORTS/<song>-YYYYMMDD-HHMMSS. It must not be there yet, and shows once it is whole. A
#   song without an arrangement lasts until the loops of the clips that are on meet, 64 bars at most. With no --tail, the
#   files go on until all has died away, 60 seconds at most.
# --clips: the same folder, with every clip of the song view as a loop as well, in Clips, a list of them (CLIPS.TXT, CLIPS.JSON),
#   and a set for Ableton Live 12.4 (<song>.als), with REPORT.TXT, which says what is in it. A track that the DeluQ plugin plays as DeluQ
#   does is notes there, with the plugin on it; the others are those loops. --all-audio, with it: all are, so the set needs no plugin.
# <song>: a song file on this host (e.g. ~/deluq-share/SONGS/MYSONG.XML: copied into the bounce's snapshot of the
#   card, so the samples it uses must be on the card), else a song on the card: SONGS/NAME.XML, or NAME or NAME.XML
#   (in SONGS).
# <out.wav>: where the WAV goes (44.1 kHz, stereo, 24-bit). A bare file name goes in $DELUQ_SHARE/RECORDINGS; left out,
#   RECORDINGS/<song>-bounce-YYYYMMDD-HHMMSS.WAV (.WAV, as the live takes). The folder is made if it isn't there.
# <bars>: how many bars (a number above 0, at most 10000); left out, the arrangement's end if the song has an arrangement, else its
#   longest clip's loop. --tail: seconds more after the end with the song stopped, for reverb and delay to ring out
#   (at most 600).
# The live engine plays on: the bounce reads the card image only to copy it (deluq-bounce works on that copy, in
# $BOUNCE_TEMP), takes no lock, opens no sound card, Push 2, MIDI port or HDMI shared memory, and runs as an ordinary
# thread at the lowest priority (nice 19, idle I/O, no real-time rights: ulimit -r 0) on $BOUNCE_CPUS only.
# Env: DELUQ_CARD (default ~/deluq-kiosk/card.img, the engine service's), DELUQ_SHARE (default ~/deluq-share),
#   BOUNCE_BIN (default: deluq-bounce beside this script, else ~/deluq-kiosk/deluq-bounce), BOUNCE_CPUS (default 0:
#   the live engine's threads aren't pinned, and its real-time ones take any core from an ordinary thread anyway),
#   BOUNCE_TEMP (default /tmp, a RAM disk on the board).
# Exit status: 0 bounced (deluq-bounce's line says how long and how loud); 1 it failed (no WAV left); 2 bad arguments.
usage() {
	echo "bounce.sh: $1" >&2
	echo "usage: bounce.sh [--tracks | --clips [--all-audio]] [--tail <seconds>] [--card <card.img>] <song> [<out.wav, or folder>] [<bars>]" >&2
	exit 2
}
# number <text>: whether it's a plain decimal number (digits, at most one point).
number() { printf '%s' "$1" | grep -Eq '^([0-9]+\.?[0-9]*|\.[0-9]+)$'; }
# atMost <number> <limit>: whether it's no more than the limit (deluq-bounce's own limits, bounce.h).
atMost() { awk -v n="$1" -v m="$2" 'BEGIN { exit !(n + 0 <= m + 0) }'; }

card=${DELUQ_CARD:-$HOME/deluq-kiosk/card.img}
share=${DELUQ_SHARE:-$HOME/deluq-share}
tail=''
kind=--out
clips=''
allAudio=''
while [ $# -gt 0 ]; do
	case $1 in
	--tail) [ $# -ge 2 ] && number "$2" && atMost "$2" 600 || usage "--tail takes seconds, at most 600"; tail=$2; shift 2 ;;
	--tracks) kind=--tracks; shift ;;
	--clips) kind=--tracks; clips=1; shift ;;
	--all-audio) allAudio=1; shift ;;
	--card) [ $# -ge 2 ] || usage "--card takes a card image"; card=$2; shift 2 ;;
	--) shift; break ;;
	-*) usage "unknown option $1" ;;
	*) break ;;
	esac
done
[ -z "$allAudio" ] || [ -n "$clips" ] || usage "--all-audio goes with --clips"
[ $# -ge 1 ] && [ $# -le 3 ] || usage "a song, then optionally the WAV and the bars"
song=$1; out=${2:-}; bars=${3:-0}
if [ $# = 3 ]; then
	number "$bars" && [ "$(printf '%s' "$bars" | tr -d '0.')" != "" ] && atMost "$bars" 10000 ||
		usage "bars must be a number above 0, at most 10000: $bars"
fi
[ -r "$card" ] || { echo "bounce.sh: no card image at $card (DELUQ_CARD, --card)" >&2; exit 1; }

# The song: a file here, or a path on the card.
if [ -f "$song" ]; then
	songArgs="--song-file"; songValue=$(cd "$(dirname "$song")" && pwd)/$(basename "$song")
else
	songArgs="--song"
	case $song in
	*/*) songValue=${song#/} ;;
	*) songValue=SONGS/$song ;;
	esac
	case $songValue in *.[Xx][Mm][Ll]) ;; *) songValue=$songValue.XML ;; esac
fi

name=$(basename "$songValue"); name=${name%.*}
stamp=$(date +%Y%m%d-%H%M%S)
if [ $kind = --tracks ]; then folder=$share/EXPORTS; default=$name-$stamp
else folder=$share/RECORDINGS; default=$name-bounce-$stamp.WAV; tail=${tail:-0}; fi
case $out in
'') out=$folder/$default ;;
*/*) ;;
*) out=$folder/$out ;;
esac
mkdir -p "$(dirname "$out")" || exit 1

bin=${BOUNCE_BIN:-}
if [ -z "$bin" ]; then
	bin=$(dirname "$0")/deluq-bounce
	[ -x "$bin" ] || bin=$HOME/deluq-kiosk/deluq-bounce
fi
[ -x "$bin" ] || { echo "bounce.sh: no deluq-bounce at $bin (BOUNCE_BIN)" >&2; exit 1; }

# Lowest priority, no real-time rights, off the cores asked for.
ulimit -r 0 2> /dev/null || true
set -- nice -n 19 "$bin" --card "$card" "$songArgs" "$songValue" "$kind" "$out" --bars "$bars" \
	--temp "${BOUNCE_TEMP:-/tmp}"
[ -z "$tail" ] || set -- "$@" --tail "$tail"
[ -z "$clips" ] || set -- "$@" --clips
[ -z "$allAudio" ] || set -- "$@" --all-audio
command -v ionice > /dev/null && set -- ionice -c 3 "$@"
command -v taskset > /dev/null && set -- taskset -c "${BOUNCE_CPUS:-0}" "$@"
exec "$@"
