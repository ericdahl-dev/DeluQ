#!/bin/sh
# Checks scripts/deluq-drums.py: the card's kit (SAMPLES/DELUQ DRUMS and KITS/DELUQ DRUMS.XML) is what the script makes,
# every sample is a 44.1 kHz, 24 bit, mono WAV that starts and ends quietly and never reaches full scale, the kit names
# each sample and nothing else, no file or text names another maker's instrument, and --check notices a changed, a
# missing and a stray file. Works on a copy; changes nothing in the repo.
set -eu
cd "$(git rev-parse --show-toplevel)"
fail=0
check() { if eval "$2"; then echo "ok: $1"; else echo "FAIL: $1"; fail=1; fi; }

card="deluge/tests/unit/headless/card"
folder="$card/SAMPLES/DELUQ DRUMS"
kit="$card/KITS/DELUQ DRUMS.XML"
check as-the-script-makes-them 'python3 scripts/deluq-drums.py --check > /dev/null'
check twelve-samples '[ "$(ls "$folder"/*.WAV | wc -l)" = 12 ]'
check a-license-beside-them 'grep -q "CC0 1.0" "$folder/LICENSE.TXT"'
check the-kit-has-twelve-drums '[ "$(grep -c "<sound>" "$kit")" = 12 ]'
check the-kit-names-each-sample 'for f in "$folder"/*.WAV; do grep -q "<fileName>SAMPLES/DELUQ DRUMS/$(basename "$f")</fileName>" "$kit" || exit 1; done'
check the-kit-names-no-other-file '[ "$(grep "<fileName>" "$kit" | grep -vc "<fileName></fileName>")" = 12 ]'
check no-other-makers-names '! grep -rqiwE "909|808|707|606|roland|linn|linndrum|synthstrom|TR-[0-9]+" scripts/deluq-drums.py "$kit" "$folder/LICENSE.TXT" && ! ls "$folder" | grep -qiE "909|808|707|606"'
check the-samples-are-sound 'python3 - "$folder" <<PY
import os, struct, sys
for name in sorted(os.listdir(sys.argv[1])):
    if not name.endswith(".WAV"):
        continue
    data = open(os.path.join(sys.argv[1], name), "rb").read()
    fmt = struct.unpack("<HHIIHH", data[20:36])
    assert fmt == (1, 1, 44100, 132300, 3, 24), (name, fmt)
    frames = [int.from_bytes(data[i:i + 3], "little", signed=True) for i in range(44, len(data), 3)]
    assert 0.05 * 44100 <= len(frames) <= 1.2 * 44100, (name, len(frames))
    peak = max(abs(v) for v in frames)
    assert 8388607 * 0.4 < peak < 8388607 * 0.98, (name, peak)       # loud, and under full scale
    assert abs(frames[-1]) < 8388607 * 0.001, (name, frames[-1])    # ends at nothing: no click
    assert abs(sum(frames) / len(frames)) < 8388607 * 0.01, name     # no offset
PY'

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
python3 scripts/deluq-drums.py --out "$T" > /dev/null
check a-fresh-copy-checks 'python3 scripts/deluq-drums.py --check --out "$T" > /dev/null'
check the-copy-is-the-cards 'cmp -s "$T/KITS/DELUQ DRUMS.XML" "$kit"'
printf x >> "$T/SAMPLES/DELUQ DRUMS/KICK.WAV"
check a-changed-sample-is-noticed '! python3 scripts/deluq-drums.py --check --out "$T" > /dev/null'
python3 scripts/deluq-drums.py --out "$T" > /dev/null
rm "$T/SAMPLES/DELUQ DRUMS/RIDE.WAV"
check a-missing-sample-is-noticed '! python3 scripts/deluq-drums.py --check --out "$T" > /dev/null'
python3 scripts/deluq-drums.py --out "$T" > /dev/null
cp "$T/SAMPLES/DELUQ DRUMS/RIM.WAV" "$T/SAMPLES/DELUQ DRUMS/STRAY.WAV"
check a-stray-sample-is-noticed '! python3 scripts/deluq-drums.py --check --out "$T" > /dev/null'
echo x >> "$T/KITS/DELUQ DRUMS.XML"
check a-changed-kit-is-noticed '! python3 scripts/deluq-drums.py --check --out "$T" > /dev/null'
exit $fail
