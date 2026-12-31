#!/bin/sh
# Checks bounce.sh without an engine: a stand-in deluq-bounce (BOUNCE_BIN) logs its arguments, its nice value, its
# real-time limit and its CPUs, tries to write to the card image it was given, and writes a stand-in WAV to --out (or
# fails, with $T/fail). Checks the arguments it takes and refuses, where the WAV goes, the priority it runs at, and that
# the card image is left as it was, even read-only. Needs only sh (and taskset, ionice if there).
# Usage: scripts/bounce-test.sh
cd "$(dirname "$0")" || exit 1
BOUNCE=$PWD/bounce.sh
failed=0
T=$(mktemp -d)
trap 'chmod -R u+w "$T"; rm -rf "$T"' EXIT
mkdir -p "$T/run" "$T/share"
cat > "$T/deluq-bounce" << EOF
#!/bin/sh
echo "\$*" > "$T/args"
nice > "$T/nice"
ulimit -r > "$T/rtprio"
grep Cpus_allowed_list /proc/self/status | awk '{print \$2}' > "$T/cpus"
while [ \$# -gt 0 ]; do
	case \$1 in
	--card) echo scribble >> "\$2" 2> /dev/null ;;
	--out) out=\$2 ;;
	--tracks) out=; mkdir "\$2" ;;
	--clips | --all-audio) shift; continue ;;
	esac
	shift 2
done
[ -e "$T/fail" ] && { echo "deluq-bounce: SONGS/X.XML isn't on the card" >&2; exit 1; }
[ -z "\$out" ] || echo RIFF > "\$out"
echo "bounced: 105840 frames"
EOF
chmod +x "$T/deluq-bounce"
printf 'card bytes\n' > "$T/card.img"
chmod 0444 "$T/card.img"
printf '<song/>\n' > "$T/run/MINE.XML"

ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; failed=1; }
# b <args...>: bounce.sh with the stand-in, in $T/run; its status in $rc, what it said in $T/said.
b() {
	rm -f "$T/args"
	(cd "$T/run" && DELUQ_CARD="$T/card.img" DELUQ_SHARE="$T/share" BOUNCE_BIN="$T/deluq-bounce" BOUNCE_CPUS=0 \
		sh "$BOUNCE" "$@" > "$T/said" 2>&1)
	rc=$?
}
has() { grep -q -- "$1" "$T/args" 2> /dev/null; }

# A song on the card, by name: SONGS/<NAME>.XML; the WAV in RECORDINGS, named for it and the time.
b HEADLESS
[ $rc = 0 ] && has '--song SONGS/HEADLESS.XML' && ok "a name is the card's SONGS/<name>.XML" || bad "name: $rc $(cat "$T/args" "$T/said")"
set -- "$T"/share/RECORDINGS/HEADLESS-bounce-*.WAV
[ -e "$1" ] && basename "$1" | grep -Eq '^HEADLESS-bounce-[0-9]{8}-[0-9]{6}\.WAV$' && has "--out $1" &&
	ok "the WAV left out: RECORDINGS/<song>-bounce-YYYYMMDD-HHMMSS.WAV" || bad "default WAV: $(ls "$T/share/RECORDINGS")"
has '--bars 0' && has '--tail 0' && ok "no bars, no tail: the song's own length" || bad "defaults: $(cat "$T/args")"
grep -q bounced "$T/said" && ok "says what deluq-bounce says" || bad "said: $(cat "$T/said")"

b SONGS/OTHER.XML mix.wav 4
[ $rc = 0 ] && has '--song SONGS/OTHER.XML' && has "--out $T/share/RECORDINGS/mix.wav" && has '--bars 4' &&
	ok "a card path as given, a bare WAV name in RECORDINGS, the bars" || bad "path/name/bars: $(cat "$T/args")"

b MINE.XML "$T/run/here.wav" 2.5
[ $rc = 0 ] && has "--song-file $T/run/MINE.XML" && has "--out $T/run/here.wav" && has '--bars 2.5' &&
	ok "a song file here goes in as a file, a WAV path as given" || bad "file: $(cat "$T/args")"

b --tail 3 --card "$T/card.img" OTHER
[ $rc = 0 ] && has '--tail 3' && has "--card $T/card.img" && has '--temp /tmp' && ok "--tail, --card" ||
	bad "options: $(cat "$T/args")"

# The tracks: a folder in EXPORTS, named for the song and the time; the tail is left to deluq-bounce, unless one is given.
b --tracks HEADLESS
set -- "$T"/share/EXPORTS/HEADLESS-*
[ $rc = 0 ] && [ -d "$1" ] && basename "$1" | grep -Eq '^HEADLESS-[0-9]{8}-[0-9]{6}$' && has "--tracks $1" && ! has '--out' && ! has '--tail' &&
	ok "--tracks: a folder EXPORTS/<song>-YYYYMMDD-HHMMSS" || bad "--tracks: $rc $(cat "$T/args" "$T/said")"
b --tracks --tail 3 HEADLESS mine 8
[ $rc = 0 ] && has "--tracks $T/share/EXPORTS/mine" && has '--tail 3' && has '--bars 8' &&
	ok "--tracks with a folder's name, a tail and bars" || bad "--tracks with all: $(cat "$T/args")"

b --clips HEADLESS loops
[ $rc = 0 ] && has "--tracks $T/share/EXPORTS/loops" && has '--clips' && ok "--clips: the tracks' folder, with the clips" ||
	bad "--clips: $rc $(cat "$T/args")"
b --clips --all-audio HEADLESS allaudio
[ $rc = 0 ] && has '--clips' && has '--all-audio' && ok "--all-audio, with the clips" || bad "--all-audio: $rc $(cat "$T/args")"
b --all-audio HEADLESS
[ $rc = 2 ] && ok "--all-audio alone is refused" || bad "--all-audio alone: $rc"

# The priority it runs at: nice 19, no real-time rights, on BOUNCE_CPUS.
[ "$(cat "$T/nice")" = 19 ] && ok "nice 19" || bad "nice $(cat "$T/nice")"
[ "$(cat "$T/rtprio")" = 0 ] && ok "no real-time rights (ulimit -r 0)" || bad "rtprio $(cat "$T/rtprio")"
if command -v taskset > /dev/null; then
	[ "$(cat "$T/cpus")" = 0 ] && ok "on BOUNCE_CPUS (0)" || bad "cpus $(cat "$T/cpus")"
fi

# The card image is left as it was: read-only, it can't be written, and bounce.sh writes nothing to it.
[ "$(cat "$T/card.img")" = "card bytes" ] && ok "the card image is unchanged" || bad "card: $(cat "$T/card.img")"

# What it refuses (status 2, nothing run).
for args in "" "--tail" "--tail x S" "--bounce S" "S a.wav 0" "S a.wav four" "S a.wav 4 extra" "S a.wav 10001" \
	"--tail 601 S"; do
	# shellcheck disable=SC2086
	b $args
	[ $rc = 2 ] && [ ! -e "$T/args" ] && ok "refuses '$args'" || bad "'$args': $rc"
done
DELUQ_CARD=$T/nothing.img
(cd "$T/run" && DELUQ_CARD="$T/nothing.img" BOUNCE_BIN="$T/deluq-bounce" sh "$BOUNCE" S > /dev/null 2>&1)
[ $? = 1 ] && ok "no card image: 1" || bad "no card image"

# deluq-bounce fails: so does bounce.sh.
touch "$T/fail"
b NOSUCH out.wav
[ $rc = 1 ] && grep -q "isn't on the card" "$T/said" && ok "a failed bounce: 1, with deluq-bounce's reason" ||
	bad "failure: $rc $(cat "$T/said")"
rm "$T/fail"

[ $failed = 0 ] && echo "bounce-test: all passed" || echo "bounce-test: FAILED"
exit $failed
