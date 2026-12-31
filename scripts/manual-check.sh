#!/bin/sh
# The manual check: a pull request that changes what Eric can see or do on DeluQ updates docs/manual.md in the same
# pull request, or says why not in its body, on a line of its own: "no manual change: <reason>" (CLAUDE.md, "The
# user manual").
# Input: the pull request's changed files, one a line, on stdin; its body in PR_BODY (an env var, never inlined into
# the shell). Exit 0 passes, 1 fails and names the user-facing files that changed.
# Usage: git diff --no-renames --name-only BASE...HEAD | PR_BODY=... sh scripts/manual-check.sh
# Tests: scripts/manual-check-test.sh.

# user_facing <path>: whether a change to this file can change what Eric sees or does. The one list of user-facing
# files; keep it here, and say why beside each entry.
#   deluge/tests/unit/surface/          the surface: the Push 2 mapping (surface_core, surface_mapping), note repeat's
#                                       page, the Push screen, the HDMI mirror, dashboard and kiosk
#   deluge/tests/unit/firmware/note_repeat*      note repeat's timing and recording
#   deluge/tests/unit/firmware/front_panel*      how a Push press, release or turn reaches the firmware
#   deluge/tests/unit/firmware/scroll_command*   how Page Left/Right and the arrows scroll the view, and their LEDs
#   deluge/tests/unit/firmware/command*, mix_command*   what the Push asks of the engine beyond the Deluge's own controls,
#                                       when it is done, and the Mix page's volumes
#   deluge/tests/unit/firmware/touch_strip*      how the touch strip bends in Note view, and where its LEDs say the rows are
#   deluge/tests/unit/firmware/popup_*           the firmware's popup text, for the Push screen and HDMI
#   deluge/tests/unit/firmware/engine_status*    the song, tempo and position the HDMI dashboard shows
#   deluge/tests/unit/firmware/output_meters*    the HDMI dashboard's track meters
#   deluge/tests/unit/firmware/master_record*    the WAV take: what is recorded, the file's format, name and folder
#   deluge/tests/unit/firmware/free_room*        the room left for WAV takes: when it is low, and when a take stops for it
#   deluge/tests/unit/firmware/host_flash*       the Deluge's saved settings: their file, and what a damaged one does
#   hdmi-kiosk.sh, hdmi-kiosk-board.sh  the board's boot, the kiosk session and deluq-engine.service (its unit file is
#                                       written by hdmi-kiosk-board.sh: there is no separate service file)
#   scripts/card-swap.py                what a deploy keeps of the files on the card, and the way back
#   scripts/card-settings.py            what a deploy keeps of the settings on the card
#   scripts/card-pace.py                how gently a deploy copies the card while the engine plays
#   board-tuning.sh                     the board's tuning (deluq-tuning.service): the cores' clock, which the engine's
#                                       load and lateness on its status line follow
#   board-setup.sh                      the board set up only for DeluQ: its Wi-Fi, its timers, how it is updated
#   deluge/patches/                     the engine patch series, which changes the firmware's own behavior (a change
#                                       to deluge/src always comes with one; docs/patches/ is parked, not applied)
#   deluge/tests/unit/headless/card/    the card image: the song the engine plays
#   deluge/tests/unit/firmware/host_usb_midi*, headless/usb_midi_link*   USB MIDI out and in: what reaches the board's
#                                       USB MIDI ports (the Midihub) and the engine from them, and when (the surface
#                                       folder has its ports and names)
#   share-board.sh, deluge/tests/unit/share_sync/, firmware/share_sync*   the shared folder on the network (Samba) and
#                                       what the engine copies between it and the card, and when
#   deluge/tests/unit/headless/deluq_*, sound_card_keeper*   the engine service's program (deluq) and the DeluQ
#                                       instance it runs: how long it plays, what it does with no sound card, what
#                                       it logs
#   scripts/bounce.sh, deluge/tests/unit/bounce/, firmware/host_audio_offline*   the offline bounce: its command, the
#                                       WAV it writes, how long it is, and what it leaves the live engine
#   deluge/tests/unit/firmware/*_command_engine.*   what each kind of command does to the firmware (hosted controls, drum keys,
#                                       browse, delete and duplicate, quantize, Master, HAZE, song and share controls)
#   deluge/tests/unit/firmware/song_compressor_engine*, track_outputs*, freeze_wait*, song_loads*, load_question*   the
#                                       song compressor, the tracks' outputs, a track frozen while a song waits, what is
#                                       forgotten across a load, and the question a load asks
#   deluge/tests/unit/firmware/host_audio_alsa*   which sound card the engine plays through and how
#   deluge/hosted/*.cpp, *.h, *.c, *.cc  the hosted engines (FM1-8P, DRUM, RXL, MINI, 303, M24, HAZE): their sounds, knob
#                                       names and presets (not their notes, scripts, tests and the vendored FM1-8P's docs)
# Not user-facing: unit tests (*_tests.cpp, *-test.sh, *_test.py), build files (CMakeLists.txt), CI (.github/), ADRs
# and research (docs/adr/, docs/research/), and the rest of the host layer and the scripts, which change how DeluQ is
# built or run by a developer, not what a player sees.
user_facing() {
	case $1 in
	*_tests.cpp | *-test.sh | *_test.py | */CMakeLists.txt) return 1 ;;
	deluge/tests/unit/surface/*) return 0 ;;
	deluge/tests/unit/firmware/note_repeat* | deluge/tests/unit/firmware/front_panel*) return 0 ;;
	deluge/hosted/fm1-8p/tests/* | deluge/hosted/fm1-8p/docs/* | deluge/hosted/fm1-8p/tools/* | deluge/hosted/fm1-8p/firmware/* | deluge/hosted/gate/*) return 1 ;;
	deluge/hosted/*.cpp | deluge/hosted/*.h | deluge/hosted/*.c | deluge/hosted/*.cc) return 0 ;;
	deluge/tests/unit/firmware/*_command_engine.* | deluge/tests/unit/firmware/song_compressor_engine*) return 0 ;;
	deluge/tests/unit/firmware/track_outputs* | deluge/tests/unit/firmware/freeze_wait*) return 0 ;;
	deluge/tests/unit/firmware/song_loads* | deluge/tests/unit/firmware/load_question* | deluge/tests/unit/firmware/host_audio_alsa*) return 0 ;;
	deluge/tests/unit/firmware/scroll_command* | deluge/tests/unit/firmware/touch_strip*) return 0 ;;
	deluge/tests/unit/firmware/command* | deluge/tests/unit/firmware/mix_command*) return 0 ;;
	deluge/tests/unit/firmware/popup_* | deluge/tests/unit/firmware/engine_status*) return 0 ;;
	deluge/tests/unit/firmware/output_meters*) return 0 ;;
	deluge/tests/unit/firmware/master_record*) return 0 ;;
	deluge/tests/unit/firmware/free_room*) return 0 ;;
	deluge/tests/unit/firmware/host_flash*) return 0 ;;
	deluge/tests/unit/firmware/host_usb_midi* | deluge/tests/unit/headless/usb_midi_link*) return 0 ;;
	hdmi-kiosk.sh | hdmi-kiosk-board.sh | board-tuning.sh | board-setup.sh | scripts/card-settings.py | scripts/card-swap.py | scripts/card-pace.py) return 0 ;;
	deluge/patches/*) return 0 ;;
	deluge/tests/unit/headless/card/*) return 0 ;;
	share-board.sh | deluge/tests/unit/share_sync/* | deluge/tests/unit/firmware/share_sync*) return 0 ;;
	deluge/tests/unit/headless/deluq_* | deluge/tests/unit/headless/sound_card_keeper*) return 0 ;;
	scripts/bounce.sh | deluge/tests/unit/bounce/* | deluge/tests/unit/firmware/host_audio_offline*) return 0 ;;
	esac
	return 1
}

files=$(cat)
if printf '%s\n' "$files" | grep -qx 'docs/manual.md'; then
	echo "manual check: docs/manual.md changed"
	exit 0
fi
changed=$(printf '%s\n' "$files" | while IFS= read -r f; do [ -n "$f" ] && user_facing "$f" && echo "$f"; done)
if [ -z "$changed" ]; then
	echo "manual check: no user-facing files changed"
	exit 0
fi
# The body's reason: a line that is "no manual change: <reason>" (any case, CR line ends dropped), with a reason that
# isn't blank or the pull request template's own placeholder.
reason=$(printf '%s\n' "${PR_BODY-}" | tr -d '\r' |
	sed -n 's/^[[:space:]]*[Nn][Oo] [Mm][Aa][Nn][Uu][Aa][Ll] [Cc][Hh][Aa][Nn][Gg][Ee]:[[:space:]]*//p' |
	sed 's/[[:space:]]*$//' | grep -v -x -e '' -e '<reason>' | head -n 1)
if [ -n "$reason" ]; then
	echo "manual check: no manual change: $reason"
	exit 0
fi
echo "manual check: these change what Eric can see or do, and docs/manual.md didn't change:"
printf '%s\n' "$changed" | sed 's/^/  /'
echo "Update docs/manual.md in this pull request, or add a line to its body: no manual change: <why>"
exit 1
