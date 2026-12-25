# Sourced, not run: the engine service steps aside while a run script holds the board (Dex p4g1abf1). ADR 0008's
# deluq-engine.service holds the board's lock (~/deluge-run/.board.lock) for as long as it runs: until it is stopped,
# since drxaap06 (it was 300 s at a time, so a run script waiting for the lock waited up to 5 minutes). headless-run.sh, suites-run.sh, engine-run.sh and
# spike-run.sh call board_pause just before they take the board: if the service is active (or activating, in the 5 s
# before systemd starts it again) it is stopped, and started again when the script ends, however it ends: done, failed
# (set -e), or stopped with Ctrl-C (INT), TERM or HUP. A service that wasn't active, or isn't installed, is left as it
# is. The stop waits for the engine to let go of the lock.
# Needs sudo without a password on the board for systemctl (sudo -n: without it, the run waits for the lock as before).
# Checked by board-scripts-test.sh.
BOARD_PAUSE_HOST=arduino@192.168.3.74
BOARD_PAUSE_UNIT=deluq-engine
board_paused=0

# BOARD_RUN_GUARD (Dex kes4doxa): a Ctrl-C, or a dropped connection, ends the ssh but not the run on the board, which
# kept the board's lock until it ended (HEADLESS_TIMEOUT, 150 s), so the service only got the board back then. Each run
# script puts this in front of its command for the board and runs the part that takes the lock as
#   board_run_guard flock ~/deluge-run/.board.lock ...
# It runs that in a session of its own (setsid), its input passed on, and waits for it, exiting with its status. A
# watcher checks every second that the ssh session's process (the remote shell's parent, $PPID) is still there; when it
# is gone, every process in that session gets TERM, and KILL if it is still there 60 s later (pkill -s: the session, not
# the process group, since timeout puts itself and the test in a group of its own). Most runs end at once, and the lock is
# free for the service board_resume starts again; bench-board.sh takes 10 s and more to put the board back as it was. The
# watcher's output goes nowhere, so it never keeps the ssh open.
BOARD_RUN_GUARD='board_run_guard() { _bp=$PPID; exec 3<&0; setsid "$@" 0<&3 3<&- & _bc=$!; exec 3<&-; '\
'( while [ -d /proc/$_bp ]; do sleep 1; done; pkill -TERM -s $_bc; _bi=0; while [ $_bi -lt 60 ] && pkill -0 -s $_bc; do sleep 1; _bi=$((_bi + 1)); done; pkill -KILL -s $_bc ) < /dev/null > /dev/null 2>&1 & '\
'_bw=$!; wait $_bc; _br=$?; kill $_bw 2> /dev/null; return $_br; }; '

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
