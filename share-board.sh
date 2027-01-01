#!/bin/sh
# The board's side of hdmi-kiosk.sh share (Dex xdxkitf0): a Samba share of ~/deluq-share on the UNO Q, for getting
# songs, samples, kits, synths and recordings on and off from a Mac or a Windows PC on the LAN. Run on the board as its
# desktop user (arduino), who may use sudo; hdmi-kiosk.sh share copies it to ~/deluq-kiosk and runs it.
#   install  samba and wsdd2 from apt if missing; ~/deluq-share with its folders (SONGS ... RECORDINGS); deluq, a
#            system user with no home and no login, as the share's only SMB user, its password read from stdin (sent
#            twice to smbpasswd -s; never on a command line or in a file). The share deluq-share: valid users deluq,
#            files as SHARE_USER (the engine's service runs as that user too), served by smbd on lo and SHARE_IFACE
#            only (not tailscale0, not docker's bridges), to that interface's IPv4 LAN, 127.0.0.1 and ::1 alone (no
#            other IPv6, link-local included), SMB2_10 and up,
#            no guests, no NetBIOS (nmbd off), no printers, no symlinks out. Announced as DELUQ: to Macs by an avahi
#            service file (_smb._tcp, 445), to Windows by wsdd2 limited to SHARE_IFACE (a drop-in). The package's
#            smb.conf is kept once as smb.conf.deluq-orig. apt runs under a policy-rc.d of ours saying 101, so nothing
#            starts on the packages' default config. testparm -s checks ours beside the old one (smb.conf.deluq-new)
#            before it goes in, then smbd restarts on it. smbd's
#            restart touches nothing else: not the engine, not lightdm, not the sound card.
#            Without a password on stdin, the SMB user must already be there (its password stays). With
#            --password-stdin (hdmi-kiosk.sh share), no password stops install before it changes anything.
#   remove   the package's smb.conf back, the SMB user and the system user gone, the avahi file and the drop-in gone,
#            smbd and wsdd2 stopped and disabled, nmbd enabled again: each only if install did it (it notes what it did
#            in /var/lib/deluq-share/state); smbd, if it was there before, reloads on the smb.conf put back. The packages and ~/deluq-share (the user's files) stay; it says how to
#            delete them.
#   status   what is installed and running, and where smbd listens.
# Idempotent: install again rewrites the same files. A file install would write that it didn't write is left as it
# is, and said so.
# Guest mode (DELUQ_SHARE_GUEST=1, the default; Eric's home network is trusted, 2026-12-22): no password. The share is
# open to guests (map to guest = bad user, restrict anonymous = 0, guest ok = yes, no valid users); install needs no
# password, reads no stdin, and makes no SMB user and no deluq system user (a password-mode one already there stays).
# Everything else is unchanged: LAN-only hosts allow, lo and the interface only, SMB2_10 and up, no NetBIOS, no
# symlinks, files as SHARE_USER, the vetoes. DELUQ_SHARE_GUEST=0 gives the password mode described above.
# Env (for share-board-test.sh): DELUQ_SHARE_GUEST (default 1), SHARE_ROOT (default /), SHARE_SUDO (default sudo), SHARE_USER (default $USER),
# SHARE_IFACE (default wlan0).
set -e
ROOT=${SHARE_ROOT:-}
SUDO=${SHARE_SUDO-sudo}
SUSER=${SHARE_USER:-$USER}
GUEST=${DELUQ_SHARE_GUEST:-1}
IFACE=${SHARE_IFACE:-wlan0}
MARK="Written by DeluQ's share-board.sh install; share-board.sh remove deletes it."
SHARE=$HOME/deluq-share
NAME=deluq-share
SMBUSER=deluq
CONF=$ROOT/etc/samba/smb.conf
ORIG=$CONF.deluq-orig
AVAHI=$ROOT/etc/avahi/services/deluq-smb.service
WSDD=$ROOT/etc/systemd/system/wsdd2.service.d/deluq.conf
STATE=$ROOT/var/lib/deluq-share/state
POLICY=$ROOT/usr/sbin/policy-rc.d

ours() { [ -f "$1" ] && grep -qF "$MARK" "$1"; }
did() { [ -f "$STATE" ] && grep -qx "$1" "$STATE"; }
note() {
	did "$1" && return 0
	ours "$STATE" || { $SUDO mkdir -p "$(dirname "$STATE")"; echo "# $MARK" | $SUDO tee "$STATE" > /dev/null; }
	echo "$1" | $SUDO tee -a "$STATE" > /dev/null
}
installed() { dpkg-query -W -f='${Status}' "$1" 2>/dev/null | grep -q 'install ok installed'; }
enabled() { systemctl is-enabled "$1" > /dev/null 2>&1; }

# put <file> <mode>: the text on stdin, as root, unless the file is there and not ours.
put() {
	if [ -e "$1" ] && ! ours "$1"; then
		echo "left $1 as it is: install didn't write it"
		cat > /dev/null
		return 0
	fi
	$SUDO mkdir -p "$(dirname "$1")"
	$SUDO tee "$1" > /dev/null
	$SUDO chmod "$2" "$1"
	echo "wrote $1"
}

# lan: SHARE_IFACE's network in CIDR form (its address with the host bits zeroed, e.g. a /22).
lan() {
	cidr=$(ip -4 -o addr show dev "$IFACE" | awk '{for (i = 1; i < NF; i++) if ($i == "inet") { print $(i + 1); exit }}')
	[ -n "$cidr" ] || { echo "$IFACE has no IPv4 address: is the board on the LAN?" >&2; return 1; }
	bits=${cidr#*/}
	old=$IFS; IFS=.
	# shellcheck disable=SC2086
	set -- ${cidr%/*}
	IFS=$old
	n=$((($1 << 24) | ($2 << 16) | ($3 << 8) | $4))
	n=$((n & ((0xFFFFFFFF << (32 - bits)) & 0xFFFFFFFF)))
	echo "$((n >> 24 & 255)).$((n >> 16 & 255)).$((n >> 8 & 255)).$((n & 255))/$bits"
}

case "$1" in
install)
	# The password first, before apt could read stdin. Never echoed; printf is the shell's own, so never in ps.
	# --password-stdin: a password must come (hdmi-kiosk.sh share; an empty one means Doppler failed): none, and
	# install stops before changing anything, the SMB password kept.
	p=
	if [ "$GUEST" != 1 ] && [ ! -t 0 ]; then IFS= read -r p || true; fi
	if [ "$GUEST" != 1 ] && [ -z "$p" ] && [ "$2" = --password-stdin ]; then
		echo "no password on stdin (--password-stdin): nothing changed, the SMB password kept" >&2
		exit 1
	fi
	net=$(lan)
	if [ "$GUEST" != 1 ] && [ -z "$p" ] && ! { installed samba && $SUDO pdbedit -L 2>/dev/null | grep -q "^$SMBUSER:"; }; then
		echo "no password on stdin, and $SMBUSER has no SMB password yet: pipe one in" >&2
		exit 1
	fi
	# The packages start smbd, nmbd and wsdd2 on their default config (every interface, guests as bad user): a
	# policy-rc.d saying 101 keeps them from starting until ours is in. Only ours, and only while apt runs.
	for pkg in samba wsdd2; do
		if ! installed $pkg; then
			if [ -e "$POLICY" ]; then
				echo "$POLICY is there and isn't ours: install $pkg with it, then run install again" >&2
				exit 1
			fi
			trap '$SUDO rm -f "$POLICY"' EXIT
			$SUDO mkdir -p "$(dirname "$POLICY")"
			printf '#!/bin/sh\n# %s\nexit 101\n' "$MARK" | $SUDO tee "$POLICY" > /dev/null
			$SUDO chmod 755 "$POLICY"
			$SUDO env DEBIAN_FRONTEND=noninteractive NEEDRESTART_SUSPEND=1 NEEDRESTART_MODE=l \
				apt-get install -y --no-install-recommends $pkg < /dev/null
			$SUDO rm -f "$POLICY"
			trap - EXIT
			note "installed $pkg"
		fi
	done
	mkdir -p "$SHARE"
	for d in SONGS SAMPLES KITS SYNTHS PATTERNS MIDI MIDI_DEVICES DX7 RECORDINGS; do
		# One there in another case, Songs say, is the same folder to a computer. The sync leaves both alone if there are two.
		[ -n "$(find "$SHARE/" -mindepth 1 -maxdepth 1 -iname "$d")" ] || mkdir -p "$SHARE/$d"
	done
	if [ "$GUEST" != 1 ] && ! getent passwd $SMBUSER > /dev/null; then
		$SUDO useradd --system --no-create-home --home-dir /nonexistent --shell /usr/sbin/nologin $SMBUSER
		note "made user $SMBUSER"
	fi
	if [ "$GUEST" != 1 ] && [ -n "$p" ]; then
		had=; $SUDO pdbedit -L 2>/dev/null | grep -q "^$SMBUSER:" && had=1
		printf '%s\n%s\n' "$p" "$p" | $SUDO smbpasswd -s -a $SMBUSER > /dev/null
		[ -n "$had" ] || note "made SMB user $SMBUSER"
		echo "set the SMB password of $SMBUSER"
	fi
	p=
	if [ -e "$CONF" ] && ! ours "$CONF" && [ -e "$ORIG" ]; then
		echo "$CONF isn't ours and $ORIG is already there: left both as they are" >&2
		exit 1
	fi
	if [ "$GUEST" = 1 ]; then
		MAPGUEST="map to guest = bad user"; ANON=0; GOK=yes; VALID="   # guests: no password"
	else
		MAPGUEST="map to guest = never"; ANON=2; GOK=no; VALID="   valid users = $SMBUSER"
	fi
	# Ours is written beside it and checked by testparm first: one it turns down never goes in.
	$SUDO mkdir -p "$(dirname "$CONF")"
	$SUDO tee "$CONF.deluq-new" > /dev/null <<-CONF
	# $MARK
	# The package's own is smb.conf.deluq-orig. The deluq-share share for the LAN on $IFACE only.
	[global]
	   workgroup = WORKGROUP
	   server string = DeluQ
	   netbios name = DELUQ
	   server role = standalone server
	   interfaces = lo $IFACE
	   bind interfaces only = yes
	   hosts allow = $net 127.0.0.1 ::1
	   hosts deny = ALL
	   $MAPGUEST
	   restrict anonymous = $ANON
	   server min protocol = SMB2_10
	   disable netbios = yes
	   smb ports = 445
	   multicast dns register = no
	   load printers = no
	   printing = bsd
	   printcap name = /dev/null
	   disable spoolss = yes
	   log file = /var/log/samba/log.%m
	   max log size = 1000
	   logging = file
	   passdb backend = tdbsam
	   obey pam restrictions = no
	   unix password sync = no
	   usershare max shares = 0
	   wide links = no
	   follow symlinks = no
	   unix extensions = no
	   vfs objects = fruit streams_xattr
	   fruit:metadata = stream
	   fruit:model = MacSamba
	   fruit:posix_rename = yes
	   fruit:wipe_intentionally_left_blank_rfork = yes
	   fruit:delete_empty_adfiles = yes

	[$NAME]
	   comment = DeluQ songs, samples, kits, synths and recordings
	   path = $SHARE
	$VALID
	   force user = $SUSER
	   force group = $SUSER
	   read only = no
	   browseable = yes
	   guest ok = $GOK
	   create mask = 0644
	   directory mask = 0755
	   veto files = /._*/.DS_Store/Thumbs.db/desktop.ini/
	   delete veto files = yes
	CONF
	if ! $SUDO testparm -s "$CONF.deluq-new" > /dev/null; then
		$SUDO rm -f "$CONF.deluq-new"
		echo "testparm turned down the new smb.conf: $CONF left as it was" >&2
		exit 1
	fi
	if [ -e "$CONF" ] && ! ours "$CONF"; then
		$SUDO cp -p "$CONF" "$ORIG"
		echo "kept the package's smb.conf as $ORIG"
	fi
	$SUDO chmod 644 "$CONF.deluq-new"
	if [ -e "$CONF" ] && $SUDO cmp -s "$CONF.deluq-new" "$CONF"; then
		$SUDO rm -f "$CONF.deluq-new"
	else
		$SUDO mv -f "$CONF.deluq-new" "$CONF"
		echo "wrote $CONF"
	fi
	put "$AVAHI" 644 <<-XML
	<?xml version="1.0" standalone='no'?>
	<!DOCTYPE service-group SYSTEM "avahi-service.dtd">
	<!-- $MARK -->
	<service-group>
	  <name>DELUQ</name>
	  <service>
	    <type>_smb._tcp</type>
	    <port>445</port>
	  </service>
	  <service>
	    <type>_device-info._tcp</type>
	    <port>0</port>
	    <txt-record>model=Xserve</txt-record>
	  </service>
	</service-group>
	XML
	put "$WSDD" 644 <<-UNIT
	# $MARK
	# wsdd2 (Windows' network discovery and LLMNR) on $IFACE alone, as DELUQ.
	[Service]
	ExecStart=
	ExecStart=/usr/sbin/wsdd2 -i $IFACE -N DELUQ -G WORKGROUP
	UNIT
	$SUDO systemctl daemon-reload
	# No NetBIOS: nmbd off (it would answer on every interface).
	if enabled nmbd || systemctl is-active nmbd > /dev/null 2>&1; then
		# Put back by remove only if it was on before samba came with this install.
		if enabled nmbd && ! did "installed samba"; then note "disabled nmbd"; fi
		$SUDO systemctl disable --now nmbd
	fi
	for s in smbd wsdd2; do
		if ! enabled $s; then
			$SUDO systemctl enable $s
			note "enabled $s"
		elif did "installed $([ $s = smbd ] && echo samba || echo $s)"; then
			note "enabled $s"
		fi
	done
	$SUDO systemctl restart smbd
	$SUDO systemctl restart wsdd2
	if [ "$GUEST" = 1 ]; then who="guest access, no password"; else who="user $SMBUSER"; fi
	printf 'sharing %s as \\\\DELUQ\\%s (smb://%s.local/%s) to %s, %s\n' "$SHARE" "$NAME" "$(hostname 2>/dev/null || echo Q)" \
		"$NAME" "$net" "$who"
	;;
remove)
	for s in wsdd2 smbd; do
		if did "enabled $s"; then
			$SUDO systemctl disable --now $s
			echo "stopped and disabled $s"
		fi
	done
	for f in "$WSDD" "$AVAHI"; do
		if ours "$f"; then
			$SUDO rm -f "$f"
			echo "removed $f"
		elif [ -e "$f" ]; then
			echo "left $f as it is: install didn't write it"
		fi
	done
	$SUDO rmdir "$(dirname "$WSDD")" 2> /dev/null || true
	$SUDO systemctl daemon-reload
	if ours "$CONF"; then
		if [ -e "$ORIG" ]; then
			$SUDO mv -f "$ORIG" "$CONF"
			echo "put the package's smb.conf back"
		else
			$SUDO rm -f "$CONF"
			echo "removed $CONF"
		fi
	elif [ -e "$CONF" ]; then
		echo "left $CONF as it is: install didn't write it"
	fi
	if ! did "enabled smbd" && [ -e "$CONF" ]; then
		$SUDO systemctl try-reload-or-restart smbd
	fi
	if did "made SMB user $SMBUSER" && $SUDO pdbedit -L 2>/dev/null | grep -q "^$SMBUSER:"; then
		$SUDO smbpasswd -x $SMBUSER > /dev/null
		echo "removed the SMB user $SMBUSER"
	fi
	if did "made user $SMBUSER" && getent passwd $SMBUSER > /dev/null; then
		$SUDO userdel $SMBUSER
		echo "removed the user $SMBUSER"
	fi
	if did "disabled nmbd"; then
		$SUDO systemctl enable --now nmbd
		echo "enabled nmbd again"
	fi
	if ours "$STATE"; then
		$SUDO rm -f "$STATE"
		$SUDO rmdir "$(dirname "$STATE")" 2> /dev/null || true
	fi
	echo "Left: the packages samba and wsdd2, and $SHARE with your files. To delete them:"
	echo "  sudo apt-get purge samba wsdd2 && sudo apt-get autoremove   # the packages"
	echo "  rm -r $SHARE   # your songs, samples, kits, synths and recordings: copy them off first"
	;;
status)
	for f in "$CONF" "$AVAHI" "$WSDD" "$STATE"; do
		if ours "$f"; then echo "installed: $f"; elif [ -e "$f" ]; then echo "not ours:  $f"; else echo "absent:    $f"; fi
	done
	[ ! -e "$ORIG" ] || echo "kept:      $ORIG (the smb.conf from before install)"
	for s in smbd nmbd wsdd2; do echo "$s: $(systemctl is-enabled $s 2>&1), $(systemctl is-active $s 2>&1)"; done
	echo "share: $SHARE ($(ls "$SHARE" 2>/dev/null | tr '\n' ' '))"
	echo "SMB user $SMBUSER: $($SUDO pdbedit -L 2>/dev/null | grep -q "^$SMBUSER:" && echo present || echo absent)"
	echo "listening on 445:"
	ss -Hltn 'sport = :445' 2>/dev/null | awk '{print "  " $4}'
	;;
*)
	echo "usage: $0 install|remove|status (with DELUQ_SHARE_GUEST=0, install reads the SMB password from stdin)" >&2
	exit 2
	;;
esac
