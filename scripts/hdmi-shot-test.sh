#!/bin/sh
# Checks hdmi-shot.sh without the board: a stand-in ssh on PATH logs the board command, checks the grabber came on
# stdin, and answers with a 2 x 1 PPM (or fails, with $T/fail). Needs sh and python3.
# Usage: scripts/hdmi-shot-test.sh
cd "$(dirname "$0")" || exit 1
SHOT=$PWD/hdmi-shot.sh
failed=0
export BOARD=arduino@board.test
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/run"
cat > "$T/bin/ssh" <<EOF
#!/bin/sh
for a; do last=\$a; done
echo "\$*" > "$T/ssh.log"
cat > "$T/stdin"
[ -e "$T/fail" ] && { echo "no X display" >&2; exit 1; }
printf 'P6 2 1 255\n\001\002\003\004\005\006'
EOF
chmod +x "$T/bin/ssh"

ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; failed=1; }
# pixels <png>: the PNG's pixels as hex, or nothing.
pixels() { python3 -c 'import sys, zlib; d = open(sys.argv[1], "rb").read(); i = d.index(b"IDAT"); n = int.from_bytes(d[i-4:i], "big"); print(zlib.decompress(d[i+4:i+4+n]).hex())' "$1" 2>/dev/null; }

# With -o, the PNG is written there, with the board's pixels.
(cd "$T/run" && PATH=$T/bin:$PATH sh "$SHOT" -o "$T/out.png" > "$T/said" 2>&1)
if [ "$(pixels "$T/out.png")" = 00010203040506 ]; then ok "-o writes the board's pixels as a PNG"; else bad "-o PNG ($(cat "$T/said"))"; fi
grep -q "$T/out.png" "$T/said" && ok "says where it wrote" || bad "says where it wrote: $(cat "$T/said")"
grep -q '^arduino@board.test ' "$T/ssh.log" && ok "runs on the board" || bad "board: $(cat "$T/ssh.log")"
grep -q 'DISPLAY=:0' "$T/ssh.log" && grep -qF 'XAUTHORITY=$HOME/.Xauthority' "$T/ssh.log" &&
	grep -q 'nice' "$T/ssh.log" && ok "the board's display, niced" || bad "display: $(cat "$T/ssh.log")"
cmp -s "$T/stdin" hdmi-grab.py && ok "sends the grabber on stdin" || bad "grabber not sent"

# Without -o, a timestamped file in the current folder.
(cd "$T/run" && PATH=$T/bin:$PATH sh "$SHOT" > /dev/null 2>&1)
set -- "$T"/run/hdmi-*.png
if [ -e "$1" ] && [ $# = 1 ] && basename "$1" | grep -Eq '^hdmi-[0-9]{8}-[0-9]{6}\.png$'; then
	ok "default name hdmi-YYYYMMDD-HHMMSS.png"
else
	bad "default name: $(ls "$T/run")"
fi
rm -f "$T"/run/*

# BOARD in the environment picks another board.
(cd "$T/run" && BOARD=me@elsewhere PATH=$T/bin:$PATH sh "$SHOT" -o x.png > /dev/null 2>&1)
grep -q '^me@elsewhere ' "$T/ssh.log" && ok "BOARD overrides the board" || bad "BOARD: $(cat "$T/ssh.log")"
rm -f "$T"/run/*

# A failed grab fails, says why, and leaves no file.
touch "$T/fail"
if (cd "$T/run" && PATH=$T/bin:$PATH sh "$SHOT" -o y.png > "$T/said" 2>&1); then bad "a failed grab exits 0"; else ok "a failed grab fails"; fi
grep -q "no X display" "$T/said" && ok "says the board's error" || bad "error: $(cat "$T/said")"
[ -z "$(ls -A "$T/run")" ] && ok "leaves no file" || bad "left: $(ls -A "$T/run")"
rm -f "$T/fail"

# Usage.
if sh "$SHOT" -x > "$T/said" 2>&1; then bad "an unknown option exits 0"; else ok "an unknown option fails"; fi
grep -q "Usage" "$T/said" && ok "and prints usage" || bad "usage: $(cat "$T/said")"
if sh "$SHOT" -o > /dev/null 2>&1; then bad "-o without a path exits 0"; else ok "-o without a path fails"; fi
sh "$SHOT" -h | grep -q "Usage" && ok "-h prints usage" || bad "-h"

python3 hdmi_grab_test.py > "$T/py" 2>&1 && ok "hdmi_grab_test.py" || { bad "hdmi_grab_test.py"; cat "$T/py"; }
exit $failed
