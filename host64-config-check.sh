#!/bin/sh
# Configure deluge/tests for a 64-bit host (-DDELUGE_HOST_64BIT=ON), without compiling, and check its compile database
# (compile_commands.json): on this x86-64 host, nothing in HostedFirmware, ParameterTests or HeadlessTests gets -m32
# and the allocator's 32bit_unit_tests aren't there; named as an arm64 or aarch64 host (the toolchain file names the
# processor, the compiler is this host's own 64-bit gcc), the firmware takes the non-A9 path: chainload.cpp is built,
# supersaw.cpp, unbuilt_arm.cpp and live_pitch_shifter_play_head.cpp aren't, and nothing gets -mcpu=cortex-a9.
# Runs on an x86-64 Linux host with gcc and g++; FetchContent stays offline, with the sources in deluge/build-cross/_deps.
# Usage: ./host64-config-check.sh [build folder, default /tmp/host64-config-check]   Env: CMAKE (default cmake), ninja on PATH
set -u
cd "$(dirname "$0")"
REPO=$PWD
OUT=${1:-/tmp/host64-config-check}
CMAKE=${CMAKE:-cmake}
mkdir -p "$OUT"
D=$REPO/deluge/build-cross/_deps
FC=""; for n in argon simde cpputest etl cppspec argparse cxx-prettyprint; do FC="$FC -DFETCHCONTENT_SOURCE_DIR_$(echo $n | tr a-z A-Z)=$D/$n-src"; done
failed=0

# configure <case> [cmake args]: a fresh configure of deluge/tests into $OUT/<case>.
configure() {
  c=$1; shift
  rm -rf "$OUT/$c"
  if ! "$CMAKE" -S deluge/tests -B "$OUT/$c" -G Ninja -DDELUGE_HOST_64BIT=ON -DDELUGE_HOST_AUDIO_ENGINE=ON \
      -DDELUGE_HOST_MAIN_LOOP=ON -DFETCHCONTENT_FULLY_DISCONNECTED=ON $FC "$@" > "$OUT/$c.log" 2>&1; then
    echo "FAIL $c: configure failed ($OUT/$c.log)"; grep -m5 "Error" "$OUT/$c.log"; failed=1; return 1
  fi
}

# check <case>: the compile database's checks for that case.
check() {
  python3 -I - "$OUT/$1" "$1" <<'PY' || failed=1
import json, os, sys
build, case = sys.argv[1], sys.argv[2]
db = json.load(open(os.path.join(build, "compile_commands.json")))
def out(e): return os.path.relpath(os.path.join(build, e["output"]), build)
def of(target): return [e for e in db if "/CMakeFiles/%s.dir/" % target in "/" + out(e)]
def files(target): return {os.path.basename(e["file"]) for e in of(target)}
problems = []
if case == "x86_64":
    for t in ("HostedFirmware", "ParameterTests", "HeadlessTests"):
        if not of(t): problems.append("%s has no compile commands" % t)
        n = sum("-m32" in e["command"].split() for e in of(t))
        if n: problems.append("%d %s compile commands have -m32" % (n, t))
    n = sum(out(e).startswith("32bit_unit_tests/") for e in db)
    if n: problems.append("%d 32bit_unit_tests compile commands" % n)
else:
    fw = files("HostedFirmware")
    if not fw: problems.append("HostedFirmware has no compile commands")
    for f in ("supersaw.cpp", "unbuilt_arm.cpp", "live_pitch_shifter_play_head.cpp"):
        if f in fw: problems.append("%s is built" % f)
    if fw and "chainload.cpp" not in fw: problems.append("chainload.cpp is not built")
    n = sum("-mcpu=cortex-a9" in e["command"].split() for e in db)
    if n: problems.append("%d compile commands have -mcpu=cortex-a9" % n)
print(("FAIL %s: " % case + "; ".join(problems)) if problems else "PASS %s" % case)
sys.exit(1 if problems else 0)
PY
}

configure x86_64 && check x86_64
for p in arm64 aarch64; do
  cat > "$OUT/$p.cmake" <<T
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR $p)
set(CMAKE_C_COMPILER $(command -v gcc))
set(CMAKE_CXX_COMPILER $(command -v g++))
T
  configure $p -DCMAKE_TOOLCHAIN_FILE="$OUT/$p.cmake" && check $p
done
exit $failed
