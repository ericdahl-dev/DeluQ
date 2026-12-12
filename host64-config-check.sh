#!/bin/sh
# Configure deluge/tests for each kind of host, without compiling, and check the host it decided on ("-- Deluge host:"
# in the configure log: processor, pointer bits, A9, x86) and its compile database (compile_commands.json): -m32 and
# the allocator's 32bit_unit_tests (which link with -m32) only on the -m32 build, in the firmware's libraries, the common
# host library, the host profiles and the test executables alike; the firmware's ARM-only sources (supersaw.cpp,
# unbuilt_arm.cpp, live_pitch_shifter_play_head.cpp in place of chainload.cpp) and -mcpu=cortex-a9 only on the A9; the
# spec's SSE float math (va_part_spec.cpp) only on an x86 compiler.
#   x86_64    this x86-64 host's gcc, 64-bit (-DDELUGE_HOST_64BIT=ON).
#   x86_64-m32  this host as CI builds on it (no options): 32-bit, -m32.
#   x86-named-aarch64  the processor name only: this host's x86-64 gcc, 64-bit, with the processor named aarch64. Still
#             x86: the architecture is asked of the compiler.
#   aarch64   a 64-bit ARM compiler: this host's clang with --target=aarch64-linux-gnu, 64-bit. There's no aarch64
#             sysroot here, so CMake's checks compile without linking (CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY).
#             Not the A9, not x86.
#   aarch64-no-64bit  the same compiler with no options: refused at configure. Only an x86 compiler has -m32, so a
#             64-bit compiler of any other kind must be told -DDELUGE_HOST_64BIT=ON.
#   armhf     the UNO Q's cross build on the devvm (cross/armhf.cmake, arm-linux-gnueabihf gcc in deluge-cross): the A9.
#   armhf-named-aarch64  the same 32-bit ARM compiler, on a processor named aarch64, as a native armhf container on
#             the UNO Q's 64-bit kernel names it: still the A9.
#   armhf-native  with BOARD set (e.g. BOARD=arduino@192.168.3.74): the decision alone (host_architecture.cmake),
#             configured natively on the UNO Q in deluge-armhf, whose processor is named aarch64: the A9, 32-bit. Two
#             small files are copied to ~/deluge-run/arch-check there, and removed after.
# Runs on omarchy-black (x86-64 Linux, gcc, g++ and clang) with the devvm reachable (ssh devvm-deluge-port-spike), which
# sees this repo at the same path; FetchContent stays offline, with the sources in deluge/build-cross/_deps.
# Usage: ./host64-config-check.sh [build folder under this repo, default deluge/build-config-check]
# Env: CMAKE (default cmake), ninja on PATH, BOARD (unset: no armhf-native case)
set -u
cd "$(dirname "$0")"
REPO=$PWD
OUT=$(realpath -m "${1:-$REPO/deluge/build-config-check}")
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

# configure_cross <case> <toolchain file in the container>: the same, on the devvm in deluge-cross, where this repo is
# /src.
configure_cross() {
  c=$1; tc=$2; shift 2
  rel=${OUT#$REPO/}
  rm -rf "$OUT/$c"
  if ! ssh $DEVVM "cd $REPO && docker run --rm -u \$(id -u):\$(id -g) -e HOME=/tmp -e TZ=America/New_York -v \$PWD:/src -w /src deluge-cross cmake -S deluge/tests -B /src/$rel/$c -G Ninja -DCMAKE_TOOLCHAIN_FILE=$tc $OPTS $(deps /src/deluge/build-cross/_deps)" \
      > "$OUT/$c.log" 2>&1; then
    echo "FAIL $c: configure failed ($OUT/$c.log)"; grep -m5 "Error" "$OUT/$c.log"; failed=1; return 1
  fi
}

# refused <case> [cmake args]: a configure that must stop, telling the user to set -DDELUGE_HOST_64BIT=ON.
refused() {
  c=$1; shift
  rm -rf "$OUT/$c"
  if "$CMAKE" -S deluge/tests -B "$OUT/$c" -G Ninja $OPTS $(deps "$REPO/deluge/build-cross/_deps") "$@" \
      > "$OUT/$c.log" 2>&1; then
    echo "FAIL $c: configured: $(sed -n 's/^-- Deluge host: //p' "$OUT/$c.log"), $(grep -c -- ' -m32 ' "$OUT/$c/compile_commands.json") compile commands with -m32"
    failed=1
  elif grep -q -- "-DDELUGE_HOST_64BIT=ON" "$OUT/$c.log"; then echo "PASS $c"
  else echo "FAIL $c: configure failed, but not asking for -DDELUGE_HOST_64BIT=ON ($OUT/$c.log)"; failed=1; fi
}

# check <case> <expected "-- Deluge host:" line, after the colon>: the host it decided on, and the compile database's
# checks for that host.
check() {
  python3 -I - "$OUT/$1" "$1" "$OUT/$1.log" "$2" <<'PY' || failed=1
import json, os, re, sys
build, case, log, expected = sys.argv[1:5]
db = json.load(open(os.path.join(build, "compile_commands.json")))
def out(e): return os.path.relpath(os.path.join(build, e["output"]), build)
def of(target): return [e for e in db if "/CMakeFiles/%s.dir/" % target in "/" + out(e)]
def files(target): return {os.path.basename(e["file"]) for e in of(target)}
def flagged(flag, entries): return sum(flag in e["command"].split() for e in entries)
problems = []
m = re.search(r"^-- Deluge host: (.*)$", open(log).read(), re.M)
decided = m.group(1).strip() if m else "nothing"
if decided != expected: problems.append("decided %r, not %r" % (decided, expected))
a9, x86 = "A9 ON" in expected, "x86 ON" in expected
m32 = x86 and "32-bit pointers" in expected
# x86 float math rounds as the Deluge's only with SSE: the spec's virtual analog checks get it on an x86 compiler.
va = [e for e in db if os.path.basename(e["file"]) == "va_part_spec.cpp"]
if not va: problems.append("va_part_spec.cpp has no compile command")
elif x86 != ("-mfpmath=sse" in va[0]["command"].split()):
    problems.append("va_part_spec.cpp %s -mfpmath=sse" % ("has no" if x86 else "has"))
unit32 = sum(out(e).startswith("32bit_unit_tests/") for e in db)
if m32 and not unit32: problems.append("no 32bit_unit_tests compile commands")
if not m32 and unit32: problems.append("%d 32bit_unit_tests compile commands" % unit32)
for t in ("HostedFirmware", "FirmwareAudioEngine", "FirmwareMainLoop", "HostCommon", "HostInstrumentProfile",
          "HostEngineProfile", "HostHeadlessProfile", "ParameterTests", "HeadlessTests"):
    if not of(t): problems.append("%s has no compile commands" % t)
    n = flagged("-m32", of(t))
    if m32 and n != len(of(t)): problems.append("%d of %d %s compile commands have -m32" % (n, len(of(t)), t))
if not m32 and flagged("-m32", db): problems.append("%d compile commands have -m32" % flagged("-m32", db))
fw = files("HostedFirmware")
for f in ("supersaw.cpp", "unbuilt_arm.cpp", "live_pitch_shifter_play_head.cpp"):
    if a9 and f not in fw: problems.append("%s is not built" % f)
    if not a9 and f in fw: problems.append("%s is built" % f)
if a9 and "chainload.cpp" in fw: problems.append("chainload.cpp is built")
if not a9 and fw and "chainload.cpp" not in fw: problems.append("chainload.cpp is not built")
n = flagged("-mcpu=cortex-a9", of("HostedFirmware"))
if a9 and n != len(of("HostedFirmware")):
    problems.append("%d of %d HostedFirmware compile commands have -mcpu=cortex-a9" % (n, len(of("HostedFirmware"))))
if not a9 and flagged("-mcpu=cortex-a9", db):
    problems.append("%d compile commands have -mcpu=cortex-a9" % flagged("-mcpu=cortex-a9", db))
print(("FAIL %s: " % case + "; ".join(problems)) if problems else "PASS %s" % case)
sys.exit(1 if problems else 0)
PY
}

# toolchain <case> <processor> <C compiler> <C++ compiler> [extra lines]: a toolchain file, $OUT/<case>.cmake.
toolchain() {
  c=$1; p=$2; cc=$3; cxx=$4; shift 4
  printf 'set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR %s)\nset(CMAKE_C_COMPILER %s)\nset(CMAKE_CXX_COMPILER %s)\n' \
    "$p" "$cc" "$cxx" > "$OUT/$c.cmake"
  for line in "$@"; do echo "$line" >> "$OUT/$c.cmake"; done
}

configure x86_64 -DDELUGE_HOST_64BIT=ON && check x86_64 "x86_64, 64-bit pointers, A9 OFF, x86 ON"
configure x86_64-m32 && check x86_64-m32 "x86_64, 32-bit pointers, A9 OFF, x86 ON"
toolchain x86-named-aarch64 aarch64 "$(command -v gcc)" "$(command -v g++)"
configure x86-named-aarch64 -DDELUGE_HOST_64BIT=ON -DCMAKE_TOOLCHAIN_FILE="$OUT/x86-named-aarch64.cmake" &&
  check x86-named-aarch64 "aarch64, 64-bit pointers, A9 OFF, x86 ON"
toolchain aarch64 aarch64 "$(command -v clang)" "$(command -v clang++)" 'set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)' \
  'set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)' 'set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)'
configure aarch64 -DDELUGE_HOST_64BIT=ON -DCMAKE_TOOLCHAIN_FILE="$OUT/aarch64.cmake" &&
  check aarch64 "aarch64, 64-bit pointers, A9 OFF, x86 OFF"
refused aarch64-no-64bit -DCMAKE_TOOLCHAIN_FILE="$OUT/aarch64.cmake"
configure_cross armhf /src/cross/armhf.cmake && check armhf "armv7l, 32-bit pointers, A9 ON, x86 OFF"
# cross/armhf.cmake with the processor named as a native armhf container on the UNO Q names it.
sed 's/^set(CMAKE_SYSTEM_PROCESSOR .*/set(CMAKE_SYSTEM_PROCESSOR aarch64)/' cross/armhf.cmake > "$OUT/armhf-named-aarch64.cmake"
configure_cross armhf-named-aarch64 "/src/${OUT#$REPO/}/armhf-named-aarch64.cmake" &&
  check armhf-named-aarch64 "aarch64, 32-bit pointers, A9 ON, x86 OFF"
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
