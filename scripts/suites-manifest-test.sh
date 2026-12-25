#!/bin/sh
# Checks suites.txt, the list of test executables that suites-run.sh, suites-board.sh and scripts/pc-suites.sh read:
# - every line has five columns, with a board column of pure, special or - and a pc column of run, build or -;
# - every add_executable in deluge/tests's CMake files is in the manifest (as a ninja target) or listed below as
#   deliberately left out, with the reason. A new test executable fails here until it is one line in suites.txt, or one
#   line here that says why not;
# - every executable left out below still exists in CMake, so the list can't go stale.
# Names built from a CMake variable (add_executable(${exe} ...)) can't be read here: VoiceBench and VoiceBenchTests are
# the ones, and are checked by the build.
# Needs only sh and awk. Usage: scripts/suites-manifest-test.sh
cd "$(dirname "$0")/.." || exit 1
failed=0
fail() { echo "FAIL $*"; failed=1; }

# The executables the scripts deliberately don't build as suites: name, then why.
LEFT_OUT='
MemoryManagerTests   its own CMake project (deluge/tests/32bit_unit_tests), built by upstream'"'"'s own test flow
SmallPointerTests    its own CMake project (deluge/tests/32bit_unit_tests), built by upstream'"'"'s own test flow
UnitTests            upstream'"'"'s firmware unit tests (tests/unit), which link the whole firmware library
memmove_fuzz         a fuzzer, run by hand
cv_gate_driver_tests upstream'"'"'s driver tests, for hardware targets
oled_cv_driver_tests upstream'"'"'s driver tests, for hardware targets
oled_handshake_driver_tests upstream'"'"'s driver tests, for hardware targets
ThreadTests          run by scripts/thread-tests.sh
StarfieldPreview     a preview tool (tests/spec), not a test
RainfallPreview      a preview tool (tests/spec), not a test
VaWaveformRender     a preview tool (tests/spec), not a test
HdmiPageShot         EXCLUDE_FROM_ALL screenshot tool, built by scripts/hdmi-shot.sh
MixPageShot          EXCLUDE_FROM_ALL screenshot tool, built by scripts/hdmi-shot.sh
DevicePageShot       EXCLUDE_FROM_ALL screenshot tool, built by hand
HdmiKiosk            EXCLUDE_FROM_ALL, built for the board by hdmi-kiosk.sh
'
left_out=$(printf '%s\n' "$LEFT_OUT" | awk 'NF { print $1 }')

# Columns.
bad=$(awk '$1 !~ /^#/ && NF && !(NF == 5 && $4 ~ /^(pure|special|-)$/ && $5 ~ /^(run|build|-)$/) { print NR ": " $0 }' suites.txt)
[ -z "$bad" ] || fail "suites.txt lines that aren't five columns, with board pure|special|- and pc run|build|-: $bad"
dup=$(awk '$1 !~ /^#/ && NF { print $1 }' suites.txt | sort | uniq -d)
[ -z "$dup" ] || fail "suites.txt names twice: $dup"
targets=$(awk '$1 !~ /^#/ && NF { print $2 }' suites.txt)

# Every add_executable with a literal name.
found=$(find deluge/tests -name CMakeLists.txt -exec sed -nE 's/^[[:space:]]*add_executable\(([A-Za-z0-9_-]+)[[:space:]].*/\1/p; s/^[[:space:]]*add_executable\(([A-Za-z0-9_-]+)$/\1/p' {} + | sort -u)
[ -n "$found" ] || fail "found no add_executable in deluge/tests (this test's pattern is broken)"
for e in $found; do
	if printf '%s\n' $targets | grep -qxF "$e"; then continue; fi
	if printf '%s\n' $left_out | grep -qxF "$e"; then continue; fi
	fail "$e is built by CMake but is neither in suites.txt nor left out in scripts/suites-manifest-test.sh"
done
for e in $left_out; do
	printf '%s\n' $found | grep -qxF "$e" || fail "$e is listed as left out here but CMake has no add_executable for it"
	if printf '%s\n' $targets | grep -qxF "$e"; then fail "$e is both in suites.txt and left out here"; fi
done
[ $failed = 0 ] && echo "PASS suites.txt: $(printf '%s\n' $found | wc -w) CMake executables, $(printf '%s\n' $targets | wc -w) in the manifest, $(printf '%s\n' $left_out | wc -w) left out"
exit $failed
