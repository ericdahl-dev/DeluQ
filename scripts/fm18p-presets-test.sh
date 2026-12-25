#!/bin/sh
# Checks scripts/fm18p-presets.py: the card's SYNTHS/FM1-8P folder is exactly what it makes from the vendored engine's
# records (so a moved pin without a remake fails here), 32 presets, Soundtrack among them, and --check notices a
# changed, a missing and a stray preset. Works on a copy; changes nothing in the repo.
set -eu
cd "$(git rev-parse --show-toplevel)"
fail=0
check() { if eval "$2"; then echo "ok: $1"; else echo "FAIL: $1"; fail=1; fi; }

check as-the-script-makes-them 'python3 scripts/fm18p-presets.py --check > /dev/null'
folder="deluge/tests/unit/headless/card/SYNTHS/FM1-8P"
check thirty-two '[ "$(ls "$folder" | wc -l)" = 32 ]'
check soundtrack-is-tone-17 '[ -f "$folder/T17 SOUNDTRACK.XML" ]'
check each-names-the-engine '[ "$(grep -l "hostedEngine=\"fm1-8p\"" "$folder"/*.XML | wc -l)" = 32 ]'
check each-is-in-the-fm-mode '[ "$(grep -l "mode=\"fm\"" "$folder"/*.XML | wc -l)" = 32 ]'
check each-has-a-record '[ "$(grep -lE "hostedRecord=\"([0-9a-f]{2})+\"" "$folder"/*.XML | wc -l)" = 32 ]'
check each-says-six-voices '[ "$(grep -l "hostedVoices=\"6\"" "$folder"/*.XML | wc -l)" = 32 ]'
check names-are-safe '! ls "$folder" | grep -qvE "^T[0-9][0-9] [A-Za-z0-9 _-]+\.XML$"'

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/scripts" "$T/deluge/hosted/fm1-8p/tests/vectors" "$T/deluge/hosted/fm1-8p/engine" "$T/$folder"
cp scripts/fm18p-presets.py "$T/scripts/"
cp deluge/hosted/fm1-8p/tests/vectors/records.txt "$T/deluge/hosted/fm1-8p/tests/vectors/"
cp deluge/hosted/fm1-8p/engine/fm1_8p.h "$T/deluge/hosted/fm1-8p/engine/"
cp "$folder"/*.XML "$T/$folder/"
check the-copy-checks 'python3 "$T/scripts/fm18p-presets.py" --check > /dev/null'
echo x >> "$T/$folder/T01 PIANO 1.XML"
check a-changed-preset-is-noticed '! python3 "$T/scripts/fm18p-presets.py" --check > /dev/null'
python3 "$T/scripts/fm18p-presets.py" > /dev/null
rm "$T/$folder/T17 SOUNDTRACK.XML"
check a-missing-preset-is-noticed '! python3 "$T/scripts/fm18p-presets.py" --check > /dev/null'
python3 "$T/scripts/fm18p-presets.py" > /dev/null
cp "$T/$folder/T02 PIANO 2.XML" "$T/$folder/T99 STRAY.XML"
check a-stray-preset-is-noticed '! python3 "$T/scripts/fm18p-presets.py" --check > /dev/null'
python3 "$T/scripts/fm18p-presets.py" > /dev/null
check and-removed-by-a-remake '[ ! -e "$T/$folder/T99 STRAY.XML" ] && python3 "$T/scripts/fm18p-presets.py" --check > /dev/null'
# a new sound revision in the engine's header shows up as presets to remake
sed -i "s/^#define FM_SOUND_REVISION [0-9]*$/#define FM_SOUND_REVISION 99/" "$T/deluge/hosted/fm1-8p/engine/fm1_8p.h"
check a-new-sound-revision-is-noticed '! python3 "$T/scripts/fm18p-presets.py" --check > /dev/null'
exit $fail
