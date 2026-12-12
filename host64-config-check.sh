#!/bin/sh
# Configure deluge/tests for each kind of host, without compiling, and check the host it decided on ("-- Deluge host:"
# in the configure log) and its compile database (compile_commands.json):
#   x86_64    this x86-64 host, 64-bit (-DDELUGE_HOST_64BIT=ON): nothing in the firmware's libraries, the common
#             host library, the host profiles, ParameterTests or HeadlessTests gets -m32, and the allocator's
#             32bit_unit_tests aren't there.
#   x86_64-m32  this host as CI builds on it (no options): every one of those gets -m32, and the 32bit_unit_tests are
#             there.
#   arm64, aarch64  64-bit, named as an arm64 or aarch64 host (the toolchain file names the processor, the compiler is
#             this host's own 64-bit gcc): the firmware takes the non-A9 path: chainload.cpp is built, supersaw.cpp,
#             unbuilt_arm.cpp and live_pitch_shifter_play_head.cpp aren't, and nothing gets -mcpu=cortex-a9. Their
#             compiler is x86, so, as in the x86_64 case, the spec's virtual analog checks get SSE float maths.
#   armhf     the UNO Q's cross build on the devvm (cross/armhf.cmake, in deluge-cross): the Deluge's A9, so the firmware
#             takes the A9 path and gets -mcpu=cortex-a9. Nothing gets -m32 and the 32bit_unit_tests, which link with
#             -m32, aren't there.
#   armhf-named-aarch64  the same 32-bit ARM compiler, on a processor named aarch64, as a native armhf container on
#             the UNO Q's 64-bit kernel names it: still the A9.
#   armhf-native  with BOARD set (e.g. BOARD=arduino@192.168.3.74): the decision alone (host_architecture.cmake),
#             configured natively on the UNO Q in deluge-armhf, whose processor is named aarch64: the A9, 32-bit. Two
#             small files are copied to ~/deluge-run/arch-check there, and removed after.
# Runs on omarchy-black (x86-64 Linux, gcc and g++) with the devvm reachable (ssh devvm-deluge-port-spike), which sees
# this repo at the same path; FetchContent stays offline, with the sources in deluge/build-cross/_deps.
# Usage: ./host64-config-check.sh [build folder under this repo, default deluge/build-config-check]
# Env: CMAKE (default cmake), ninja on PATH, BOARD (unset: no armhf-native case)
set -u
cd "$(dirname "$0")"
REPO=$PWD
OUT=${1:-$REPO/deluge/build-config-check}
case "$OUT" in /*) ;; *) OUT=$REPO/$OUT ;; esac
case "$OUT" in "$REPO"/*) ;; *) echo "The build folder must be under $REPO, which the devvm shares"; exit 2 ;; esac
CMAKE=${CMAKE:-cmake}
DEVVM=devvm-deluge-port-spike
mkdir -p "$OUT"
deps() { for n in argon simde cpputest etl cppspec argparse cxx-prettyprint; do printf ' %s' "-DFETCHCONTENT_SOURCE_DIR_$(echo $n | tr a-z A-Z)=$1/$n-src"; done; }
OPTS="-DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON -DFETCHCONTENT_FULLY_DISCONNECTED=ON"
failed=0

# configure <case> [cmake args]: a fresh configure of deluge/tests into $OUT/<case>, with this host's own compiler.
configure() {
  c=$1; shift
  rm -rf "$OUT/$c"
  if ! "$CMAKE" -S deluge/tests -B "$OUT/$c" -G Ninja $OPTS $(deps "$REPO/deluge/build-cross/_deps") "$@" \
      > "$OUT/$c.log" 2>&1; then
    echo "FAIL $c: configure failed ($OUT/$c.log)"; grep -m5 "Error" "$OUT/$c.log"; failed=1; return 1
  fi
}

# configure_cross <case> <toolchain file in the container> [cmake args]: the same, on the devvm in deluge-cross, where
# this repo is /src.
configure_cross() {
  c=$1; tc=$2; shift 2
  rel=${OUT#$REPO/}
  rm -rf "$OUT/$c"
  if ! ssh $DEVVM "cd $REPO && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -e TZ=America/New_York -v \$PWD:/src -w /src deluge-cross cmake -S deluge/tests -B /src/$rel/$c -G Ninja -DCMAKE_TOOLCHAIN_FILE=$tc $OPTS $(deps /src/deluge/build-cross/_deps) $*" \
      > "$OUT/$c.log" 2>&1; then
    echo "FAIL $c: configure failed ($OUT/$c.log)"; grep -m5 "Error" "$OUT/$c.log"; failed=1; return 1
  fi
}

# check <case>: the host it decided on, and the compile database's checks for that case.
check() {
  python3 -I - "$OUT/$1" "$1" "$OUT/$1.log" <<'PY' || failed=1
import json, os, re, sys
build, case, log = sys.argv[1], sys.argv[2], sys.argv[3]
db = json.load(open(os.path.join(build, "compile_commands.json")))
def out(e): return os.path.relpath(os.path.join(build, e["output"]), build)
def of(target): return [e for e in db if "/CMakeFiles/%s.dir/" % target in "/" + out(e)]
def files(target): return {os.path.basename(e["file"]) for e in of(target)}
def flagged(flag, entries): return sum(flag in e["command"].split() for e in entries)
problems = []
# The host the configure decided on: <pointer bits>, A9, x86. The arm64 and aarch64 cases' compiler is this host's
# x86-64 gcc, whatever the processor is named, so its float maths is x86's.
expected = {
    "x86_64": "64-bit pointers, A9 OFF, x86 ON",
    "x86_64-m32": "32-bit pointers, A9 OFF, x86 ON",
    "arm64": "64-bit pointers, A9 OFF, x86 ON",
    "aarch64": "64-bit pointers, A9 OFF, x86 ON",
    "armhf": "32-bit pointers, A9 ON, x86 OFF",
    "armhf-named-aarch64": "32-bit pointers, A9 ON, x86 OFF",
}[case]
m = re.search(r"-- Deluge host: [^,]*, (.*)", open(log).read())
decided = m.group(1).strip() if m else "nothing"
if decided != expected: problems.append("decided %r, not %r" % (decided, expected))
a9 = case.startswith("armhf")
# x86 float maths rounds as the Deluge's only with SSE: the spec's virtual analog checks get it on an x86 compiler.
va = [e for e in db if os.path.basename(e["file"]) == "va_part_spec.cpp"]
if not va: problems.append("va_part_spec.cpp has no compile command")
elif a9 == ("-mfpmath=sse" in va[0]["command"].split()):
    problems.append("va_part_spec.cpp %s -mfpmath=sse" % ("has" if a9 else "has no"))
m32 = case == "x86_64-m32"
unit32 = sum(out(e).startswith("32bit_unit_tests/") for e in db)
if m32 and not unit32: problems.append("no 32bit_unit_tests compile commands")
if not m32 and unit32: problems.append("%d 32bit_unit_tests compile commands" % unit32)
if case.startswith("x86_64"):
    for t in ("HostedFirmware", "FirmwareAudioEngine", "FirmwareMainLoop", "HostCommon", "HostInstrumentProfile",
              "HostEngineProfile", "HostHeadlessProfile", "ParameterTests", "HeadlessTests"):
        if not of(t): problems.append("%s has no compile commands" % t)
        n = flagged("-m32", of(t))
        if m32 and n != len(of(t)): problems.append("%d of %d %s compile commands have -m32" % (n, len(of(t)), t))
        if not m32 and n: problems.append("%d %s compile commands have -m32" % (n, t))
else:
    fw = files("HostedFirmware")
    if not fw: problems.append("HostedFirmware has no compile commands")
    for f in ("supersaw.cpp", "unbuilt_arm.cpp", "live_pitch_shifter_play_head.cpp"):
        if a9 and f not in fw: problems.append("%s is not built" % f)
        if not a9 and f in fw: problems.append("%s is built" % f)
    if a9 and "chainload.cpp" in fw: problems.append("chainload.cpp is built")
    if not a9 and fw and "chainload.cpp" not in fw: problems.append("chainload.cpp is not built")
    n = flagged("-mcpu=cortex-a9", of("HostedFirmware"))
    if a9 and n != len(of("HostedFirmware")):
        problems.append("%d of %d HostedFirmware compile commands have -mcpu=cortex-a9" % (n, len(of("HostedFirmware"))))
    n = flagged("-mcpu=cortex-a9", db)
    if not a9 and n: problems.append("%d compile commands have -mcpu=cortex-a9" % n)
    n = flagged("-m32", db)
    if n: problems.append("%d compile commands have -m32" % n)
print(("FAIL %s: " % case + "; ".join(problems)) if problems else "PASS %s" % case)
sys.exit(1 if problems else 0)
PY
}

configure x86_64 -DDELUGE_HOST_64BIT=ON && check x86_64
configure x86_64-m32 && check x86_64-m32
for p in arm64 aarch64; do
  cat > "$OUT/$p.cmake" <<T
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR $p)
set(CMAKE_C_COMPILER $(command -v gcc))
set(CMAKE_CXX_COMPILER $(command -v g++))
T
  configure $p -DDELUGE_HOST_64BIT=ON -DCMAKE_TOOLCHAIN_FILE="$OUT/$p.cmake" && check $p
done
configure_cross armhf /src/cross/armhf.cmake && check armhf
# cross/armhf.cmake with the processor named as a native armhf container on the UNO Q names it.
sed 's/^set(CMAKE_SYSTEM_PROCESSOR .*/set(CMAKE_SYSTEM_PROCESSOR aarch64)/' cross/armhf.cmake > "$OUT/armhf-named-aarch64.cmake"
configure_cross armhf-named-aarch64 "/src/${OUT#$REPO/}/armhf-named-aarch64.cmake" && check armhf-named-aarch64
# board_native: the decision alone, configured in deluge-armhf on the board, which names its processor aarch64.
board_native() {
  c=armhf-native; d=deluge-run/arch-check
  printf 'cmake_minimum_required(VERSION 3.24)\nproject(HostArchitecture C)\noption(DELUGE_HOST_64BIT "" OFF)\ninclude(${CMAKE_CURRENT_LIST_DIR}/host_architecture.cmake)\n' > "$OUT/$c.txt"
  ssh $BOARD "mkdir -p $d" && scp -q deluge/tests/host_architecture.cmake $BOARD:$d/host_architecture.cmake &&
    scp -q "$OUT/$c.txt" $BOARD:$d/CMakeLists.txt &&
    ssh $BOARD "docker run --rm -u 1000:1000 -e HOME=/tmp -v \$HOME/$d:/p deluge-armhf cmake -S /p -B /p/build" > "$OUT/$c.log" 2>&1
  rc=$?
  ssh $BOARD "rm -rf $d/build && rm -f $d/CMakeLists.txt $d/host_architecture.cmake && rmdir $d"
  decided=$(sed -n 's/^-- Deluge host: //p' "$OUT/$c.log")
  if [ $rc = 0 ] && [ "$decided" = "aarch64, 32-bit pointers, A9 ON, x86 OFF" ]; then echo "PASS $c"
  else echo "FAIL $c: decided '${decided:-nothing}', not 'aarch64, 32-bit pointers, A9 ON, x86 OFF' (exit $rc, $OUT/$c.log)"; failed=1; fi
}
[ -n "${BOARD:-}" ] && board_native
exit $failed
