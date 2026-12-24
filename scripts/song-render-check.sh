#!/bin/sh
# The demo song's offline render against its golden hash: builds HeadlessTests, makes a card image of the repo's card
# with the factory content added and the demo song as SONGS/HEADLESS.XML, renders it offline twice
# (deluge/tests/unit/headless/song_render_tests.cpp: a test mode, every cluster read before each window renders, which
# the hardware's real time can't promise), checks the two renders are the same to the bit, then checks the render's
# SHA-256 against scripts/song-render.sha256's for the architecture it is built for: x86, or arm (the board's build, on the
# board or under qemu-user on a PC). Another without one is checked only for rendering the same twice.
# The factory content and the renders are Synthstrom's samples and what was made from them: never in the repo, only the
# hash is. Without the factory content (CI) it says so and passes.
# Runs inside deluge-host (cross/Dockerfile.host), with the factory content mounted in, e.g. on the devvm:
#   ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp \
#     -v \$HOME/deluq-card-extra:/extra:ro -e CARD_EXTRA=/extra -v \$PWD:/src -w /src deluge-host sh scripts/song-render-check.sh"
# The board's build, in deluge-cross (cross/Dockerfile): the same with -e TOOLCHAIN=/src/cross/armhf.cmake.
# Env: TOOLCHAIN (a CMake toolchain file, as pc-suites.sh's: the armhf cross build; BUILD defaults to deluge/build-armhf), CARD_EXTRA (the factory content: KITS, SYNTHS, SAMPLES and SONGS/DEMO.XML; default $HOME/deluq-card-extra),
#   RENDER_SECONDS (default 40), BUILD (default deluge/build-pc), JOBS (default: every CPU), PC_DEPS (as pc-suites.sh),
#   RENDER_KEEP (a path: the render is copied there, to listen to).
# Exit status: 0 if it matched (or was skipped), 1 if the render differs from itself or from the golden hash, 2 if it
# didn't build or render.
cd "$(dirname "$0")/.." || exit 2
CARD_EXTRA=${CARD_EXTRA:-$HOME/deluq-card-extra}
if [ ! -f "$CARD_EXTRA/SONGS/DEMO.XML" ]; then
	echo "song render check: skipped (no factory content at $CARD_EXTRA)"
	exit 0
fi
SECONDS_=${RENDER_SECONDS:-40}
if [ -n "${TOOLCHAIN:-}" ]; then
	BUILD=${BUILD:-deluge/build-armhf}; target="-C cross/board-build.cmake -DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN"
else BUILD=${BUILD:-deluge/build-pc}; target=""; fi
mkdir -p "$BUILD" && BUILD=$(cd "$BUILD" && pwd) || exit 2
deps=""
if [ -n "${PC_DEPS:-}" ]; then
	for d in "$PC_DEPS"/*-src; do
		[ -d "$d" ] || continue
		deps="$deps -DFETCHCONTENT_SOURCE_DIR_$(basename "$d" -src | tr a-z A-Z)=$d"
	done
fi
cmake -S deluge/tests -B "$BUILD" -G Ninja -DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON $target $deps \
	> "$BUILD/song-render-configure.log" 2>&1 || { tail -20 "$BUILD/song-render-configure.log"; exit 2; }
cmake --build "$BUILD" -j "${JOBS:-$(nproc)}" --target HeadlessTests > "$BUILD/song-render-build.log" 2>&1 ||
	{ grep -E -m20 "error|undefined|multiple def|FAILED" "$BUILD/song-render-build.log"; exit 2; }
card="$BUILD/song-render-card"
rm -rf "$card" "$card.img" && mkdir -p "$card" && cp -r deluge/tests/unit/headless/card/* "$card/" &&
	cp -r "$CARD_EXTRA/KITS" "$CARD_EXTRA/SYNTHS" "$CARD_EXTRA/SAMPLES" "$card/" &&
	cp "$CARD_EXTRA/SONGS/DEMO.XML" "$card/SONGS/HEADLESS.XML" || exit 2
# 640 MiB (the factory samples are about 400): FAT32, 4 KiB clusters. Each render gets the image as made, since a
# render's boot writes to the card.
mkfs.fat -C -F 32 -n DELUGE "$card.img" 655360 > /dev/null && mcopy -s -i "$card.img" "$card"/* :: || exit 2
for n in 1 2; do
	cp "$card.img" "$card-$n.img" || exit 2
	HEADLESS_CARD="$card-$n.img" HEADLESS_RENDER_WAV="$BUILD/song-render-$n.wav" HEADLESS_RENDER_SECONDS="$SECONDS_" \
		HEADLESS_HDMI_MIRROR=0 timeout 900 "$BUILD/unit/headless/HeadlessTests" -sg SongRender > "$BUILD/song-render-$n.log" 2>&1 ||
		{ tail -20 "$BUILD/song-render-$n.log"; exit 2; }
	rm -f "$card-$n.img"
	[ -s "$BUILD/song-render-$n.wav" ] || { echo "song render check: render $n wrote nothing"; tail -20 "$BUILD/song-render-$n.log"; exit 2; }
done
[ -n "${RENDER_KEEP:-}" ] && cp "$BUILD/song-render-1.wav" "$RENDER_KEEP"
if ! cmp -s "$BUILD/song-render-1.wav" "$BUILD/song-render-2.wav"; then
	echo "song render check: FAIL (two offline renders of the song differ: the render isn't deterministic; first at byte $(cmp "$BUILD/song-render-1.wav" "$BUILD/song-render-2.wav" | awk '{print $5}'))"
	exit 1
fi
got=$(sha256sum "$BUILD/song-render-1.wav" | cut -d' ' -f1)
# The golden hash is the build's architecture's: floating point and the DSP's ARM-only paths differ between them.
if [ -n "${TOOLCHAIN:-}" ]; then machine=armhf; else machine=$(uname -m); fi
case $machine in x86_64 | i?86) arch=x86 ;; armv7* | armhf | aarch64 | arm64) arch=arm ;; *) arch=$machine ;; esac
key="demo-${SECONDS_}s-$arch"
want=$(grep -E "^[0-9a-f]{64} +$key\$" scripts/song-render.sha256 | cut -d' ' -f1)
echo "song render check: two offline renders are the same to the bit, sha256 $got"
if [ -z "$want" ]; then
	if [ "$arch" = x86 ]; then
		echo "song render check: FAIL (no golden hash for $key in scripts/song-render.sha256)"
		exit 1
	fi
	echo "song render check: no golden hash for $key yet: only that it renders the same twice is checked"
	exit 0
fi
if [ "$got" != "$want" ]; then
	echo "song render check: FAIL (the render differs from the golden one, $want)"
	exit 1
fi
echo "song render check: PASS (the golden render, to the bit)"
