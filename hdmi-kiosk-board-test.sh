#!/bin/sh
# Checks hdmi-kiosk-board.sh (the board's side of hdmi-kiosk.sh) in a scratch folder: KIOSK_ROOT stands in for / and
# HOME for the board user's home, with no sudo and no lightdm. install twice leaves the same files; remove takes away
# exactly what install wrote, and never a file it didn't write.
# Run on the devvm: ssh devvm-deluge-port-spike "cd $PWD && docker run --rm -u \$(id -u):\$(id -g) -v \$PWD:/src -w /src deluge-host sh hdmi-kiosk-board-test.sh"
cd "$(dirname "$0")" || exit 1
failed=0
T=$(mktemp -d) && [ -d "$T" ] || exit 1
board() { KIOSK_ROOT=$T/root HOME=$T/home KIOSK_SUDO= KIOSK_USER=arduino sh ./hdmi-kiosk-board.sh "$@" > "$T/out.txt" 2>&1; }
check() { if [ -z "$2" ]; then echo "PASS $1"; else echo "FAIL $1: ${2#; }"; failed=1; fi; }
listing() { (cd "$T" && find root home -type f | sort | while read -r f; do echo "$f $(cksum < "$f")"; done); }
LIGHTDM=root/etc/lightdm/lightdm.conf.d/50-deluq-hdmi-kiosk.conf
KIOSK=home/.config/autostart/deluq-hdmi-kiosk.desktop
LOCKER=home/.config/autostart/light-locker.desktop
APPLAB=home/.config/autostart/ArduinoAppLab.desktop
SESSION=home/deluq-kiosk/kiosk-session.sh

# install: lightdm logs the user in, the session starts the kiosk, light-locker and the Arduino App Lab window (which
# opens over the kiosk and takes the keyboard) are kept from starting.
mkdir -p "$T/root/etc/lightdm" "$T/home/deluq-kiosk"
bad=""
board install || bad="$bad; install failed ($(tail -1 "$T/out.txt"))"
for f in $LIGHTDM $KIOSK $LOCKER $APPLAB $SESSION; do [ -f "$T/$f" ] || bad="$bad; no $f"; done
grep -q '^autologin-user=arduino$' "$T/$LIGHTDM" 2>/dev/null || bad="$bad; no autologin-user=arduino"
grep -q '^xserver-command=X -s 0 -dpms$' "$T/$LIGHTDM" 2>/dev/null || bad="$bad; X not started with blanking off"
grep -q '^Hidden=true$' "$T/$LOCKER" 2>/dev/null || bad="$bad; light-locker not hidden"
grep -q '^Hidden=true$' "$T/$APPLAB" 2>/dev/null || bad="$bad; Arduino App Lab not hidden"
grep -q "^Exec=$T/home/deluq-kiosk/kiosk-session.sh$" "$T/$KIOSK" 2>/dev/null || bad="$bad; autostart doesn't run the session script"
grep -q 'xset s off' "$T/$SESSION" 2>/dev/null && grep -q 'xset -dpms' "$T/$SESSION" 2>/dev/null ||
	bad="$bad; session script doesn't turn blanking off"
[ -x "$T/$SESSION" ] || bad="$bad; session script not executable"
check install "$bad"

# Idempotent: a second install changes nothing.
before=$(listing)
board install
check install-twice "$([ "$before" = "$(listing)" ] || echo "; files changed")"

# remove: everything install wrote goes, nothing else.
touch "$T/home/deluq-kiosk/HdmiKiosk" "$T/root/etc/lightdm/lightdm.conf"
board remove
bad=""
for f in $LIGHTDM $KIOSK $LOCKER $APPLAB $SESSION; do [ -e "$T/$f" ] && bad="$bad; $f left"; done
[ -f "$T/root/etc/lightdm/lightdm.conf" ] || bad="$bad; removed lightdm.conf, which it didn't write"
[ -f "$T/home/deluq-kiosk/HdmiKiosk" ] || bad="$bad; removed the kiosk executable (hdmi-kiosk.sh copies it, and says so)"
check remove "$bad"

# A light-locker.desktop the user wrote is neither overwritten by install nor removed by remove.
printf '[Desktop Entry]\nName=mine\n' > "$T/$LOCKER"
board install
bad=""
grep -q 'Name=mine' "$T/$LOCKER" || bad="$bad; install overwrote the user's light-locker.desktop"
grep -q 'light-locker.desktop' "$T/out.txt" || bad="$bad; install didn't say it left it"
board remove
grep -q 'Name=mine' "$T/$LOCKER" 2>/dev/null || bad="$bad; remove removed the user's light-locker.desktop"
check users-own-file-kept "$bad"

# Compositing: the session turns xfwm4's off, noting once what it was; remove puts that back. Stand-ins on PATH: xset
# (nothing), xfconf-query (keeps the setting in a file, logs each call) and the kiosk (exits at once).
mkdir -p "$T/bin"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/xset"
printf '#!/bin/sh\necho "$*" >> "%s/xfconf.log"\ncase "$*" in *" -s "*) echo "${*##* -s }" > "%s/xfconf.value" ;; *) cat "%s/xfconf.value" ;; esac\n' \
	"$T" "$T" "$T" > "$T/bin/xfconf-query"
chmod +x "$T/bin/xset" "$T/bin/xfconf-query"
echo true > "$T/xfconf.value"
rm -f "$T/xfconf.log"
board install
printf '#!/bin/sh\nexit 0\n' > "$T/home/deluq-kiosk/HdmiKiosk"
chmod +x "$T/home/deluq-kiosk/HdmiKiosk"
session() { (cd "$T/home/deluq-kiosk" && PATH=$T/bin:$PATH HOME=$T/home sh ./kiosk-session.sh) > /dev/null 2>&1; }
session
bad=""
grep -qx 'false' "$T/xfconf.value" || bad="$bad; compositing not turned off"
grep -q -- '-c xfwm4 -p /general/use_compositing -s false' "$T/xfconf.log" 2>/dev/null || bad="$bad; not xfwm4's use_compositing"
session # a second session: compositing is already off, and what it was before the kiosk stays noted as on
PATH=$T/bin:$PATH board remove
grep -qx 'true' "$T/xfconf.value" || bad="$bad; remove didn't turn compositing back on ($(cat "$T/xfconf.value"))"
[ -z "$(find "$T/home/deluq-kiosk" -name 'compositing*')" ] || bad="$bad; remove left the noted setting"
check compositing-off-and-back "$bad"

# A board where compositing was already off before the kiosk: remove leaves it off.
echo false > "$T/xfconf.value"
board install
session
PATH=$T/bin:$PATH board remove
check compositing-left-as-it-was "$(grep -qx 'false' "$T/xfconf.value" || echo "; remove turned compositing on")"

rm -rf "$T"
exit $failed
