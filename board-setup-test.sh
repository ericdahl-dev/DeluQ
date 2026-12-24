#!/bin/sh
# Checks board-setup.sh (Dex 5zyydb78) off the board: SETUP_ROOT stands in for /, with no sudo, and stand-ins on PATH
# for nmcli, systemctl, systemd-run, ip, iw, apt-get, apt-mark and dpkg-query, which keep their state in the scratch
# folder. The nmcli one behaves as NetworkManager does where it matters here: a profile tied to an access point that
# isn't in sight can't connect, a device left without a connection takes the ready profile with the highest
# priority, an active profile is never replaced by itself, and its messages name the network (which must not get out).
# systemd-run's timers go off when the test says so (fire), and a restart (reboot) forgets them and empties /run.
# A file in fault/ makes a stand-in fail. The network's name and addresses here are made up.
# Run: sh board-setup-test.sh (it needs sh, awk, sed and flock).
cd "$(dirname "$0")" || exit 1
failed=0
T=$(mktemp -d) && [ -d "$T" ] || exit 1
trap 'rm -rf "${T:?}"' EXIT
check() { if [ -z "$2" ]; then echo "PASS $1"; else echo "FAIL $1: ${2#; }"; failed=1; fi; bad=; }
bad=
mkdir -p "$T/bin"
AP=02:00:00:AA:BB:01
SPARE=11111111-1111-4111-8111-111111111111
TIMERS="apt-daily apt-daily-upgrade fwupd-refresh man-db"

# standin <name>: the text on stdin as a program on PATH that knows the scratch folder as $T.
standin() { { printf '#!/bin/sh\nT=%s\n' "$T"; cat; } > "$T/bin/$1"; chmod +x "$T/bin/$1"; }
standin nmcli <<'EOF'
[ ! -e "$T/fault/nm-down" ] || { echo "Error: NetworkManager is not running." >&2; exit 8; }
fields=
while :; do
	case $1 in
	-t) shift ;;
	-f | -g) fields=$2; shift 2 ;;
	-e | --wait) shift 2 ;;
	*) break ;;
	esac
done
get() { cat "$T/nm/$1/$2" 2> /dev/null; }
active() { cat "$T/active" 2> /dev/null; }
usable() { [ -s "$T/ap" ] && [ ! -e "$T/fault/up-$(get "$1" id)" ] && { [ -z "$(get "$1" bssid)" ] || [ "$(get "$1" bssid)" = "$(cat "$T/ap")" ]; }; }
autoconnect() {
	best=; bestp=-1000
	for d in "$T"/nm/*/; do
		u=$(basename "$d")
		[ "$(get "$u" autoconnect)" = yes ] && usable "$u" && [ "$(get "$u" priority)" -gt $bestp ] && { best=$u; bestp=$(get "$u" priority); }
	done
	printf '%s' "$best" > "$T/active"
}
case "$1 $2" in
"autoconnect ") autoconnect ;;
"general "*) echo "nmcli $*" >> "$T/cmd.log" ;;
"device ")
	[ -n "$(active)" ] && s=connected || s=disconnected
	[ ! -e "$T/fault/no-wifi" ] || s=unavailable
	printf 'eth0:ethernet:connected\nwlan0:wifi:%s\np2p-dev-wlan0:wifi-p2p:disconnected\n' $s ;;
"device show") active; echo ;;
"device wifi")
	case "$*" in *"--rescan no"*) ;; *) echo scan >> "$T/cmd.log" ;; esac
	echo " :02:00:00:AA:BB:99"; [ -z "$(active)" ] || echo "*:$(cat "$T/ap")" ;;
"connection show")
	if [ "$3" = uuid ]; then
		[ -d "$T/nm/$4" ] || { echo "Error: $4 - no such connection profile." >&2; exit 10; }
		for f in $(echo "$fields" | tr , ' '); do
			case $f in
			connection.id) get "$4" id ;; connection.autoconnect) get "$4" autoconnect ;;
			connection.autoconnect-priority) get "$4" priority ;; 802-11-wireless.ssid) get "$4" ssid ;;
			802-11-wireless.bssid) get "$4" bssid ;; *) echo "unknown field $f" >&2; exit 2 ;;
			esac
		done
	else
		for d in "$T"/nm/*/; do [ -d "$d" ] && u=$(basename "$d") && echo "$u:802-11-wireless:$(get "$u" id)"; done
		echo "22222222-2222-4222-8222-222222222222:802-3-ethernet:wired"
	fi ;;
"connection clone")
	[ ! -e "$T/fault/clone" ] || { echo "Error: failed to clone 'HomeNet'" >&2; exit 1; }
	n=$(cat "$T/clones" 2> /dev/null || echo 0); n=$((n + 1)); echo $n > "$T/clones"
	u=33333333-3333-4333-8333-33333333333$n
	cp -r "$T/nm/$4" "$T/nm/$u"; echo "$5" > "$T/nm/$u/id"
	echo "HomeNet ($4) cloned as $5 ($u)." ;;
"connection modify")
	u=$4; shift 4
	[ ! -e "$T/fault/modify" ] || { echo "Error: Failed to modify connection 'HomeNet'" >&2; exit 1; }
	while [ $# -ge 2 ]; do
		case $1 in
		connection.autoconnect) echo "$2" > "$T/nm/$u/autoconnect" ;;
		connection.autoconnect-priority) echo "$2" > "$T/nm/$u/priority" ;;
		connection.autoconnect-retries) ;;
		802-11-wireless.bssid) echo "$2" > "$T/nm/$u/bssid" ;;
		*) echo "unknown property $1" >&2; exit 2 ;;
		esac
		shift 2
	done ;;
"connection up")
	echo "up $(get "$4" id | sed 's/HomeNet/spare/')" >> "$T/cmd.log"
	if usable "$4"; then printf '%s' "$4" > "$T/active"; echo "Connection successfully activated (HomeNet)"; else
		autoconnect; echo "Error: Connection activation failed: HomeNet" >&2; exit 4; fi ;;
"connection delete")
	was=$(active); rm -r "${T:?}/nm/${4:?}"; echo "Connection 'HomeNet' ($4) successfully deleted."
	[ "$was" != "$4" ] || autoconnect ;;
*) echo "nmcli stand-in: $*" >&2; exit 2 ;;
esac
EOF
standin systemd-run <<'EOF'
echo "systemd-run $*" >> "$T/cmd.log"
unit=; on=
while :; do
	case $1 in
	--unit=*) unit=${1#*=} ;; --on-active=*) on=${1#*=} ;; --*) ;; *) break ;;
	esac
	shift
done
[ ! -e "$T/fault/run-$unit" ] || { echo "Failed to start transient unit" >&2; exit 1; }
if [ -n "$on" ]; then echo "$*" > "$T/timers/$unit"; echo "$on" > "$T/timers/$unit.when"; else "$@" > "$T/journal" 2>&1; fi
EOF
standin systemctl <<'EOF'
cmd=$1; shift; now=; quiet=
while :; do case $1 in --now) now=1 ;; --quiet) quiet=1 ;; *) break ;; esac; shift; done
u=$1
case $cmd in
is-enabled) if [ -e "$T/svc/$u" ]; then cat "$T/svc/$u"; [ "$(cat "$T/svc/$u")" = enabled ]; else echo not-found; exit 4; fi ;;
is-active)
	if [ -e "$T/timers/${u%.timer}" ] || [ -e "$T/svc/$u.active" ]; then s=active; rc=0; else s=inactive; rc=3; fi
	[ -n "$quiet" ] || echo $s; exit $rc ;;
disable)
	echo "systemctl disable $u" >> "$T/cmd.log"
	[ ! -e "$T/fault/disable-$u" ] || { echo "Failed to disable unit" >&2; exit 1; }
	echo disabled > "$T/svc/$u"; [ -z "$now" ] || rm -f "${T:?}/svc/$u.active" ;;
enable) echo "systemctl enable $u" >> "$T/cmd.log"
	[ "$(cat "$T/svc/$u")" != masked ] || { echo "Failed to enable unit: Unit file is masked" >&2; exit 1; }
	echo enabled > "$T/svc/$u"; [ -z "$now" ] || : > "$T/svc/$u.active" ;;
unmask) echo disabled > "$T/svc/$u" ;;
stop) for u; do rm -f "${T:?}/timers/${u%.timer}" "${T:?}/timers/${u%.timer}.when"; done ;;
restart) echo "systemctl restart $u" >> "$T/cmd.log"; [ "$u" != NetworkManager ] || "$T/bin/nmcli" autoconnect ;;
*) echo "systemctl stand-in: $cmd $*" >&2; exit 2 ;;
esac
EOF
standin ip <<'EOF'
echo "3: wlan0    inet 192.0.2.7/24 brd 192.0.2.255 scope global wlan0"
EOF
standin iw <<'EOF'
echo "iw $*" >> "$T/cmd.log"
case "$*" in
*get*) echo "Power save: $(cat "$T/power_save")" ;;
*set*) [ ! -e "$T/fault/iw-set" ] || { echo "command failed: Operation not supported (-95)" >&2; exit 161; }
	for v; do :; done; echo "$v" > "$T/power_save" ;;
esac
EOF
# Eight packages have an upgrade: an ordinary one, one with a service, the kernel (unoq-image, known by the
# files it owns), the boot loader, firmware, udev (it rebuilds the boot image) and, held by hand, one more.
standin apt-get <<'EOF'
echo "apt-get $*" >> "$T/cmd.log"
sim=; for a; do last=$a; [ "$a" != -s ] || sim=1; done
[ ! -e "$T/fault/apt-$last" ] || { echo "E: Failed" >&2; exit 100; }
[ "$last" != upgrade ] || for p in $(cat "$T/upgradable"); do
	grep -qx "$p" "$T/held" && continue
	if [ -n "$sim" ]; then echo "Inst $p [1.0] (1.1 Debian:13/stable [armhf])"; echo "Conf $p (1.1)"; else
		echo "$p" >> "$T/upgraded"; echo "Setting up $p"
		# As a package's script might: the timer is on again.
		[ "$p" != man-db ] || { echo enabled > "$T/svc/man-db.timer"; : > "$T/svc/man-db.timer.active"; }
	fi
done
[ -n "$sim" ] || [ "$last" != upgrade ] || [ ! -e "$T/fault/dpkg" ] || { echo "E: Sub-process returned an error" >&2; exit 100; }
exit 0
EOF
standin apt-mark <<'EOF'
echo "apt-mark $*" >> "$T/cmd.log"
c=$1; shift
case $c in
showhold) cat "$T/held" ;;
hold) [ ! -e "$T/fault/hold" ] || exit 1; for p; do echo "$p" >> "$T/held"; done ;;
unhold) for p; do grep -vx "$p" "$T/held" > "$T/held.new"; mv "$T/held.new" "$T/held"; done ;;
esac
EOF
standin dpkg-query <<'EOF'
case $1 in
-S) echo "diversion by dash from: /boot/x"; echo "unoq-image, other-blob:arm64: /boot/Image" ;;
-L) [ "$2" != man-db ] || echo /usr/lib/systemd/system/man-db.service; [ "$2" != wpasupplicant ] || echo /usr/lib/systemd/system/wpa_supplicant.service ;;
esac
EOF

# A freshly flashed board on Wi-Fi: one untied profile, the four timers on, power saving on.
fresh() {
	for d in nm timers svc root fault; do [ ! -e "$T/$d" ] || rm -r "${T:?}/$d"; done
	mkdir -p "$T/nm/$SPARE" "$T/timers" "$T/svc" "$T/fault" "$T/root/run" "$T/root/etc/NetworkManager/conf.d"
	echo HomeNet > "$T/nm/$SPARE/id"; echo HomeNet > "$T/nm/$SPARE/ssid"; : > "$T/nm/$SPARE/bssid"
	echo yes > "$T/nm/$SPARE/autoconnect"; echo 0 > "$T/nm/$SPARE/priority"
	printf %s "$SPARE" > "$T/active"; echo $AP > "$T/ap"
	for t in $TIMERS; do echo enabled > "$T/svc/$t.timer"; : > "$T/svc/$t.timer.active"; done
	echo on > "$T/power_save"
	mkdir -p "$T/root/var/lib/dpkg/info"; echo 'update-initramfs -u' > "$T/root/var/lib/dpkg/info/udev.postinst"
	printf '%s\n' bash man-db wpasupplicant unoq-image u-boot-tools firmware-atheros udev docker-ce > "$T/upgradable"
	echo docker-ce > "$T/held"; : > "$T/upgraded"
	: > "$T/cmd.log"; : > "$T/all-output"; : > "$T/journal"
	CONN=1; TO=192.0.2.7
}
fault() { : > "$T/fault/$1"; }
# setup <args>: board-setup.sh as run over ssh connection number $CONN, to the board's address $TO.
setup() {
	SSH_CONNECTION="192.0.2.50 5000$CONN $TO 22" SETUP_PAUSE=0 PATH=$T/bin:$PATH SETUP_ROOT=$T/root SETUP_SUDO= \
		sh ./board-setup.sh "$@" > "$T/out.txt" 2>&1
	rc=$?; cat "$T/out.txt" >> "$T/all-output"; return $rc
}
# fire <unit>: its timer goes off.
fire() {
	[ -e "$T/timers/$1" ] || { echo "no timer $1"; return 1; }
	line=$(cat "$T/timers/$1"); rm -f "${T:?}/timers/$1" "${T:?}/timers/$1.when"
	# shellcheck disable=SC2086
	SETUP_PAUSE=0 PATH=$T/bin:$PATH SETUP_ROOT=$T/root $line > "$T/journal" 2>&1
	rc=$?; cat "$T/journal" >> "$T/all-output"; return $rc
}
reboot() { rm -r "${T:?}/timers" "${T:?}/root/run"; mkdir -p "$T/timers" "$T/root/run"; "$T/bin/nmcli" autoconnect; }
on() { cat "$T/nm/$(cat "$T/active")/id" 2> /dev/null; } # the active profile's name
tied() { for d in "$T"/nm/*/; do [ "$(cat "$d/id")" != deluq-tied ] || echo "${d%/}"; done; }
state() { (cd "$T" && find nm svc root timers power_save active -type f | sort | while read -r f; do echo "$f $(cksum < "$f")"; done); }
said() { grep -q -- "$1" "$T/out.txt" || echo "; didn't say '$1' ($(tr '\n' ' ' < "$T/out.txt" | cut -c1-200))"; }
why() { tail -n 1 "$T/out.txt"; }
# leaks: a network name, an access point's or a computer's address anywhere in what was said or logged.
leaks() { cat "$T/all-output" "$T/cmd.log" | grep -iE 'HomeNet|02:00:00|192\.0\.2' | head -n 1 | sed 's/^/; leaked: /'; }

# --- Wi-Fi tied to its access point ---

# First time: the undo is set before anything changes, the switch happens after the command has ended, and a confirm
# over a new connection keeps it. The spare stays as it was, and is taken when the tied access point is gone.
fresh
spare=$(cat "$T/nm/$SPARE"/*)
setup wifi tie || bad="$bad; tie failed ($(why))"
[ "$(on)" = HomeNet ] || bad="$bad; switched before the command ended"
[ "$(cat "$T/timers/deluq-wifi-undo.when" 2> /dev/null)" = 5min ] || bad="$bad; no undo set for 5 minutes"
bad="$bad$(said 'wifi confirm')"
fire deluq-wifi-switch || bad="$bad; the switch failed"
[ "$(on)" = deluq-tied ] || bad="$bad; on $(on) after the switch"
[ "$(cat "$(tied)/bssid")" = $AP ] || bad="$bad; not tied to the access point"
[ "$(cat "$(tied)/autoconnect")" = no ] || bad="$bad; would come back at a restart before it is confirmed"
CONN=2; setup wifi confirm || bad="$bad; confirm failed ($(why))"
[ "$(cat "$(tied)/autoconnect" "$(tied)/priority" | tr '\n' ' ')" = "yes 20 " ] || bad="$bad; not kept over a restart"
[ ! -e "$T/timers/deluq-wifi-undo" ] || bad="$bad; the undo is still set"
[ "$(cat "$T/nm/$SPARE"/*)" = "$spare" ] || bad="$bad; the spare changed"
! grep -q scan "$T/cmd.log" || bad="$bad; made the Wi-Fi scan"
reboot; [ "$(on)" = deluq-tied ] || bad="$bad; on $(on) after a restart"
echo 02:00:00:AA:BB:77 > "$T/ap"; reboot; [ "$(on)" = HomeNet ] || bad="$bad; no fallback to the spare with another access point"
check wifi-tie-first-time "$bad$(leaks)"

# tied_board: a board with the tie confirmed.
tied_board() { fresh; setup wifi tie; fire deluq-wifi-switch; CONN=2; setup wifi confirm || bad="$bad; no tie to start from ($(why))"; : > "$T/cmd.log"; }

# In place already, whether made here or by hand (no note anywhere): nothing is touched, no reconnect.
tied_board; reboot; before=$(state)
setup wifi tie || bad="$bad; failed ($(why))"
[ "$before" = "$(state)" ] || bad="$bad; something changed"
! grep -q '^up ' "$T/cmd.log" || bad="$bad; reconnected"
bad="$bad$(said 'already')"
setup wifi confirm || bad="$bad; a second confirm failed"
check wifi-tie-already-in-place "$bad$(leaks)"

# Not confirmed in time: back on the spare, nothing left. A late confirm says so.
fresh; before=$(state)
setup wifi tie 3; [ "$(cat "$T/timers/deluq-wifi-undo.when")" = 3min ] || bad="$bad; not 3 minutes"
fire deluq-wifi-switch
fire deluq-wifi-undo || bad="$bad; the undo failed"
[ "$(on)" = HomeNet ] || bad="$bad; on $(on)"
[ -z "$(tied)" ] || bad="$bad; deluq-tied is still there"
CONN=2; ! setup wifi confirm || bad="$bad; a late confirm said it worked"
setup wifi tie || bad="$bad; can't be tried again ($(why))"
check wifi-tie-not-confirmed-undoes-itself "$bad$(leaks)"

# Cut off before it is confirmed (a restart, a power cut): the spare, though the timer is gone.
fresh; setup wifi tie; fire deluq-wifi-switch; reboot
[ "$(on)" = HomeNet ] || bad="$bad; on $(on)"
setup wifi tie || bad="$bad; the leftover stops a new tie ($(why))"
fire deluq-wifi-switch; CONN=2; setup wifi confirm || bad="$bad; no confirm ($(why))"
[ "$(tied | wc -l)" -eq 1 ] || bad="$bad; $(tied | wc -l) deluq-tied profiles"
check wifi-tie-restart-before-confirm "$bad$(leaks)"

# Only a new ssh connection over the Wi-Fi confirms, once the switch is made.
fresh; setup wifi tie
CONN=2; ! setup wifi confirm || bad="$bad; confirmed before the switch"
fire deluq-wifi-switch
CONN=1; ! setup wifi confirm || bad="$bad; confirmed by the connection that tied"
bad="$bad$(said 'new one')"
CONN=2; TO=198.51.100.7; ! setup wifi confirm || bad="$bad; confirmed over a cable"
bad="$bad$(said 'Wi-Fi address')"
[ -e "$T/timers/deluq-wifi-undo" ] && [ "$(cat "$(tied)/autoconnect")" = no ] || bad="$bad; a refused confirm kept the tie"
! setup wifi tie || bad="$bad; a second tie while one waits"
[ -e "$T/timers/deluq-wifi-undo" ] || bad="$bad; the second tie took the undo away"
check wifi-confirm-only-over-a-new-connection "$bad$(leaks)"

# The tied profile can't connect: back at once, without waiting for the time to pass. If the spare can't be brought up
# either, NetworkManager is restarted, and takes it when it can.
fresh; fault up-deluq-tied; setup wifi tie; fire deluq-wifi-switch
[ "$(on)" = HomeNet ] && [ -z "$(tied)" ] && [ ! -e "$T/timers/deluq-wifi-undo" ] || bad="$bad; not back at once"
fresh; setup wifi tie; fire deluq-wifi-switch; : > "$T/ap"; : > "$T/active"; fire deluq-wifi-undo
grep -q 'systemctl restart NetworkManager' "$T/cmd.log" || bad="$bad; NetworkManager not restarted"
[ "$(grep -c '^up spare' "$T/cmd.log")" -eq 5 ] || bad="$bad; the spare not tried 5 times"
[ -z "$(tied)" ] || bad="$bad; deluq-tied is still there"
check wifi-tie-cannot-connect "$bad$(leaks)"

# A failed step halfway: everything taken away again, the connection never touched.
for f in run-deluq-wifi-undo clone modify run-deluq-wifi-switch; do
	fresh; fault $f; before=$(cd "$T" && find nm timers -type f)
	! setup wifi tie || bad="$bad; $f: said it worked"
	[ "$before" = "$(cd "$T" && find nm timers -type f)" ] || bad="$bad; $f: something left"
	[ ! -e "$T/root/run/deluq-setup/pending" ] || bad="$bad; $f: still pending"
	! grep -q '^up ' "$T/cmd.log" || bad="$bad; $f: reconnected"
	check "wifi-tie-failed-step-$f" "$bad$(leaks)"
done

# On a cable, and without NetworkManager.
fresh; fault no-wifi; before=$(state)
setup wifi tie || bad="$bad; no Wi-Fi is no failure"
[ "$before" = "$(state)" ] || bad="$bad; no Wi-Fi: something changed"
check wifi-tie-on-a-cable "$bad$(leaks)$(said 'nothing to tie')"
fresh; fault nm-down; before=$(state)
! setup wifi tie || bad="$bad; said it worked"
[ "$before" = "$(state)" ] || bad="$bad; something changed"
check wifi-tie-no-networkmanager "$bad$(leaks)$(said "NetworkManager isn't")"

# A profile that couldn't be the spare isn't tied: the board would have nothing to fall back on.
fresh; echo no > "$T/nm/$SPARE/autoconnect"; before=$(state)
! setup wifi tie || bad="$bad; tied with no way back"
[ "$before" = "$(state)" ] || bad="$bad; something changed"
check wifi-tie-needs-a-spare "$bad$(leaks)"

# undo of a confirmed tie: on the spare, deluq-tied gone, after the command has ended. Twice: nothing. If the spare
# can't connect, the tie stays: it is the only way in.
tied_board; setup wifi undo || bad="$bad; undo failed ($(why))"
[ "$(on)" = deluq-tied ] || bad="$bad; switched before the command ended"
fire deluq-wifi-switch || bad="$bad; the switch failed"
[ "$(on)" = HomeNet ] && [ -z "$(tied)" ] || bad="$bad; on $(on), not undone"
before=$(state); setup wifi undo || bad="$bad; a second undo failed"
[ "$before" = "$(state)" ] || bad="$bad; a second undo changed something"
tied_board; fault up-HomeNet; setup wifi undo; fire deluq-wifi-switch
[ "$(on)" = deluq-tied ] && [ "$(cat "$(tied)/autoconnect")" = yes ] || bad="$bad; lost the tie with no spare working"
tied_board; echo no > "$T/nm/$SPARE/autoconnect"; ! setup wifi undo || bad="$bad; undone with no spare"
[ ! -e "$T/timers/deluq-wifi-switch" ] || bad="$bad; no spare, and it switches"
check wifi-undo "$bad$(leaks)"

# undo before the confirm is the undo that was waiting, now.
fresh; setup wifi tie; fire deluq-wifi-switch; setup wifi undo || bad="$bad; undo failed ($(why))"
fire deluq-wifi-now || bad="$bad; no undo now"
[ "$(on)" = HomeNet ] && [ -z "$(tied)" ] && [ ! -e "$T/timers/deluq-wifi-undo" ] || bad="$bad; not undone"
check wifi-undo-before-the-confirm "$bad$(leaks)"

# The access point was replaced, so the board is on the spare: tie again ties to the new one.
tied_board; echo 02:00:00:AA:BB:77 > "$T/ap"; reboot; setup wifi tie || bad="$bad; failed ($(why))"
fire deluq-wifi-switch; CONN=3; setup wifi confirm || bad="$bad; no confirm ($(why))"
[ "$(on)" = deluq-tied ] && [ "$(cat "$(tied)/bssid")" = 02:00:00:AA:BB:77 ] || bad="$bad; not tied to the new one"
check wifi-tie-after-a-new-access-point "$bad$(leaks)"

# The dry runs say what they would do and change nothing.
fresh; before=$(state)
setup --dry-run wifi tie || bad="$bad; failed"; bad="$bad$(said 'would')"
[ "$before" = "$(state)" ] || bad="$bad; tie changed something"
tied_board; before=$(state); setup --dry-run wifi undo; bad="$bad$(said 'would')"
[ "$before" = "$(state)" ] || bad="$bad; undo changed something"
check wifi-dry-run "$bad$(leaks)"

# --- Wi-Fi power saving ---

DROPIN=root/etc/NetworkManager/conf.d/zz-deluq-powersave.conf
fresh; setup powersave off || bad="$bad; failed ($(why))"
[ "$(cat "$T/power_save")" = off ] || bad="$bad; still on"
grep -qx 'wifi.powersave=2' "$T/$DROPIN" || bad="$bad; not kept for the next connection"
! grep -q '^up ' "$T/cmd.log" || bad="$bad; reconnected"
before=$(state); setup powersave off || bad="$bad; a second time failed"
[ "$before" = "$(state)" ] || bad="$bad; a second time changed something"
setup powersave undo || bad="$bad; undo failed"
[ "$(cat "$T/power_save")" = on ] && [ ! -e "$T/$DROPIN" ] || bad="$bad; not undone"
check powersave-off-and-back "$bad$(leaks)"
fresh; echo off > "$T/power_save"; before=$(state)
setup powersave off || bad="$bad; failed"; setup powersave undo || bad="$bad; undo failed"
[ "$before" = "$(state)" ] || bad="$bad; off already, and something changed"
check powersave-off-already "$bad$(leaks)"
fresh; fault iw-set; before=$(state); ! setup powersave off || bad="$bad; said it worked"
[ "$before" = "$(state)" ] || bad="$bad; something left"
check powersave-failed-step "$bad$(leaks)"
fresh; fault no-wifi; before=$(state); setup powersave off || bad="$bad; no Wi-Fi is no failure"
[ "$before" = "$(state)" ] || bad="$bad; something changed"
fresh; before=$(state); setup --dry-run powersave off; bad="$bad$(said would)"
[ "$before" = "$(state)" ] || bad="$bad; a dry run changed something"
check powersave-no-wifi-and-dry-run "$bad$(leaks)"

# --- The timers ---

timers_are() { for t in $TIMERS; do [ "$(cat "$T/svc/$t.timer")" = "$1" ] || echo "; $t is $(cat "$T/svc/$t.timer")"; done; }
fresh; echo enabled > "$T/svc/docker.service"; setup timers off || bad="$bad; failed ($(why))"
bad="$bad$(timers_are disabled)"
[ ! -e "$T/svc/man-db.timer.active" ] || bad="$bad; still running"
before=$(state); setup timers off || bad="$bad; a second time failed"
[ "$before" = "$(state)" ] || bad="$bad; a second time changed something"
setup timers undo || bad="$bad; undo failed"; bad="$bad$(timers_are enabled)"
[ -e "$T/svc/man-db.timer.active" ] || bad="$bad; not started again"
[ "$(cat "$T/svc/docker.service")" = enabled ] || bad="$bad; touched Docker"
check timers-off-and-back "$bad$(leaks)"
# undo puts back what was on, no more; turned off by hand (no note), all of them; a masked one too.
fresh; echo disabled > "$T/svc/man-db.timer"; rm "${T:?}/svc/man-db.timer.active" "${T:?}/svc/fwupd-refresh.timer"
setup timers off || bad="$bad; failed with one not installed"; setup timers undo || bad="$bad; undo failed"
[ "$(cat "$T/svc/man-db.timer")" = disabled ] || bad="$bad; turned on one that was off before"
fresh; for t in $TIMERS; do echo disabled > "$T/svc/$t.timer"; done; echo masked > "$T/svc/man-db.timer"
setup timers undo || bad="$bad; undo of what was done by hand failed"; bad="$bad$(timers_are enabled)"
check timers-undo-only-what-was-on "$bad$(leaks)"
# One that can't be turned off: the others are, it is said, and undo still works.
fresh; fault disable-apt-daily.timer; ! setup timers off || bad="$bad; said it worked"
bad="$bad$(said 'apt-daily')"
[ "$(cat "$T/svc/man-db.timer")" = disabled ] || bad="$bad; stopped at the first failure"
setup timers undo || bad="$bad; undo failed"; bad="$bad$(timers_are enabled)"
fresh; before=$(state); setup --dry-run timers off; bad="$bad$(said would)"
[ "$before" = "$(state)" ] || bad="$bad; a dry run changed something"
check timers-failed-step-and-dry-run "$bad$(leaks)"

# --- Update the board ---

# Says what it will do first, keeps back the kernel, the boot loader, firmware and what rebuilds the boot image, leaves the
# timers off and the packages held by hand held.
fresh; setup timers off; setup update || bad="$bad; failed ($(why))"
[ "$(sort "$T/upgraded" | tr '\n' ' ')" = "bash man-db wpasupplicant " ] || bad="$bad; upgraded: $(tr '\n' ' ' < "$T/upgraded")"
[ "$(cat "$T/held")" = docker-ce ] || bad="$bad; holds left: $(tr '\n' ' ' < "$T/held")"
bad="$bad$(timers_are disabled)$(said 'Kept back.*--with-kernel')$(said 'u-boot-tools')$(said 'restart')"
[ "$(grep -n 'Will upgrade' "$T/out.txt" | cut -d: -f1)" -lt "$(grep -n 'Setting up' "$T/out.txt" | cut -d: -f1 | head -n 1)" ] || bad="$bad; didn't say what it will do first"
check update-keeps-the-kernel-back "$bad$(leaks)"
fresh; setup update --with-kernel || bad="$bad; failed ($(why))"
[ "$(wc -l < "$T/upgraded")" -eq 7 ] || bad="$bad; upgraded: $(tr '\n' ' ' < "$T/upgraded")"
bad="$bad$(said 'restart is needed')$(timers_are enabled)"
check update-with-the-kernel "$bad$(leaks)"
# The kernel can't be held: nothing is upgraded.
fresh; fault hold; ! setup update || bad="$bad; said it worked"
[ ! -s "$T/upgraded" ] || bad="$bad; upgraded: $(tr '\n' ' ' < "$T/upgraded")"
check update-stops-if-the-kernel-cannot-be-held "$bad$(leaks)"
# A failure halfway: said, the holds released, the timers still off. No network: nothing changed.
fresh; setup timers off; fault dpkg; ! setup update || bad="$bad; said it worked"
[ "$(cat "$T/held")" = docker-ce ] || bad="$bad; holds left"
bad="$bad$(timers_are disabled)$(said 'dpkg --configure -a')"
fresh; fault apt-update; before=$(state); ! setup update || bad="$bad; said it worked with no package lists"
[ "$before" = "$(state)" ] && [ ! -s "$T/upgraded" ] || bad="$bad; something changed"
check update-failed-step "$bad$(leaks)"
fresh; before=$(state); setup --dry-run update || bad="$bad; failed"; bad="$bad$(said 'bash')"
[ "$before" = "$(state)" ] && [ ! -s "$T/upgraded" ] && [ "$(cat "$T/held")" = docker-ce ] || bad="$bad; a dry run changed something"
fresh; : > "$T/upgradable"; setup update || bad="$bad; nothing to upgrade is no failure"; bad="$bad$(said 'up to date')"
fresh; setup wifi tie; ! setup update || bad="$bad; updates while a tie waits to be confirmed"
[ ! -s "$T/upgraded" ] || bad="$bad; upgraded meanwhile"
check update-dry-run-nothing-new-and-a-waiting-tie "$bad$(leaks)"

# --- All of it, and status ---

fresh; setup all 4 || bad="$bad; failed ($(why))"; bad="$bad$(timers_are disabled)"
[ "$(cat "$T/power_save")" = off ] || bad="$bad; power saving still on"
[ "$(cat "$T/timers/deluq-wifi-undo.when")" = 4min ] || bad="$bad; no undo after 4 minutes"
setup status || bad="$bad; status failed"; bad="$bad$(said 'waiting')"
fire deluq-wifi-switch; CONN=2; setup wifi confirm; reboot; before=$(state); : > "$T/cmd.log"
setup all || bad="$bad; a second time failed ($(why))"
[ "$before" = "$(state)" ] && ! grep -q '^up ' "$T/cmd.log" || bad="$bad; a second time changed something"
setup status; bad="$bad$(said 'tied to its access point')$(said 'apt-daily: off')$(said 'power saving: off')"
[ "$before" = "$(state)" ] || bad="$bad; status changed something"
check all-and-status "$bad$(leaks)"
# Without NetworkManager, the parts that don't need it are done, and it isn't called a success.
fresh; fault nm-down; ! setup all || bad="$bad; said it worked"; bad="$bad$(timers_are disabled)"
fresh; before=$(state); setup --dry-run all || bad="$bad; dry run failed"
[ "$before" = "$(state)" ] || bad="$bad; a dry run changed something"
check all-without-networkmanager-and-dry-run "$bad$(leaks)"
for a in "" "wifi" "timers on" "update --kernel" "wifi tie 1" "wifi tie x"; do
	fresh; before=$(state)
	# shellcheck disable=SC2086
	setup $a; [ $? -eq 2 ] && [ "$before" = "$(state)" ] || bad="$bad; '$a' is not turned down"
done
check wrong-arguments "$bad"

exit $failed
