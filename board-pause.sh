# Sourced, not run: the engine service steps aside while a run script holds the board (Dex p4g1abf1). ADR 0008's
# deluq-engine.service plays HeadlessPlayback at boot, 300 s at a time under the board's lock (~/deluge-run/.board.lock),
# so a run script waiting for the lock waited up to 5 minutes. headless-run.sh, suites-run.sh, engine-run.sh and
# spike-run.sh call board_pause just before they take the board: if the service is active (or activating, in the 5 s
# between two of its runs) it is stopped, and started again when the script ends, however it ends: done, failed
# (set -e), or stopped with Ctrl-C (INT), TERM or HUP. A service that wasn't active, or isn't installed, is left as it
# is. The stop waits for the engine to let go of the lock; a run still holding it afterward (a Ctrl-C ends the ssh, not
# always the run on the board) keeps it until it ends, and the service's flock waits for that.
# Needs sudo without a password on the board for systemctl (sudo -n: without it, the run waits for the lock as before).
# Checked by board-scripts-test.sh.
BOARD_PAUSE_HOST=arduino@192.168.3.74
BOARD_PAUSE_UNIT=deluq-engine
board_paused=0

# board_resume: the service started again, if board_pause stopped it. The EXIT trap; the script's exit status stays.
board_resume() {
	[ "$board_paused" = 1 ] || return 0
	board_paused=0
	if ssh -n $BOARD_PAUSE_HOST "sudo -n systemctl start $BOARD_PAUSE_UNIT"; then
		echo "started $BOARD_PAUSE_UNIT again on the board" >&2
	else
		echo "couldn't start $BOARD_PAUSE_UNIT again: ssh $BOARD_PAUSE_HOST sudo systemctl start $BOARD_PAUSE_UNIT" >&2
	fi
}

# board_pause: stops the service if it is active, and sets the traps that start it again.
board_pause() {
	trap board_resume EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM
	trap 'exit 129' HUP
	said=$(ssh -n $BOARD_PAUSE_HOST "case \$(systemctl is-active $BOARD_PAUSE_UNIT 2> /dev/null) in active|activating)
		sudo -n systemctl stop $BOARD_PAUSE_UNIT && echo stopped || echo \"couldn't stop $BOARD_PAUSE_UNIT (sudo -n)\" ;; esac") ||
		said="couldn't ask the board whether $BOARD_PAUSE_UNIT is active"
	case "$said" in
	stopped)
		board_paused=1
		echo "stopped $BOARD_PAUSE_UNIT on the board for this run; it starts again when the run ends" >&2
		;;
	?*) echo "$said: waiting for the board's lock as before" >&2 ;;
	esac
}
