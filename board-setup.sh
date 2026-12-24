#!/bin/sh
# The board set up only for DeluQ (Dex 5zyydb78): what stalled the engine and isn't needed is turned off, each part on
# its own, each with its undo. Run by hand, once, on the board as its desktop user, who may use sudo; hdmi-kiosk.sh
# setup copies it to ~/deluq-kiosk and runs it. No service and no deploy ever runs it: tying the Wi-Fi makes it
# reconnect, which costs the engine underruns, and ssh over Wi-Fi may be the only way in.
#   all [minutes]          timers off, powersave off, then wifi tie. Parts already in place are left alone.
#   wifi tie [minutes]     ties the Wi-Fi to the access point it is on now. NetworkManager's background scan stalls the
#                          board for 2-3 ms every 306 s, and a profile tied to one access point (bssid) doesn't scan
#                          (nm-settings, 802-11-wireless.bssid). The profile in use is copied as deluq-tied, with the
#                          bssid and autoconnect priority 20; the one it was copied from stays as it is, as the spare.
#                          UNDOES ITSELF after that many minutes (5) unless "wifi confirm" comes over a new ssh connection:
#                          see "How the tie undoes itself" below.
#   wifi confirm           keeps the tie.
#   wifi undo              back on the spare, deluq-tied deleted.
#   powersave off|undo     Wi-Fi power saving off, if it is on: now (iw) and from now on (a NetworkManager drop-in).
#   timers off|undo        the timers that start work by themselves: apt-daily, apt-daily-upgrade, fwupd-refresh, man-db.
#   update [--with-kernel] updates the board's packages, on purpose, since the timers are off: says what it will do
#                          first, never installs or removes a package, keeps back the kernel, the boot loader, firmware
#                          and whatever rebuilds the boot image unless --with-kernel, leaves the timers as they were,
#                          and says if a restart is needed (it never restarts the board).
#   status                 what is in place.
# --dry-run before any of them: says what it would do and changes nothing.
#
# How the tie undoes itself. A systemd timer (deluq-wifi-undo, transient, on the monotonic clock, so it needs neither the
# ssh session nor the right time) is set before anything changes. The copied profile doesn't connect by itself until
# it is confirmed, so a restart or a power cut before then also ends on the spare. The switch runs in a service of its
# own 3 s after the command has ended, since it cuts the connection the command came over; if it can't connect, it
# goes back at once. Confirming needs an ssh connection that isn't the one that tied, to the board's Wi-Fi address: that
# shows the way in works. /run/deluq-setup/pending is the one sign of an unconfirmed tie, looked at under a lock.
#
# Docker, containerd, arduino-app-cli and arduino-router are left alone (the LED grid may need them).
# No network name, address, access point or password is printed or written outside NetworkManager's own profiles: nmcli's
# messages, which have them, are dropped, and what it returns is said instead.
# Its own files: /run/deluq-setup (gone at a restart), /var/lib/deluq-setup (what to put back) and the drop-in.
# Env (for board-setup-test.sh): SETUP_ROOT (default /), SETUP_SUDO (default sudo), SETUP_PAUSE (s between tries, 10).
export LC_ALL=C
ROOT=${SETUP_ROOT:-}
SUDO=${SETUP_SUDO-sudo}
RUN=$ROOT/run/deluq-setup
PENDING=$RUN/pending # line 1: the spare's UUID; line 2: which ssh connection tied (a checksum)
TIED=deluq-tied
PRIORITY=20
LIB=$ROOT/var/lib/deluq-setup # timers: those turned off here; holds: packages held during an update; update.log
LOG=$LIB/update.log
DROPIN=$ROOT/etc/NetworkManager/conf.d/zz-deluq-powersave.conf
MARK="Written by DeluQ's board-setup.sh powersave off; powersave undo deletes it."
TIMERS="apt-daily apt-daily-upgrade fwupd-refresh man-db"

say() { echo "$*"; }
err() { echo "$*" >&2; }
nm() { nmcli "$@" 2> /dev/null; }
nmq() { nmcli "$@" > /dev/null 2>&1; }

# wifi_iface: the connected Wi-Fi interface, or nothing.
wifi_iface() { nm -t -e no -f DEVICE,TYPE,STATE device | awk -F: '$2 == "wifi" && $3 == "connected" { print $1; exit }'; }

# ssh_key: which ssh connection this is: wifi-<checksum> to the board's Wi-Fi address, other-<checksum> to another
# address (a cable), none without ssh.
ssh_key() {
	[ -n "$SSH_CONNECTION" ] || { echo none; return; }
	sum=$(printf %s "$SSH_CONNECTION" | cksum | tr ' ' -)
	# shellcheck disable=SC2086
	set -- $SSH_CONNECTION
	to=${3%%%*}; to=${to#::ffff:}
	w=$(wifi_iface)
	if [ -n "$w" ] && ip -o addr show dev "$w" | awk '{ sub("/.*", "", $4); print $4 }' | grep -qxF "$to"; then
		echo "wifi-$sum"
	else
		echo "other-$sum"
	fi
}

# As root from here on, once: sudo logs each command it runs, and nmcli's would have the access point in them.
if [ "$1" != --root ]; then
	key=$(ssh_key)
	# shellcheck disable=SC2086
	exec $SUDO sh "$0" --root "$key" "$@"
fi
KEY=$2
shift 2
DRY=
if [ "$1" = --dry-run ]; then DRY=1; shift; fi

prop() { nm -g "$2" connection show uuid "$1"; }
active_uuid() { w=$(wifi_iface); [ -z "$w" ] || nm -g GENERAL.CON-UUID device show "$w"; }
wifi_uuids() { nm -t -e no -f UUID,TYPE connection show | awk -F: '$2 == "802-11-wireless" { print $1 }'; }
tied_uuid() { for u in $(wifi_uuids); do [ "$(prop "$u" connection.id)" != $TIED ] || { echo "$u"; return; }; done; }
# spare_uuid <tied uuid>: the profile to fall back on: the same network, not tied, connecting by itself, with a lower
# priority than deluq-tied's; of several, the one with the highest.
spare_uuid() {
	ssid=$(prop "$1" 802-11-wireless.ssid)
	for u in $(wifi_uuids); do
		p=$(prop "$u" connection.autoconnect-priority)
		if [ "$u" != "$1" ] && [ "$(prop "$u" 802-11-wireless.ssid)" = "$ssid" ] && [ -z "$(prop "$u" 802-11-wireless.bssid)" ] &&
			[ "$(prop "$u" connection.autoconnect)" = yes ] && [ "$p" -lt $PRIORITY ]; then
			echo "$p $u"
		fi
	done | sort -rn | awk 'NR == 1 { print $2 }'
}

nm_ready() {
	command -v nmcli > /dev/null && nmq general status && return 0
	err "Wi-Fi: NetworkManager isn't here or isn't running: nothing changed"
	return 1
}

# later <unit> <when> <mode>: this script's <mode> in a transient service after <when>, whatever happens to the ssh
# session. From a copy in /run, which a deploy can't replace meanwhile.
later() {
	systemd-run --quiet --collect --unit="$1" --on-active="$2" --timer-property=AccuracySec=1s \
		/bin/sh "$RUN/board-setup.sh" --root service "$3" 2> /dev/null
}
own_copy() { mkdir -p "$RUN" && chmod 700 "$RUN" && cp "$0" "$RUN/board-setup.sh"; }
# locked <seconds>: waits that long for the lock between confirm, the switch and the undo.
locked() { exec 9> "$RUN/lock" && flock -w "$1" 9; }

# in_place: deluq-tied is confirmed, in use, and has its spare.
in_place() {
	t=$(tied_uuid)
	[ -n "$t" ] && [ "$(active_uuid)" = "$t" ] && [ -n "$(prop "$t" 802-11-wireless.bssid)" ] &&
		[ "$(prop "$t" connection.autoconnect)" = yes ] && [ -n "$(spare_uuid "$t")" ]
}

minutes_ok() {
	case ${1:-5} in [2-9] | [1-5][0-9] | 60) return 0 ;; esac
	err "from 2 to 60 minutes to confirm the Wi-Fi in"
	return 2
}
wifi_tie() {
	mins=${1:-5}
	minutes_ok "$mins" || return 2
	nm_ready || return 1
	w=$(wifi_iface)
	[ -n "$w" ] || { say "Wi-Fi: not connected (a cable?): nothing to tie"; return 0; }
	if [ -f "$PENDING" ]; then
		err "Wi-Fi: a tie is waiting for \"wifi confirm\" already (or \"wifi undo\")"
		return 1
	fi
	if in_place; then say "Wi-Fi: tied to its access point already, with a spare: nothing changed"; return 0; fi
	spare=$(active_uuid)
	if [ "$(prop "$spare" connection.id)" = $TIED ]; then
		err "Wi-Fi: on $TIED, but it is half set up or has no spare profile to fall back on: nothing changed"
		return 1
	fi
	if [ -n "$(prop "$spare" 802-11-wireless.bssid)" ]; then
		say "Wi-Fi: tied already, by a profile this script didn't make: nothing changed"
		return 0
	fi
	if [ "$(prop "$spare" connection.autoconnect)" != yes ] || [ "$(prop "$spare" connection.autoconnect-priority)" -ge $PRIORITY ]; then
		err "Wi-Fi: the profile in use must connect by itself, with a priority below $PRIORITY, to be the spare: nothing changed"
		return 1
	fi
	# From the last scan's results: a new scan would stall the board.
	ap=$(nm -t -e no -f IN-USE,BSSID device wifi list ifname "$w" --rescan no | sed -n 's/^\*://p' | head -n 1)
	echo "$ap" | grep -qxiE '([0-9a-f]{2}:){5}[0-9a-f]{2}' || { err "Wi-Fi: can't tell which access point it is on: nothing changed"; return 1; }
	if [ -n "$DRY" ]; then
		say "Wi-Fi: would copy the profile in use as $TIED, tie it to the access point in use, switch to it (a"
		say "  reconnect: a few underruns), and undo that after $mins min unless \"wifi confirm\" comes"
		return 0
	fi
	# The undo first, then the changes.
	own_copy && printf '%s\n%s\n' "$spare" "$KEY" > "$PENDING" && later deluq-wifi-undo "${mins}min" _expire &&
		systemctl is-active --quiet deluq-wifi-undo.timer || { tie_failed "couldn't set the undo"; return 1; }
	old=$(tied_uuid) # not in use: from before the access point was replaced
	[ -z "$old" ] || nmq connection delete uuid "$old" || { tie_failed "couldn't delete the old $TIED"; return 1; }
	nmq connection clone uuid "$spare" $TIED && t=$(tied_uuid) && [ -n "$t" ] &&
		nmq connection modify uuid "$t" connection.autoconnect no connection.autoconnect-priority $PRIORITY \
			connection.autoconnect-retries 4 802-11-wireless.bssid "$ap" || { tie_failed "couldn't make $TIED"; return 1; }
	say "Wi-Fi: switching to $TIED in 3 s: this connection may drop. It undoes itself in $mins min unless you run, over a"
	say "  NEW ssh connection (ssh -o ControlPath=none): sh $0 wifi confirm"
	later deluq-wifi-switch 3 _switch || { tie_failed "couldn't start the switch"; return 1; }
}
# tie_failed <why>: before the switch: everything taken away again, the connection never touched.
tie_failed() {
	drop_tied
	clear_pending
	err "Wi-Fi: $1: undone, still on the profile it was on"
}
drop_tied() { t=$(tied_uuid); [ -z "$t" ] || nmq connection delete uuid "$t"; }
clear_pending() {
	rm -f "${RUN:?}/pending"
	systemctl stop deluq-wifi-undo.timer deluq-wifi-switch.timer 2> /dev/null
}

# The switch, from its own service. If it can't connect, back at once.
do_switch() {
	[ -f "$PENDING" ] || return 0
	locked 60
	[ -f "$PENDING" ] || return 0
	t=$(tied_uuid)
	if [ -n "$t" ] && nmq --wait 60 connection up uuid "$t"; then
		say "Wi-Fi: on $TIED, waiting to be confirmed"
	else
		err "Wi-Fi: couldn't connect with $TIED"
		roll_back
	fi
}
# The time to confirm is over (or "wifi undo" came first).
expire() {
	[ -f "$PENDING" ] || return 0
	# Goes on without the lock if it can't be had: nothing may stand in the undo's way.
	locked 90 || err "Wi-Fi: undoing without the lock"
	[ -f "$PENDING" ] || return 0
	say "Wi-Fi: not confirmed: undoing"
	roll_back
}
roll_back() {
	spare=$(sed -n 1p "$PENDING")
	if [ "$(active_uuid)" != "$spare" ]; then
		n=1
		until nmq --wait 60 connection up uuid "$spare"; do
			[ $n -lt 5 ] || break
			n=$((n + 1))
			sleep "${SETUP_PAUSE:-10}"
		done
	fi
	drop_tied
	clear_pending
	if [ -n "$(active_uuid)" ]; then
		say "Wi-Fi: back on the profile it was on"
	else
		# Starting afresh, NetworkManager forgets failed tries and takes the spare as soon as its network is in sight.
		err "Wi-Fi: not connected: restarting NetworkManager, which connects the spare by itself"
		systemctl restart NetworkManager
	fi
}

wifi_confirm() {
	nm_ready || return 1
	if [ ! -f "$PENDING" ]; then
		if in_place; then say "Wi-Fi: confirmed already"; return 0; fi
		err "Wi-Fi: no tie is waiting to be confirmed (was it undone?)"
		return 1
	fi
	case $KEY in
	none) err "Wi-Fi: confirm over ssh, without sudo in front: that is what shows the way in works"; return 1 ;;
	other-*) err "Wi-Fi: this ssh connection isn't to the board's Wi-Fi address: confirm over the Wi-Fi"; return 1 ;;
	esac
	was=$(sed -n 2p "$PENDING")
	if [ "${KEY#*-}" = "${was#*-}" ]; then
		err "Wi-Fi: this is the ssh connection that tied it: confirm over a new one (ssh -o ControlPath=none)"
		return 1
	fi
	[ -z "$DRY" ] || { say "Wi-Fi: would keep $TIED"; return 0; }
	locked 10 && [ -f "$PENDING" ] || { err "Wi-Fi: being switched or undone right now: look at \"status\", then try again"; return 1; }
	t=$(tied_uuid)
	if [ -z "$t" ] || [ "$(active_uuid)" != "$t" ]; then
		err "Wi-Fi: not on $TIED yet: try again in a few seconds"
		return 1
	fi
	nmq connection modify uuid "$t" connection.autoconnect yes ||
		{ err "Wi-Fi: couldn't keep $TIED: it will undo itself"; return 1; }
	clear_pending
	say "Wi-Fi: tied to its access point and kept; the profile it was on is the spare"
}

wifi_undo() {
	nm_ready || return 1
	if [ -f "$PENDING" ]; then
		[ -z "$DRY" ] || { say "Wi-Fi: would undo the tie that waits to be confirmed"; return 0; }
		later deluq-wifi-now 3 _expire || { err "Wi-Fi: couldn't start the undo; the one already set still comes"; return 1; }
		say "Wi-Fi: undoing in 3 s: this connection may drop"
		return 0
	fi
	t=$(tied_uuid)
	[ -n "$t" ] || { say "Wi-Fi: not tied: nothing changed"; return 0; }
	if [ "$(active_uuid)" != "$t" ]; then
		[ -z "$DRY" ] || { say "Wi-Fi: would delete $TIED, which isn't in use"; return 0; }
		nmq connection delete uuid "$t" || { err "Wi-Fi: couldn't delete $TIED"; return 1; }
		say "Wi-Fi: $TIED deleted; it wasn't in use"
		return 0
	fi
	if [ -z "$(spare_uuid "$t")" ]; then
		err "Wi-Fi: no spare profile for this network to go back to: nothing changed (the board would be cut off)"
		return 1
	fi
	[ -z "$DRY" ] || { say "Wi-Fi: would switch to the spare profile (a reconnect: a few underruns) and delete $TIED"; return 0; }
	own_copy && later deluq-wifi-switch 3 _untie || { err "Wi-Fi: couldn't start the switch: nothing changed"; return 1; }
	say "Wi-Fi: switching to the spare in 3 s: this connection may drop"
}
# The way back from a confirmed tie, from its own service. deluq-tied goes only once the spare is connected.
untie() {
	locked 60
	t=$(tied_uuid)
	spare=$(spare_uuid "$t")
	[ -n "$t" ] && [ -n "$spare" ] || return 1
	if nmq --wait 60 connection up uuid "$spare"; then
		drop_tied
		say "Wi-Fi: on the spare; $TIED deleted"
	else
		err "Wi-Fi: the spare couldn't connect: back to $TIED"
		nmq --wait 60 connection up uuid "$t"
	fi
}

wifi() {
	case $1 in
	tie) wifi_tie "$2" ;;
	confirm) wifi_confirm ;;
	undo) wifi_undo ;;
	*) usage ;;
	esac
}

# --- Wi-Fi power saving ---
power_save() { iw dev "$1" get power_save 2> /dev/null | sed -n 's/^.*Power save: //p'; }
dropin_ours() { [ -f "$DROPIN" ] && grep -qF "$MARK" "$DROPIN"; }
drop_dropin() { rm -f "${DROPIN:?}"; nmq general reload conf; }
powersave() {
	case $1 in off | undo) ;; *) usage; return 2 ;; esac
	nm_ready || return 1
	w=$(wifi_iface)
	[ -n "$w" ] || { say "Wi-Fi power saving: not on Wi-Fi: nothing changed"; return 0; }
	if ! command -v iw > /dev/null; then
		err "Wi-Fi power saving: can't tell without iw (sudo apt-get install iw): nothing changed"
		return 1
	fi
	now=$(power_save "$w")
	if [ "$1" = undo ]; then
		dropin_ours || { say "Wi-Fi power saving: not turned off by this script: nothing changed"; return 0; }
		[ -z "$DRY" ] || { say "Wi-Fi power saving: would turn it on again"; return 0; }
		drop_dropin
		iw dev "$w" set power_save on 2> /dev/null || { err "Wi-Fi power saving: on again from the next connection"; return 1; }
		say "Wi-Fi power saving: on again"
		return 0
	fi
	case $now in
	off) say "Wi-Fi power saving: off already: nothing changed"; return 0 ;;
	on) ;;
	*) err "Wi-Fi power saving: this Wi-Fi doesn't say whether it is on: nothing changed"; return 1 ;;
	esac
	[ -z "$DRY" ] || { say "Wi-Fi power saving: would turn it off, now and for every connection (no reconnect)"; return 0; }
	# The drop-in for every connection from now on; iw for this one, which it doesn't touch.
	if printf '# %s\n[connection]\nwifi.powersave=2\n' "$MARK" > "$DROPIN" && nmq general reload conf &&
		iw dev "$w" set power_save off 2> /dev/null && [ "$(power_save "$w")" = off ]; then
		say "Wi-Fi power saving: off"
	else
		drop_dropin
		err "Wi-Fi power saving: couldn't turn it off: left as it was"
		return 1
	fi
}

# --- The timers ---
is_on() { # is_on <timer>: enabled, or running
	case $(systemctl is-enabled "$1.timer" 2> /dev/null) in enabled | enabled-runtime) return 0 ;; esac
	systemctl is-active --quiet "$1.timer"
}
is_installed() { case $(systemctl is-enabled "$1.timer" 2> /dev/null) in "" | not-found) return 1 ;; esac; }
timers() {
	case $1 in off | undo) ;; *) usage; return 2 ;; esac
	bad=0
	if [ "$1" = off ]; then
		for t in $TIMERS; do
			is_installed "$t" || { say "$t: not on this board"; continue; }
			is_on "$t" || { say "$t: off already"; continue; }
			[ -z "$DRY" ] || { say "$t: would turn it off"; continue; }
			mkdir -p "$LIB"
			grep -qx "$t" "$LIB/timers" 2> /dev/null || echo "$t" >> "$LIB/timers"
			if systemctl disable --now "$t.timer" 2> /dev/null; then say "$t: off"; else err "$t: couldn't turn it off"; bad=1; fi
		done
		return $bad
	fi
	# What this script turned off; with no note of that (they were turned off by hand), all four.
	if [ -f "$LIB/timers" ]; then list=$(cat "$LIB/timers"); else list=$TIMERS; fi
	for t in $list; do
		is_installed "$t" || continue
		[ -z "$DRY" ] || { say "$t: would turn it on"; continue; }
		[ "$(systemctl is-enabled "$t.timer" 2> /dev/null)" != masked ] || systemctl unmask "$t.timer" 2> /dev/null
		if systemctl enable --now "$t.timer" 2> /dev/null; then say "$t: on"; else err "$t: couldn't turn it on"; bad=1; fi
	done
	[ -n "$DRY" ] || [ $bad -ne 0 ] || rm -f "${LIB:?}/timers"
	return $bad
}

# --- Update the board ---
upgradable() { # the packages "apt-get upgrade" would upgrade now, one a line
	sim=$(apt-get -s upgrade 2> /dev/null) || return 1
	printf '%s\n' "$sim" | awk '$1 == "Inst" { print $2 }'
}
# risky <packages...>: those whose upgrade could leave the board not starting or without its Wi-Fi, where nobody can
# reach it: the kernel, the boot loader, firmware, by name and by the files they own (the board's own packages may have
# names of their own), and those whose scripts rebuild the boot image.
risky() {
	owners=$({
		dpkg-query -S '/boot/*' '/lib/modules/*' '/usr/lib/modules/*' '/lib/firmware/*' '/usr/lib/firmware/*' 2> /dev/null |
			grep -v '^diversion' | sed 's|: /.*||' | tr -d ' ' | tr , '\n'
		grep -l update-initramfs "$ROOT"/var/lib/dpkg/info/*.postinst "$ROOT"/var/lib/dpkg/info/*.triggers 2> /dev/null |
			sed 's|.*/||; s|\.[a-z]*$||'
	} | sed 's/:.*//' | sort -u)
	for p; do
		case ${p%%:*} in
		linux-* | *kernel* | *u-boot* | *bootloader* | grub* | shim* | systemd-boot* | *dtb* | *firmware* | initramfs-tools* | dracut*)
			echo "$p" ;;
		*) ! printf '%s\n' "$owners" | grep -qxF "${p%%:*}" || echo "$p" ;;
		esac
	done
}
release_holds() { # those this script made
	[ -f "$LIB/holds" ] || return 0
	# shellcheck disable=SC2046
	apt-mark unhold $(cat "$LIB/holds") > /dev/null 2>&1 && rm -f "${LIB:?}/holds"
}
update() {
	case $1 in "") kernel= ;; --with-kernel) kernel=$1 ;; *) usage; return 2 ;; esac
	command -v apt-get > /dev/null || { err "Update: no apt-get here"; return 1; }
	[ ! -f "$PENDING" ] || { err "Update: a Wi-Fi tie is waiting to be confirmed: confirm or undo it first"; return 1; }
	if [ -z "$DRY" ]; then
		mkdir -p "$LIB"
		release_holds # an update cut off before its end
		apt-get -q update > /dev/null 2>&1 || { err "Update: couldn't get the package lists (no network?): nothing changed"; return 1; }
	fi
	all=$(upgradable) || { err "Update: apt can't work out an upgrade (sudo apt-get upgrade says why): nothing changed"; return 1; }
	[ -n "$all" ] || { say "Update: the board is up to date"; restart_needed ""; return 0; }
	back=
	# shellcheck disable=SC2086
	[ -n "$kernel" ] || back=$(risky $all)
	todo=$all
	if [ -n "$back" ] && [ -n "$DRY" ]; then
		todo=$(for p in $all; do printf '%s\n' "$back" | grep -qxF "$p" || echo "$p"; done)
	elif [ -n "$back" ]; then
		printf '%s\n' "$back" > "$LIB/holds"
		# shellcheck disable=SC2086
		if ! apt-mark hold $back > /dev/null 2>&1 || ! todo=$(upgradable) || [ -n "$(risky $todo)" ]; then
			release_holds
			err "Update: couldn't keep the kernel, the boot loader and firmware back: nothing upgraded"
			return 1
		fi
	fi
	[ -z "$back" ] || say "Kept back (update --with-kernel takes them): $(echo $back)"
	if [ -z "$todo" ]; then release_holds; say "Update: nothing else to upgrade"; return 0; fi
	# shellcheck disable=SC2086,SC2116
	say "Will upgrade: $(echo $todo)"
	[ -z "$kernel" ] || say "The kernel, the boot loader and firmware too, if new: if the board doesn't start after it, only someone at the board can help."
	services=$(for p in $todo; do ! dpkg-query -L "$p" 2> /dev/null | grep -q '/systemd/system/.*\.service$' || echo "$p"; done)
	# shellcheck disable=SC2086,SC2116
	[ -z "$services" ] || say "These have services, which their upgrade may stop and start: $(echo $services)"
	say "The engine is not stopped, but the sound may stutter meanwhile. If this connection drops, the upgrade goes on:"
	say "  its log is $LOG"
	[ -z "$DRY" ] || { say "(A dry run, from the package lists the board has: nothing changed.)"; return 0; }
	# In a service: an ssh connection that drops mustn't leave packages half installed.
	: > "$LOG"
	own_copy && systemd-run --quiet --collect --wait --unit=deluq-update /bin/sh "$RUN/board-setup.sh" --root service _upgrade $kernel
	rc=$?
	cat "$LOG"
	[ -s "$LOG" ] || { release_holds; err "Update: couldn't start the upgrade: nothing upgraded"; }
	return $rc
}
# The upgrade, from its own service.
do_upgrade() {
	exec > "$LOG" 2>&1
	say "Update: upgrading"
	off=$(for t in $TIMERS; do is_on "$t" || echo "$t"; done)
	todo=$(upgradable) || todo=
	rc=0
	# shellcheck disable=SC2086
	if [ -z "$1" ] && [ -n "$(risky $todo)" ]; then
		say "Update: the kernel, the boot loader or firmware would be upgraded too: stopped, nothing upgraded"
		rc=1
	else
		# needrestart restarts nothing by itself; a changed configuration file stays as it is on the board.
		DEBIAN_FRONTEND=noninteractive NEEDRESTART_SUSPEND=1 NEEDRESTART_MODE=l apt-get -y -q -o DPkg::Lock::Timeout=300 \
			-o Dpkg::Options::=--force-confdef -o Dpkg::Options::=--force-confold upgrade < /dev/null || {
			rc=1
			say "Update: FAILED halfway. Don't restart the board before: sudo dpkg --configure -a && sudo apt-get -f install"
		}
	fi
	release_holds || say "Update: some packages are still held (apt-mark showhold); the next update releases them"
	for t in $off; do
		if is_installed "$t" && is_on "$t"; then systemctl disable --now "$t.timer" && say "$t: off again"; fi
	done
	restart_needed "$todo"
	[ $rc -ne 0 ] || say "Update: done"
	return $rc
}
restart_needed() { # restart_needed <packages upgraded>
	# shellcheck disable=SC2086
	why=$({ risky $1; for p in $1; do case ${p%%:*} in libc6 | systemd | dbus | udev) echo "$p" ;; esac; done; } | sort -u)
	if [ -f "$ROOT/run/reboot-required" ] || [ -n "$why" ]; then
		# shellcheck disable=SC2086,SC2116
		say "A restart is needed$([ -z "$why" ] || echo " ($(echo $why))"): sudo reboot, when you choose"
	else
		say "No restart needed; the engine uses the upgraded libraries from its next start"
	fi
}

status() {
	if ! nmq general status; then
		say "Wi-Fi: NetworkManager isn't here or isn't running"
	elif [ -f "$PENDING" ]; then
		say "Wi-Fi: a tie is waiting for \"wifi confirm\"; it undoes itself without one"
	elif in_place; then
		say "Wi-Fi: tied to its access point, with a spare profile"
	elif [ -z "$(wifi_iface)" ]; then
		say "Wi-Fi: not connected"
	elif [ -n "$(tied_uuid)" ]; then
		say "Wi-Fi: NOT on $TIED, or it is half set up (another access point? then: wifi tie)"
	else
		say "Wi-Fi: not tied"
	fi
	w=$(wifi_iface)
	[ -z "$w" ] || say "Wi-Fi power saving: $(p=$(power_save "$w"); echo "${p:-unknown}")"
	for t in $TIMERS; do
		if ! is_installed "$t"; then say "$t: not on this board"; elif is_on "$t"; then say "$t: on"; else say "$t: off"; fi
	done
	[ ! -f "$LIB/holds" ] || say "Packages held by an update that was cut off: the next update releases them"
}

everything() {
	minutes_ok "$1" || return 2
	failed=0
	timers off || failed=1
	powersave off || failed=1
	wifi_tie "$1" || failed=1 # last: it cuts this connection
	return $failed
}

usage() {
	err "usage: $0 [--dry-run] all [minutes] | wifi tie [minutes]|confirm|undo | powersave off|undo | timers off|undo |"
	err "  update [--with-kernel] | status"
	return 2
}

case $1 in
all) everything "$2" ;;
wifi) wifi "$2" "$3" ;;
powersave) powersave "$2" ;;
timers) timers "$2" ;;
update) update "$2" ;;
status) status ;;
_switch) do_switch ;;
_expire) expire ;;
_untie) untie ;;
_upgrade) do_upgrade "$2" ;;
*) usage ;;
esac
