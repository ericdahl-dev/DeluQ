# Sourced, not run: where the board is, and the sound card the run scripts default to. This repo is public, so the board's
# address and user name are never written here.
# BOARD (user@host): the environment, else the first line of ~/.config/deluq/board (keep it out of the repo, mode 600).
# HEADLESS_AUDIO: the sound card, default auto (any USB interface), as the engine service has it (hdmi-kiosk-board.sh).
# Checked by board-scripts-test.sh.
if [ -z "${BOARD:-}" ] && [ -r "$HOME/.config/deluq/board" ]; then
	IFS= read -r BOARD < "$HOME/.config/deluq/board" || true
fi
if [ -z "${BOARD:-}" ]; then
	echo "BOARD isn't set: put the board as user@host in the environment (BOARD=user@host), or on one line in ~/.config/deluq/board" >&2
	exit 1
fi
: "${HEADLESS_AUDIO:=auto}"
