#!/bin/sh
# Configure deluge/tests for each kind of host, without compiling, and check the host it decided on ("-- Deluge host:"
# in the configure log: processor, pointer bits, A9, x86) and its compile database (compile_commands.json): -m32 and
# the allocator's 32bit_unit_tests (which link with -m32) only on the -m32 build, in the firmware's libraries, the common
# host library, the host profiles and the test executables alike; the firmware's ARM-only sources (supersaw.cpp,
# unbuilt_arm.cpp, live_pitch_shifter_play_head.cpp in place of chainload.cpp) and -mcpu=cortex-a9 only on the A9; the
# spec's SSE float math (va_part_spec.cpp) only on an x86 compiler.
#   x86_64    an x86-64 gcc (in deluge-host), 64-bit (-DDELUGE_HOST_64BIT=ON).
#   x86_64-m32  that gcc as CI builds with it (no options): 32-bit, -m32.
#   x86-named-aarch64  the processor name only: that x86-64 gcc, 64-bit, with the processor named aarch64. Still
#             x86: the architecture is asked of the compiler.
#   aarch64   a 64-bit ARM compiler: clang (in deluge-host) with --target=aarch64-linux-gnu, 64-bit. There's no
#             aarch64 sysroot, so CMake's checks compile without linking (CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY).
#             Not the A9, not x86.
#   aarch64-no-64bit  the same compiler with no options: refused at configure. Only an x86 compiler has -m32, so a
#             64-bit compiler of any other kind must be told -DDELUGE_HOST_64BIT=ON.
#   armhf     the UNO Q's cross build on the devvm (cross/armhf.cmake, arm-linux-gnueabihf gcc in deluge-cross): the A9.
#   armhf-named-aarch64  the same 32-bit ARM compiler, on a processor named aarch64, as a native armhf container on
#             the UNO Q's 64-bit kernel names it: still the A9.
#   armhf-native  with BOARD set (e.g. BOARD=arduino@192.168.3.74): the decision alone (host_architecture.cmake),
#             configured natively on the UNO Q in deluge-armhf, whose processor is named aarch64: the A9, 32-bit. Two
#             small files are copied to ~/deluge-run/arch-check there, and removed after, under the board's lock
#             (~/deluge-run/.board.lock: the board is shared). This case still needs deluge-armhf: the board runs
#             armhf executables directly but has no armhf compiler (gcc-arm-linux-gnueabihf would be about 124 MB on
#             its nearly full root).
# Run from omarchy-black. Every configure and check runs on the devvm (ssh devvm-deluge-port-spike, which sees this repo
# at the same path), in Docker: deluge-host (cross/Dockerfile.host) and deluge-cross (cross/Dockerfile); only
# armhf-native runs on the board, which the devvm can't reach. FetchContent stays offline, with the sources in
# deluge/build-cross/_deps.
# Usage: ./host-config-check.sh [build folder under this repo, default deluge/build-config-check]
# Env: BOARD (unset: no armhf-native case), HOST_IMAGE (the devvm image for the PC-side hosts, default deluge-host)
set -u
cd "$(dirname "$0")"
REPO=$PWD
OUT=$(realpath -m "${1:-$REPO/deluge/build-config-check}")
case "$OUT" in "$REPO"/*) ;; *) echo "The build folder must be under $REPO, which the devvm shares"; exit 2 ;; esac
REL=${OUT#$REPO/}
DEVVM=devvm-deluge-port-spike
HOST_IMAGE=${HOST_IMAGE:-deluge-host}
# The PC-side cases need $HOST_IMAGE on the devvm; the docker runs never pull, so stop here if it isn't built.
ssh $DEVVM "docker image inspect $HOST_IMAGE" > /dev/null 2>&1 || {
  echo "build $HOST_IMAGE first: ssh $DEVVM 'cd $REPO && docker build -t $HOST_IMAGE -f cross/Dockerfile.host cross'"
  exit 2
}
mkdir -p "$OUT"
deps() { for n in argon simde cpputest etl cppspec argparse cxx-prettyprint; do printf ' %s' "-DFETCHCONTENT_SOURCE_DIR_$(echo $n | tr a-z A-Z)=$1/$n-src"; done; }
OPTS="-DDELUGE_HOST_AUDIO_ENGINE=ON -DDELUGE_HOST_MAIN_LOOP=ON -DFETCHCONTENT_FULLY_DISCONNECTED=ON"
failed=0

# devvm <image> <command>: run a command on the devvm in a container of <image>, this repo at /src, stdin passed in.
devvm() {
  img=$1; shift
  ssh $DEVVM "cd $REPO && docker run --rm -i --pull never -u \$(id -u):\$(id -g) -e HOME=/tmp -e TZ=America/New_York -v \$PWD:/src -w /src $img $*"
}

# cmake_in <image> <case> [cmake args]: a fresh configure of deluge/tests into $OUT/<case>, on the devvm in <image>; its
# output in $OUT/<case>.log.
cmake_in() {
  img=$1; c=$2; shift 2
  rm -rf "$OUT/$c"
  devvm $img cmake -S deluge/tests -B "/src/$REL/$c" -G Ninja $OPTS $(deps /src/deluge/build-cross/_deps) "$@" \
    > "$OUT/$c.log" 2>&1
}

# configure <case> [cmake args]: in deluge-host (cross/Dockerfile.host): gcc, g++ and clang for this x86-64 host.
configure() {
  c=$1
  cmake_in $HOST_IMAGE "$@" ||
    { echo "FAIL $c: configure failed ($OUT/$c.log)"; grep -m5 "Error" "$OUT/$c.log"; failed=1; return 1; }
}

# configure_cross <case> <toolchain file in the container>: in deluge-cross, the arm-linux-gnueabihf gcc.
configure_cross() {
  c=$1
  cmake_in deluge-cross "$c" -DCMAKE_TOOLCHAIN_FILE="$2" ||
    { echo "FAIL $c: configure failed ($OUT/$c.log)"; grep -m5 "Error" "$OUT/$c.log"; failed=1; return 1; }
}

# refused <case> [cmake args]: a configure in deluge-host that must stop, telling the user to set
# -DDELUGE_HOST_64BIT=ON.
refused() {
  c=$1
  if cmake_in $HOST_IMAGE "$@"; then
    echo "FAIL $c: configured: $(sed -n 's/^-- Deluge host: //p' "$OUT/$c.log"), $(grep -c -- ' -m32 ' "$OUT/$c/compile_commands.json") compile commands with -m32"
    failed=1
  elif grep -q -- "-DDELUGE_HOST_64BIT=ON" "$OUT/$c.log"; then echo "PASS $c"
  else echo "FAIL $c: configure failed, but not asking for -DDELUGE_HOST_64BIT=ON ($OUT/$c.log)"; failed=1; fi
}

# check <case> <expected "-- Deluge host:" line, after the colon>: the host it decided on, and the compile database's
# checks for that host.
check() {
  devvm $HOST_IMAGE python3 -I - "/src/$REL/$1" "$1" "/src/$REL/$1.log" "'$2'" <<'PY' || failed=1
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

# toolchain <case> <processor> <C compiler> <C++ compiler> [extra lines]: a toolchain file, $OUT/<case>.cmake, naming
# compilers in deluge-host.
toolchain() {
  c=$1; p=$2; cc=$3; cxx=$4; shift 4
  printf 'set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR %s)\nset(CMAKE_C_COMPILER %s)\nset(CMAKE_CXX_COMPILER %s)\n' \
    "$p" "$cc" "$cxx" > "$OUT/$c.cmake"
  for line in "$@"; do echo "$line" >> "$OUT/$c.cmake"; done
}

configure x86_64 -DDELUGE_HOST_64BIT=ON && check x86_64 "x86_64, 64-bit pointers, A9 OFF, x86 ON"
configure x86_64-m32 && check x86_64-m32 "x86_64, 32-bit pointers, A9 OFF, x86 ON"
toolchain x86-named-aarch64 aarch64 gcc g++
configure x86-named-aarch64 -DDELUGE_HOST_64BIT=ON -DCMAKE_TOOLCHAIN_FILE="/src/$REL/x86-named-aarch64.cmake" &&
  check x86-named-aarch64 "aarch64, 64-bit pointers, A9 OFF, x86 ON"
toolchain aarch64 aarch64 clang clang++ 'set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)' \
  'set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)' 'set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)'
configure aarch64 -DDELUGE_HOST_64BIT=ON -DCMAKE_TOOLCHAIN_FILE="/src/$REL/aarch64.cmake" &&
  check aarch64 "aarch64, 64-bit pointers, A9 OFF, x86 OFF"
refused aarch64-no-64bit -DCMAKE_TOOLCHAIN_FILE="/src/$REL/aarch64.cmake"
configure_cross armhf /src/cross/armhf.cmake && check armhf "armv7l, 32-bit pointers, A9 ON, x86 OFF"
# cross/armhf.cmake with the processor named as a native armhf container on the UNO Q names it.
sed 's/^set(CMAKE_SYSTEM_PROCESSOR .*/set(CMAKE_SYSTEM_PROCESSOR aarch64)/' cross/armhf.cmake > "$OUT/armhf-named-aarch64.cmake"
configure_cross armhf-named-aarch64 "/src/$REL/armhf-named-aarch64.cmake" &&
  check armhf-named-aarch64 "aarch64, 32-bit pointers, A9 ON, x86 OFF"
# board_native: the decision alone, configured in deluge-armhf on the board, which names its processor aarch64. The board
# is shared: everything there (the copy, the configure, the clean-up) runs under its lock, ~/deluge-run/.board.lock.
board_native() {
  c=armhf-native; d=deluge-run/arch-check
  mkdir -p "$OUT/$c-files"
  printf 'cmake_minimum_required(VERSION 3.24)\nproject(HostArchitecture C)\noption(DELUGE_HOST_64BIT "" OFF)\ninclude(${CMAKE_CURRENT_LIST_DIR}/host_architecture.cmake)\n' > "$OUT/$c-files/CMakeLists.txt"
  cp deluge/tests/host_architecture.cmake "$OUT/$c-files/"
  # Say so before waiting for the lock: the board command's output goes to the log, so this check runs on its own.
  ssh $BOARD 'flock -n ~/deluge-run/.board.lock true' || echo "waiting for the board's lock (~/deluge-run/.board.lock)" >&2
  tar -C "$OUT/$c-files" -cf - CMakeLists.txt host_architecture.cmake |
    ssh $BOARD "flock ~/deluge-run/.board.lock sh -c 'mkdir -p ~/$d && tar -C ~/$d -xf - &&
      docker run --rm --pull never -u 1000:1000 -e HOME=/tmp -v \$HOME/$d:/p deluge-armhf cmake -S /p -B /p/build; rc=\$?;
      rm -rf ~/$d/build && rm -f ~/$d/CMakeLists.txt ~/$d/host_architecture.cmake && rmdir ~/$d; exit \$rc'" \
    > "$OUT/$c.log" 2>&1
  rc=$?
  decided=$(sed -n 's/^-- Deluge host: //p' "$OUT/$c.log")
  if [ $rc = 0 ] && [ "$decided" = "aarch64, 32-bit pointers, A9 ON, x86 OFF" ]; then echo "PASS $c"
  else echo "FAIL $c: decided '${decided:-nothing}', not 'aarch64, 32-bit pointers, A9 ON, x86 OFF' (exit $rc, $OUT/$c.log)"; failed=1; fi
}
[ -n "${BOARD:-}" ] && board_native
exit $failed
