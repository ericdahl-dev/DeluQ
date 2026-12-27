#!/bin/sh
# Checks that each hosted engine's armhf.sh (deluge/hosted/<engine>/armhf.sh) ends with a failing exit code when the
# engine's tests fail under qemu, and with 0 when they pass. Stand-ins for the cross compiler, nm and qemu-arm stand on
# PATH in a scratch folder: a test program "built" by the stand-in compiler exits with TESTS_EXIT, so no toolchain or
# qemu is needed. Found 2026-12-26: five of them ended `run ..._tests || echo "TESTS FAILED under qemu"`, which
# says so and exits 0 (Dex fcf8cb8r).
# Needs sh and bash. Usage: scripts/hosted-armhf-test.sh
cd "$(dirname "$0")/.." || exit 1
REPO=$PWD
ENGINES="bass303 drum haze m24 mini rxl"
failed=0
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin"
# The compiler: with -c it makes an empty object; otherwise (a link) the file after -o is a program that exits with
# TESTS_EXIT, and any program but a *_tests one exits 0 (the renderers and counters run too).
cat > "$T/bin/arm-linux-gnueabihf-g++" <<'STUB'
#!/bin/sh
out=""; prev=""
for a in "$@"; do [ "$prev" = -o ] && out=$a; prev=$a; done
[ -n "$out" ] || exit 0
case $out in
*_tests) printf '#!/bin/sh\necho the tests ran\nexit ${TESTS_EXIT:-0}\n' > "$out" ;;
*) printf '#!/bin/sh\nexit 0\n' > "$out" ;;
esac
chmod +x "$out"
STUB
cp "$T/bin/arm-linux-gnueabihf-g++" "$T/bin/arm-linux-gnueabihf-gcc"
printf '#!/bin/sh\necho 00000000 T haze_mark\n' > "$T/bin/arm-linux-gnueabihf-nm"
# qemu-arm runs the program as it is, as the stand-in "armhf" programs are scripts of the PC's.
printf '#!/bin/sh\n[ "$1" = -L ] && shift 2\nexec "$@"\n' > "$T/bin/qemu-arm"
chmod +x "$T/bin/"*

# one <engine> <exit code of the tests> -> the armhf.sh's own exit code. In a scratch tree with only what it reads:
# its own folder with an empty model source for M24's find.
one() {
	rm -rf "$T/tree"
	mkdir -p "$T/tree/deluge/hosted/$1" "$T/tree/deluge/hosted/m24/models"
	touch "$T/tree/deluge/hosted/m24/models/a.cc"
	cp "$REPO/deluge/hosted/$1/armhf.sh" "$T/tree/deluge/hosted/$1/"
	( cd "$T/tree" && PATH=$T/bin:$PATH TESTS_EXIT=$2 QEMU=$T/bin/qemu-arm bash "deluge/hosted/$1/armhf.sh" > "$T/out.txt" 2>&1 )
}

for e in $ENGINES; do
	if one "$e" 0; then echo "ok: $e's armhf.sh exits 0 when its tests pass"
	else echo "FAIL: $e's armhf.sh failed with passing tests"; tail -3 "$T/out.txt"; failed=1; fi
	if one "$e" 1; then echo "FAIL: $e's armhf.sh exits 0 when its tests fail"; failed=1
	else echo "ok: $e's armhf.sh exits nonzero when its tests fail"; fi
done
# Every engine with an armhf.sh is in the list above.
for f in deluge/hosted/*/armhf.sh; do
	e=$(basename "$(dirname "$f")")
	case " $ENGINES " in *" $e "*) ;; *) echo "FAIL: $f isn't tested here (ENGINES)"; failed=1 ;; esac
done
[ $failed = 0 ] && echo "hosted-armhf-test: all passed" || echo "hosted-armhf-test: FAILED"
exit $failed
