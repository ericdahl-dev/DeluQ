#!/bin/sh
# DeluQ against a real Deluge: exports the clips of songs a Deluge exported, with the firmware's own stem export in our
# build (deluge/tests/unit/headless/clip_export_tests.cpp), and compares each with the Deluge's recording of it
# (scripts/hardware-compare.py). docs/benchmarks/hardware-compare.md: what it shows, and where the recordings come from.
# Run it after an upstream sync.
# The recordings and songs are other people's: never in the repo. Without them it says so and passes.
#   <RECORDINGS>/<song>/card/SONGS/<song>.XML, card/SAMPLES/..., device/<clip>.WAV
# Runs inside deluge-cross (cross/Dockerfile) as the board's build, under qemu, or in deluge-host as the PC's (whose saw
# and supersaw are missing: use the board's build for the figures):
#   docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp -v <recordings>:/recordings:ro -e RECORDINGS=/recordings \
#     -v $PWD:/src -w /src deluge-cross sh scripts/hardware-compare.sh
# Env: RECORDINGS, EXPECTED (default docs/benchmarks/hardware-compare.tsv), TOOLCHAIN (default /src/cross/armhf.cmake;
#   empty: a build for this machine), BUILD (default deluge/build-compare), JOBS (default: every CPU), NOTES_AT_ONCE
#   (default 1: voices sound from their own first render, engine patch 0018, as on the recordings' firmware and as DeluQ
#   plays by default; 0: upstream's way, a render late), WHOLE_PERIODS (default 0: upstream's render lengths; 1: engine
#   patch 0025's, DeluQ's default. The export doesn't ask for a length, so both are the same). Both are always set
#   here, so DeluQ's own defaults don't move the comparison.
# Exit status: 0 if every clip is as expected (or there are no recordings), 1 if not, 2 if it couldn't build, export or
# compare, 3 if it exported them but has no python3 to compare them with (it says what to run).
cd "$(dirname "$0")/.." || exit 2
RECORDINGS=${RECORDINGS:-$HOME/deluq-recordings}
EXPECTED=${EXPECTED:-docs/benchmarks/hardware-compare.tsv}
TOOLCHAIN=${TOOLCHAIN-/src/cross/armhf.cmake}
# The songs to export, one a line, with a + in front of one exported with the song's effects.
songs=$(awk -F '\t' '!/^#/ && NF { s = ($3 == "yes" ? "+" : "") $1; if (!seen[s]++) print s }' "$EXPECTED") && [ -n "$songs" ] ||
	{ echo "hardware compare: no songs in $EXPECTED"; exit 2; }
first=$(printf '%s\n' "$songs" | head -1); first=${first#+}
if [ ! -f "$RECORDINGS/$first/card/SONGS/$first.XML" ]; then
	echo "hardware compare: skipped (no recordings at $RECORDINGS)"
	exit 0
fi
BUILD=${BUILD:-deluge/build-compare}
mkdir -p "$BUILD" && BUILD=$(cd "$BUILD" && pwd) || exit 2
if [ -n "$TOOLCHAIN" ]; then set -- -C cross/board-build.cmake -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN"; else set --; fi
[ -z "${CCACHE_DIR:-}" ] || set -- "$@" -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
cmake "$@" -S deluge/tests -B "$BUILD" -G Ninja -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON \
	> "$BUILD/configure.log" 2>&1 || { tail -20 "$BUILD/configure.log"; exit 2; }
ninja -C "$BUILD" -j "${JOBS:-$(nproc)}" HeadlessTests > "$BUILD/build.log" 2>&1 ||
	{ grep -E -m20 "error|undefined|FAILED" "$BUILD/build.log"; exit 2; }
# The card: the songs and their samples, on FAT32 clusters of 16 KiB. 1.5 GiB: an export needs room.
card="$BUILD/compare-card"
rm -rf "$card" "$card.img" "$BUILD/exports"
mkdir -p "$card" && cp -r deluge/tests/unit/headless/card/* "$card/" || exit 2
list=$(printf '%s\n' "$songs" | sed 's/^+//')
old=$IFS; IFS='
'
for song in $list; do cp -r "$RECORDINGS/$song/card/." "$card/" || exit 2; done
IFS=$old
mkfs.fat -C -F 32 -s 32 -n DELUGE "$card.img" 1572864 > /dev/null && mcopy -s -Q -i "$card.img" "$card"/* :: || exit 2
HEADLESS_CARD="$card.img" HEADLESS_HDMI_MIRROR=0 HEADLESS_EXPORT_SONGS="$songs" HEADLESS_EXPORT_TO="$BUILD/exports" \
	HEADLESS_EXPORT_NOTES_AT_ONCE="${NOTES_AT_ONCE:-1}" DELUQ_WHOLE_PERIODS="${WHOLE_PERIODS:-0}" \
	timeout 3600 "$BUILD/unit/headless/HeadlessTests" -sg ClipExport -sn ExportsTheSongsNamed > "$BUILD/export.log" 2>&1 || { tail -20 "$BUILD/export.log"; exit 2; }
rm -rf "$card" "$card.img"
command -v python3 > /dev/null || {
	echo "hardware compare: exported to $BUILD/exports; no python3 here (deluge-cross has none), so compare outside:"
	echo "  python3 -I scripts/hardware-compare.py $EXPECTED <recordings> deluge/build-compare/exports"
	exit 3
}
python3 -I scripts/hardware-compare.py "$EXPECTED" "$RECORDINGS" "$BUILD/exports"
