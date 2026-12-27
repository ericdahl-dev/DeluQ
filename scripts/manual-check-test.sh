#!/bin/sh
# Checks manual-check.sh: a pull request whose changed files (one a line, on stdin) include user-facing behavior fails
# unless docs/manual.md changed too, or its body (PR_BODY) has a line "no manual change: <reason>".
# Needs only sh.
# Usage: scripts/manual-check-test.sh
cd "$(dirname "$0")" || exit 1
CHECK=$PWD/manual-check.sh
failed=0

# expect <pass|fail> <name> <PR body> <changed files, one a line>
expect() {
	want=$1 name=$2 body=$3 files=$4
	if printf '%s\n' "$files" | PR_BODY=$body sh "$CHECK" > /dev/null 2>&1; then got=pass; else got=fail; fi
	if [ "$got" = "$want" ]; then
		echo "ok: $name"
	else
		echo "FAIL: $name (wanted $want, got $got)"
		failed=1
	fi
}

expect fail "a surface change without the manual" "" "deluge/tests/unit/surface/surface_core.cpp"
expect pass "a surface change with the manual" "" "deluge/tests/unit/surface/surface_core.cpp
docs/manual.md"
expect pass "only unit tests, CI, ADRs and research" "" "deluge/tests/unit/surface/surface_tests.cpp
deluge/tests/unit/surface/note_repeat_page_tests.cpp
deluge/tests/unit/surface/CMakeLists.txt
.github/workflows/pc-suites.yml
docs/adr/0009-firmware-thread-priority.md
docs/research/fm1-engines-as-soft-synths.md
hdmi-kiosk-board-test.sh
board-tuning-test.sh
board-setup-test.sh
scripts/pc-suites.sh
README.md"
expect pass "no files at all" "" ""
for f in deluge/tests/unit/firmware/note_repeat.cpp deluge/tests/unit/firmware/note_repeat_engine.h \
	deluge/tests/unit/firmware/front_panel.cpp deluge/tests/unit/firmware/popup_text.h \
	deluge/tests/unit/firmware/scroll_command.h deluge/tests/unit/firmware/scroll_command_engine.cpp \
	deluge/tests/unit/firmware/touch_strip_command.h deluge/tests/unit/firmware/touch_strip_engine.cpp \
	deluge/tests/unit/firmware/command.h deluge/tests/unit/firmware/command_path_engine.cpp \
	deluge/tests/unit/firmware/mix_command_engine.cpp \
	deluge/tests/unit/firmware/engine_status.cpp deluge/tests/unit/firmware/output_meters.cpp \
	hdmi-kiosk.sh hdmi-kiosk-board.sh scripts/card-settings.py scripts/card-swap.py scripts/card-pace.py board-tuning.sh board-setup.sh deluge/patches/series deluge/patches/0007-output-meters.patch \
	deluge/tests/unit/headless/card/SONGS/HEADLESS.XML deluge/tests/unit/headless/deluq_instance.cpp \
	deluge/tests/unit/headless/deluq_main.cpp deluge/tests/unit/headless/sound_card_keeper.h \
	deluge/tests/unit/firmware/host_usb_midi.cpp deluge/tests/unit/headless/usb_midi_link.cpp \
	share-board.sh deluge/tests/unit/share_sync/share_sync.cpp deluge/tests/unit/firmware/share_sync_engine.cpp \
	scripts/bounce.sh deluge/tests/unit/bounce/bounce.cpp deluge/tests/unit/firmware/host_audio_offline.cpp; do
	expect fail "$f without the manual" "" "$f"
done
# The command engines (each has an act(): what a command does to the firmware), the hosted synths, and what a load, a take,
# the outputs and the sound card decide, found 2026-12-26 to pass unasked (Dex fcf8cb8r). A file for each kind, each
# engine that was then on the list of the archaeologist's, and HAZE's.
for f in deluge/hosted/drum/drum_hosted.cpp deluge/hosted/m24/m24_labels.h deluge/hosted/rxl/rxl_hosted.cpp \
	deluge/hosted/mini/mini_hosted.cpp deluge/hosted/bass303/bass303_hosted.cpp deluge/hosted/fm18p_hosted.cpp \
	deluge/hosted/haze/haze.cpp deluge/hosted/haze/haze_values.cpp deluge/hosted/hosted_maps.h deluge/hosted/control_text.h \
	deluge/tests/unit/firmware/hosted_command_engine.cpp deluge/tests/unit/firmware/drum_command_engine.cpp \
	deluge/tests/unit/firmware/browse_command_engine.cpp deluge/tests/unit/firmware/clip_command_engine.cpp \
	deluge/tests/unit/firmware/quantize_command_engine.cpp deluge/tests/unit/firmware/master_command_engine.cpp \
	deluge/tests/unit/firmware/haze_command_engine.cpp deluge/tests/unit/firmware/haze_command_engine.h \
	deluge/tests/unit/firmware/song_compressor_engine.cpp deluge/tests/unit/firmware/track_outputs.cpp \
	deluge/tests/unit/firmware/freeze_wait.cpp deluge/tests/unit/firmware/song_loads.cpp \
	deluge/tests/unit/firmware/load_question.cpp deluge/tests/unit/firmware/host_audio_alsa.cpp; do
	expect fail "$f without the manual" "" "$f"
done
expect pass "the hosted engines' notes, scripts and own tests" "" "deluge/hosted/README.md
deluge/hosted/haze/PIN.md
deluge/hosted/haze/run.sh
deluge/hosted/haze/armhf.sh
deluge/hosted/drum/drum_tests.cpp
deluge/hosted/m24/make-models.py
deluge/hosted/fm1-8p/tests/vectors/records.txt
deluge/hosted/fm1-8p/docs/engine.md"
expect pass "other host layer files"  "" "deluge/tests/unit/firmware/host_time.cpp
deluge/tests/unit/headless/note_repeat_tests.cpp
deluge/tests/unit/headless/deluq_instance_tests.cpp
docs/patches/0001-d_string-refcount-4-bytes-on-64-bit.patch"
S=deluge/tests/unit/surface/surface_core.cpp
expect pass "the body says why, on a line of its own" "Fixes a race.

no manual change: internal refactor, nothing a player sees" "$S"
expect pass "the body says why, with CRLF line ends, as GitHub sends them" "$(printf 'Fixes a race.\r\nNo manual change: refactor only\r\n')" "$S"
expect fail "the line with no reason" "no manual change:" "$S"
expect fail "the line with only spaces for a reason" "no manual change:   " "$S"
expect fail "the template's placeholder left as it is" "no manual change: <reason>" "$S"
expect fail "the words inside another line, such as the template's checkbox" \
	"- [ ] docs/manual.md updated, or a line no manual change: why" "$S"
expect fail "the phrase quoted in prose" "I wrote no manual change: here" "$S"

[ $failed = 0 ] && echo "manual-check-test: all passed" || echo "manual-check-test: FAILED"
exit $failed
