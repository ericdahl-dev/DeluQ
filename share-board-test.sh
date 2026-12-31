#!/bin/sh
# Checks share-board.sh (the board's side of hdmi-kiosk.sh share, Dex xdxkitf0) in a scratch folder: SHARE_ROOT stands
# in for / and HOME for the board user's home, with no sudo. Stand-ins on PATH for apt-get, dpkg-query, systemctl,
# testparm, smbpasswd, pdbedit, useradd, userdel, getent, ip and ss keep their state in the scratch folder and log each
# call. The password is a made-up one, on stdin as hdmi-kiosk.sh share pipes it.
# Run on the devvm: ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -v \$PWD:/src -w /src deluge-host sh share-board-test.sh"
cd "$(dirname "$0")" || exit 1
failed=0
T=$(mktemp -d) && [ -d "$T" ] || exit 1
mkdir -p "$T/bin"
check() { if [ -z "$2" ]; then echo "PASS $1"; else echo "FAIL $1: ${2#; }"; failed=1; fi; }
CONF=root/etc/samba/smb.conf
ORIG=root/etc/samba/smb.conf.deluq-orig
AVAHI=root/etc/avahi/services/deluq-smb.service
WSDD=root/etc/systemd/system/wsdd2.service.d/deluq.conf
STATE=root/var/lib/deluq-share/state

# A fresh board: no samba, wlan0 on 192.168.2.50/22, avahi-daemon installed.
fresh() {
	rm -rf "${T:?}/root" "${T:?}/home" "${T:?}/svc" "$T/pkgs" "$T/users" "$T/smbusers" "$T/cmd.log" "$T/smbpasswd.in"
	mkdir -p "$T/root/etc/avahi/services" "$T/home" "$T/svc" "$T/bin"
	echo avahi-daemon > "$T/pkgs"
	: > "$T/users"
	: > "$T/smbusers"
}
# The stand-ins. apt-get install does what Debian's packages do: samba writes its smb.conf and enables and starts smbd
# and nmbd; wsdd2 enables and starts wsdd2.
cat > "$T/bin/apt-get" <<EOF
#!/bin/sh
echo "apt-get NEEDRESTART_SUSPEND=\$NEEDRESTART_SUSPEND \$*" >> "$T/cmd.log"
for p in "\$@"; do
	case "\$p" in -*|install) continue ;; esac
	grep -qx "\$p" "$T/pkgs" && continue
	echo "\$p" >> "$T/pkgs"
	case "\$p" in
	samba) mkdir -p "$T/root/etc/samba"; echo "# the package's smb.conf" > "$T/root/etc/samba/smb.conf"; svcs="smbd nmbd" ;;
	wsdd2) svcs=wsdd2 ;;
	*) svcs= ;;
	esac
	# Starts what it enables unless policy-rc.d says 101, as deb-systemd-invoke does.
	rc=0; [ -x "$T/root/usr/sbin/policy-rc.d" ] && { "$T/root/usr/sbin/policy-rc.d" smbd start; rc=\$?; }
	echo "apt-get policy-rc.d=\$rc" >> "$T/cmd.log"
	for s in \$svcs; do echo enabled > "$T/svc/\$s.enabled"; [ \$rc = 101 ] || echo active > "$T/svc/\$s.active"; done
done
EOF
cat > "$T/bin/dpkg-query" <<EOF
#!/bin/sh
for p; do :; done
grep -qx "\$p" "$T/pkgs" && echo "install ok installed"
EOF
cat > "$T/bin/systemctl" <<EOF
#!/bin/sh
echo "systemctl \$*" >> "$T/cmd.log"
now=; [ "\$2" = --now ] && now=1
u=\$(eval echo \\\${\$#}); u=\${u%.service}
case "\$1" in
is-enabled) s=\$(cat "$T/svc/\$u.enabled" 2>/dev/null || echo disabled); echo "\$s"; [ "\$s" = enabled ] ;;
is-active) s=\$(cat "$T/svc/\$u.active" 2>/dev/null || echo inactive); echo "\$s"; [ "\$s" = active ] ;;
enable) echo enabled > "$T/svc/\$u.enabled"; [ -n "\$now" ] && echo active > "$T/svc/\$u.active"; true ;;
disable) echo disabled > "$T/svc/\$u.enabled"; [ -n "\$now" ] && echo inactive > "$T/svc/\$u.active"; true ;;
start|restart) echo active > "$T/svc/\$u.active" ;;
stop) echo inactive > "$T/svc/\$u.active" ;;
esac
exit 0
EOF
cat > "$T/bin/testparm" <<EOF
#!/bin/sh
echo "testparm \$*" >> "$T/cmd.log"
[ ! -e "$T/testparm-fails" ] && grep -q '^\[global\]' "\${2:-$T/root/etc/samba/smb.conf}"
EOF
cat > "$T/bin/smbpasswd" <<EOF
#!/bin/sh
echo "smbpasswd \$*" >> "$T/cmd.log"
case "\$*" in
*-a*) cat > "$T/smbpasswd.in"; grep -qx deluq "$T/smbusers" || echo deluq >> "$T/smbusers" ;;
*-x*) grep -vx deluq "$T/smbusers" > "$T/smbusers.new"; mv "$T/smbusers.new" "$T/smbusers" ;;
esac
EOF
cat > "$T/bin/pdbedit" <<EOF
#!/bin/sh
sed 's/\$/:1001:/' "$T/smbusers"
EOF
cat > "$T/bin/useradd" <<EOF
#!/bin/sh
echo "useradd \$*" >> "$T/cmd.log"
for u; do :; done
echo "\$u" >> "$T/users"
EOF
cat > "$T/bin/userdel" <<EOF
#!/bin/sh
echo "userdel \$*" >> "$T/cmd.log"
for u; do :; done
grep -vx "\$u" "$T/users" > "$T/users.new"; mv "$T/users.new" "$T/users"
EOF
cat > "$T/bin/getent" <<EOF
#!/bin/sh
grep -qx "\$2" "$T/users" && echo "\$2:x:999:999::/nonexistent:/usr/sbin/nologin"
EOF
cat > "$T/bin/ip" <<EOF
#!/bin/sh
echo "5: wlan0    inet 192.168.2.50/22 brd 192.168.3.255 scope global dynamic noprefixroute wlan0"
EOF
printf '#!/bin/sh\necho "LISTEN 0 50 192.168.2.50:445 0.0.0.0:*"\n' > "$T/bin/ss"
chmod +x "$T"/bin/*
# board runs in password mode (DELUQ_SHARE_GUEST=0) unless G is set; guestboard leaves DELUQ_SHARE_GUEST unset, the default.
board() { PATH=$T/bin:$PATH SHARE_ROOT=$T/root HOME=$T/home SHARE_SUDO= SHARE_USER=arduino DELUQ_SHARE_GUEST=${G:-0} sh ./share-board.sh "$@" > "$T/out.txt" 2>&1; }
guestboard() { env -u DELUQ_SHARE_GUEST PATH=$T/bin:$PATH SHARE_ROOT=$T/root HOME=$T/home SHARE_SUDO= SHARE_USER=arduino sh ./share-board.sh "$@" > "$T/out.txt" 2>&1; }

# install on a fresh board: samba and wsdd2 installed; our smb.conf (the package's kept beside it), a share for the
# deluq user only, served on lo and wlan0 to the LAN alone; the folders; the SMB user, its password set from stdin;
# avahi and wsdd2 announce DELUQ on wlan0 only; smbd running, nmbd off. The engine and lightdm are never touched.
fresh
bad=""
printf 'made-up-pw' | board install || bad="$bad; install failed ($(tail -1 "$T/out.txt"))"
for p in samba wsdd2; do grep -qx $p "$T/pkgs" || bad="$bad; $p not installed"; done
# needrestart (on the board) would restart services after apt, the engine among them: suspended, and no recommends.
grep -q '^apt-get .*NEEDRESTART_SUSPEND=1.*--no-install-recommends' "$T/cmd.log" ||
	bad="$bad; apt-get not run with needrestart suspended and --no-install-recommends"
grep -qF 'as \\DELUQ\deluq-share' "$T/out.txt" || bad="$bad; doesn't name \\DELUQ\deluq-share"
grep -q "^# the package's smb.conf" "$T/$ORIG" 2>/dev/null || bad="$bad; the package's smb.conf not kept as smb.conf.deluq-orig"
for l in '^\[deluq-share\]$' "^[[:space:]]*path = $T/home/deluq-share$" '^[[:space:]]*valid users = deluq$' \
	'^[[:space:]]*force user = arduino$' '^[[:space:]]*force group = arduino$' '^[[:space:]]*create mask = 0644$' \
	'^[[:space:]]*directory mask = 0755$' '^[[:space:]]*interfaces = lo wlan0$' '^[[:space:]]*bind interfaces only = yes$' \
	'^[[:space:]]*hosts allow = 192.168.0.0/22 127.0.0.1 ::1$' '^[[:space:]]*hosts deny = ALL$' \
	'^[[:space:]]*map to guest = never$' '^[[:space:]]*restrict anonymous = 2$' '^[[:space:]]*server min protocol = SMB2_10$' \
	'^[[:space:]]*disable netbios = yes$' '^[[:space:]]*load printers = no$' '^[[:space:]]*netbios name = DELUQ$' \
	'^[[:space:]]*multicast dns register = no$' '^[[:space:]]*wide links = no$' '^[[:space:]]*follow symlinks = no$' \
	'^[[:space:]]*vfs objects = fruit streams_xattr$' '^[[:space:]]*veto files = /._\*/.DS_Store/Thumbs.db/desktop.ini/$' \
	'^[[:space:]]*delete veto files = yes$'; do
	grep -q -- "$l" "$T/$CONF" 2>/dev/null || bad="$bad; smb.conf has no '$l'"
done
grep -qi 'guest ok = yes' "$T/$CONF" 2>/dev/null && bad="$bad; guests allowed"
for d in SONGS SAMPLES KITS SYNTHS PATTERNS MIDI MIDI_DEVICES DX7 RECORDINGS; do [ -d "$T/home/deluq-share/$d" ] || bad="$bad; no $d folder"; done
grep -q 'useradd --system --no-create-home .*--shell /usr/sbin/nologin deluq$' "$T/cmd.log" || bad="$bad; no nologin system user deluq"
grep -qx 'smbpasswd -s -a deluq' "$T/cmd.log" || bad="$bad; smbpasswd -s -a deluq not run"
[ "$(cat "$T/smbpasswd.in" 2>/dev/null)" = "$(printf 'made-up-pw\nmade-up-pw')" ] || bad="$bad; smbpasswd didn't get the password twice"
grep -q '<name>DELUQ</name>' "$T/$AVAHI" 2>/dev/null && grep -q '<type>_smb._tcp</type>' "$T/$AVAHI" &&
	grep -q '<port>445</port>' "$T/$AVAHI" || bad="$bad; avahi doesn't announce DELUQ's _smb._tcp on 445"
grep -q '^ExecStart=$' "$T/$WSDD" 2>/dev/null && grep -q '^ExecStart=/usr/sbin/wsdd2 -i wlan0 -N DELUQ' "$T/$WSDD" ||
	bad="$bad; wsdd2 not limited to wlan0 as DELUQ"
grep -qx "testparm -s $T/root/etc/samba/smb.conf.deluq-new" "$T/cmd.log" || bad="$bad; testparm -s not run on the new smb.conf before it goes in"
# No samba on the default config while apt runs: policy-rc.d keeps the packages from starting what they install, and
# goes once apt is done.
grep -q '^apt-get policy-rc.d=' "$T/cmd.log" && ! grep '^apt-get policy-rc.d=' "$T/cmd.log" | grep -qv '=101$' ||
	bad="$bad; apt-get ran without policy-rc.d saying 101"
[ -e "$T/root/usr/sbin/policy-rc.d" ] && bad="$bad; policy-rc.d left"
[ "$(cat "$T/svc/smbd.enabled" "$T/svc/smbd.active")" = "$(printf 'enabled\nactive')" ] || bad="$bad; smbd not enabled and running"
[ "$(cat "$T/svc/nmbd.enabled" "$T/svc/nmbd.active")" = "$(printf 'disabled\ninactive')" ] || bad="$bad; nmbd still on"
grep -qx 'systemctl restart smbd' "$T/cmd.log" || bad="$bad; smbd not restarted on the new smb.conf"
grep -qE 'deluq-engine|lightdm|HdmiKiosk|amixer|alsactl' "$T/cmd.log" && bad="$bad; touched the engine, lightdm or the mixer"
grep -q made-up-pw "$T/out.txt" "$T/cmd.log" "$T/$STATE" 2>/dev/null && bad="$bad; the password shows in the output or a file"
check install "$bad"

# Idempotent: install again (with the password, or without it once the SMB user is there) changes no file, makes no
# second user, installs nothing again, and the package's smb.conf stays kept.
listing() { (cd "$T" && find root home -type f | sort | while read -r f; do echo "$f $(cksum < "$f")"; done; find home -type d | sort); }
before=$(listing)
: > "$T/cmd.log"
bad=""
printf 'made-up-pw\n' | board install || bad="$bad; second install failed ($(tail -1 "$T/out.txt"))"
board install < /dev/null || bad="$bad; install without a password failed ($(tail -1 "$T/out.txt"))"
[ "$before" = "$(listing)" ] || bad="$bad; files changed"
grep -qE '^(apt-get|useradd)' "$T/cmd.log" && bad="$bad; installed a package or made a user again"
[ "$(wc -l < "$T/users")" -eq 1 ] || bad="$bad; more than one user"
grep -q "^# the package's smb.conf" "$T/$ORIG" || bad="$bad; the kept smb.conf was overwritten"
check install-twice "$bad"

# Folders already there in another case (Windows makes "Songs", which the sync takes) get no second one beside them.
fresh
bad=""
mkdir -p "$T/home/deluq-share/Songs" "$T/home/deluq-share/midi_devices"
guestboard install < /dev/null || bad="$bad; install failed ($(tail -1 "$T/out.txt"))"
for d in SONGS MIDI_DEVICES; do [ -e "$T/home/deluq-share/$d" ] && bad="$bad; made $d beside the one there"; done
for d in Songs midi_devices KITS MIDI RECORDINGS; do [ -d "$T/home/deluq-share/$d" ] || bad="$bad; no $d"; done
check install-keeps-folder-case "$bad"

# Without a password on stdin and no SMB user yet, install stops and says so.
fresh
bad=""
board install < /dev/null && bad="$bad; install went on without a password"
grep -q 'no password on stdin' "$T/out.txt" || bad="$bad; didn't say a password is needed"
grep -qE '^(apt-get|useradd)' "$T/cmd.log" 2>/dev/null && bad="$bad; installed or made something first"
check install-needs-password "$bad"

# --password-stdin (what hdmi-kiosk.sh share sends): an empty stdin (Doppler failed) stops install before anything
# changes, the SMB password kept.
fresh
printf 'made-up-pw' | board install
listing_before=$(listing)
: > "$T/cmd.log"
bad=""
board install --password-stdin < /dev/null && bad="$bad; went on with no password"
grep -q 'no password on stdin' "$T/out.txt" || bad="$bad; didn't say why"
[ -s "$T/cmd.log" ] && bad="$bad; ran $(head -1 "$T/cmd.log")"
[ "$listing_before" = "$(listing)" ] || bad="$bad; files changed"
check password-stdin-required "$bad"

# A smb.conf testparm turns down never goes in: the package's stays, nothing restarts, install fails.
fresh
touch "$T/testparm-fails"
bad=""
printf 'made-up-pw' | board install && bad="$bad; install succeeded"
[ "$(cat "$T/$CONF" 2>/dev/null)" = "# the package's smb.conf" ] || bad="$bad; the package's smb.conf replaced"
[ -e "$T/$ORIG" ] && bad="$bad; smb.conf.deluq-orig made"
[ -e "$T/$CONF.deluq-new" ] && bad="$bad; smb.conf.deluq-new left"
grep -q 'systemctl restart smbd' "$T/cmd.log" && bad="$bad; smbd restarted"
rm -f "$T/testparm-fails"
check testparm-gate "$bad"

# remove after an install on a fresh board: the package's smb.conf back, the SMB and system user gone, our avahi file
# and drop-in gone, smbd and wsdd2 stopped and disabled. The packages and the user's files in ~/deluq-share stay, and
# an avahi service file install didn't write is left.
fresh
printf 'made-up-pw' | board install
echo song > "$T/home/deluq-share/SONGS/SONG001.XML"
echo '<service-group/>' > "$T/root/etc/avahi/services/theirs.service"
: > "$T/cmd.log"
bad=""
board remove || bad="$bad; remove failed ($(tail -1 "$T/out.txt"))"
[ "$(cat "$T/$CONF" 2>/dev/null)" = "# the package's smb.conf" ] || bad="$bad; the package's smb.conf not back"
[ -e "$T/$ORIG" ] && bad="$bad; smb.conf.deluq-orig left"
for f in $AVAHI $WSDD $STATE; do [ -e "$T/$f" ] && bad="$bad; $f left"; done
[ -f "$T/root/etc/avahi/services/theirs.service" ] || bad="$bad; removed an avahi file it didn't write"
grep -qx 'smbpasswd -x deluq' "$T/cmd.log" || bad="$bad; SMB user not removed"
grep -qx 'userdel deluq' "$T/cmd.log" || bad="$bad; user deluq not removed"
for s in smbd wsdd2; do
	[ "$(cat "$T/svc/$s.enabled" "$T/svc/$s.active")" = "$(printf 'disabled\ninactive')" ] || bad="$bad; $s still on"
done
grep -qx samba "$T/pkgs" && grep -qx wsdd2 "$T/pkgs" || bad="$bad; packages removed"
grep -qE '^apt-get' "$T/cmd.log" && bad="$bad; ran apt-get"
[ "$(cat "$T/home/deluq-share/SONGS/SONG001.XML" 2>/dev/null)" = song ] || bad="$bad; the user's song is gone"
grep -q "rm -r $T/home/deluq-share" "$T/out.txt" || bad="$bad; didn't say how to delete the share"
grep -qE 'deluq-engine|lightdm' "$T/cmd.log" && bad="$bad; touched the engine or lightdm"
check remove "$bad"

# A board that had samba running before: install keeps its smb.conf aside and turns nmbd off; remove puts both back
# and leaves smbd enabled and running, as it was.
fresh
echo samba >> "$T/pkgs"
mkdir -p "$T/root/etc/samba"
echo "# my own smb.conf" > "$T/$CONF"
for s in smbd nmbd; do echo enabled > "$T/svc/$s.enabled"; echo active > "$T/svc/$s.active"; done
echo deluq > "$T/users"
echo deluq > "$T/smbusers"
bad=""
printf 'made-up-pw' | board install || bad="$bad; install failed ($(tail -1 "$T/out.txt"))"
board remove || bad="$bad; remove failed ($(tail -1 "$T/out.txt"))"
[ "$(cat "$T/$CONF")" = "# my own smb.conf" ] || bad="$bad; their smb.conf not back"
[ "$(cat "$T/svc/smbd.enabled" "$T/svc/smbd.active")" = "$(printf 'enabled\nactive')" ] || bad="$bad; smbd, on before, turned off"
[ "$(cat "$T/svc/nmbd.enabled" "$T/svc/nmbd.active")" = "$(printf 'enabled\nactive')" ] || bad="$bad; nmbd, on before, not back on"
[ "$(cat "$T/svc/wsdd2.enabled" "$T/svc/wsdd2.active")" = "$(printf 'disabled\ninactive')" ] || bad="$bad; wsdd2, which install brought, still on"
grep -qx deluq "$T/users" || bad="$bad; removed the user deluq, there before"
grep -qx deluq "$T/smbusers" || bad="$bad; removed the SMB user deluq, there before"
grep -qx 'systemctl try-reload-or-restart smbd' "$T/cmd.log" || bad="$bad; smbd not reloaded on their smb.conf"
check remove-keeps-what-was-there "$bad"

# Guest mode, the default (DELUQ_SHARE_GUEST unset or 1): no password on stdin needed, no SMB user made, no smbpasswd run;
# the share is open to guests (map to guest = bad user, restrict anonymous = 0, guest ok = yes, no valid users), and every
# other hardening stays: LAN-only hosts allow, lo and wlan0 only, SMB2_10, no NetBIOS, no symlinks, forced user, vetoes.
fresh
bad=""
guestboard install < /dev/null || bad="$bad; guest install failed ($(tail -1 "$T/out.txt"))"
for l in '^[[:space:]]*map to guest = bad user$' '^[[:space:]]*restrict anonymous = 0$' '^[[:space:]]*guest ok = yes$' \
	'^\[deluq-share\]$' '^[[:space:]]*force user = arduino$' '^[[:space:]]*force group = arduino$' \
	'^[[:space:]]*interfaces = lo wlan0$' '^[[:space:]]*bind interfaces only = yes$' \
	'^[[:space:]]*hosts allow = 192.168.0.0/22 127.0.0.1 ::1$' '^[[:space:]]*hosts deny = ALL$' \
	'^[[:space:]]*server min protocol = SMB2_10$' '^[[:space:]]*disable netbios = yes$' '^[[:space:]]*wide links = no$' \
	'^[[:space:]]*follow symlinks = no$' '^[[:space:]]*delete veto files = yes$' '^[[:space:]]*read only = no$'; do
	grep -q -- "$l" "$T/$CONF" 2>/dev/null || bad="$bad; guest smb.conf has no '$l'"
done
grep -q 'valid users' "$T/$CONF" 2>/dev/null && bad="$bad; guest smb.conf has valid users"
grep -q 'map to guest = never\|guest ok = no\|restrict anonymous = 2' "$T/$CONF" 2>/dev/null && bad="$bad; password-mode lines in guest smb.conf"
grep -qE 'smbpasswd|useradd' "$T/cmd.log" && bad="$bad; made an SMB or system user in guest mode"
[ -s "$T/smbusers" ] && bad="$bad; SMB user made"
grep -qx 'systemctl restart smbd' "$T/cmd.log" || bad="$bad; smbd not restarted"
grep -qi 'guest' "$T/out.txt" || bad="$bad; doesn't say it is a guest share"
before=$(listing)
: > "$T/cmd.log"
guestboard install < /dev/null || bad="$bad; second guest install failed"
[ "$before" = "$(listing)" ] || bad="$bad; guest install twice changed files"
# Guest mode ignores stdin: a password piped in (an old caller) isn't used.
printf 'made-up-pw' | G=1 board install || bad="$bad; guest install with stdin failed"
[ -e "$T/smbpasswd.in" ] && bad="$bad; guest mode used a password"
grep -q made-up-pw "$T/out.txt" "$T/cmd.log" "$T/$CONF" 2>/dev/null && bad="$bad; password shows"
check guest-install "$bad"

# Guest to password: DELUQ_SHARE_GUEST=0 with a password puts valid users and the SMB user back; password to guest drops them.
bad=""
printf 'made-up-pw' | board install --password-stdin || bad="$bad; password install over guest failed"
grep -q '^[[:space:]]*valid users = deluq$' "$T/$CONF" && grep -q '^[[:space:]]*guest ok = no$' "$T/$CONF" ||
	bad="$bad; password mode not back"
grep -qx deluq "$T/smbusers" || bad="$bad; no SMB user in password mode"
G=1 board install || bad="$bad; guest install over password failed"
grep -q 'valid users' "$T/$CONF" && bad="$bad; valid users kept in guest mode"
grep -q '^[[:space:]]*guest ok = yes$' "$T/$CONF" || bad="$bad; guest ok = yes missing"
check guest-password-switch "$bad"

# remove after a guest install: the package's smb.conf back, no SMB or system user to remove.
fresh
guestboard install < /dev/null
: > "$T/cmd.log"
bad=""
board remove || bad="$bad; remove failed ($(tail -1 "$T/out.txt"))"
[ "$(cat "$T/$CONF" 2>/dev/null)" = "# the package's smb.conf" ] || bad="$bad; the package's smb.conf not back"
grep -qE 'smbpasswd|userdel' "$T/cmd.log" && bad="$bad; removed a user it never made"
check guest-remove "$bad"

rm -rf "$T"
exit $failed
