#!/bin/sh
# Checks hdmi-kiosk-board.sh (the board's side of hdmi-kiosk.sh) in a scratch folder: KIOSK_ROOT stands in for / and
# HOME for the board user's home, with no sudo and no lightdm (a stand-in systemctl on PATH logs its calls). install
# twice leaves the same files; remove takes away exactly what install wrote, and never a file it didn't write.
# kiosk-only (1eik2uul) boots a kiosk-only X session and the engine's service instead of the desktop; desktop takes
# the board back to the desktop with the kiosk over it (what install sets up), in one command.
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
XSESSION=root/usr/share/xsessions/deluq-kiosk.desktop
ONLY=home/deluq-kiosk/kiosk-only-session.sh
SERVICE=root/etc/systemd/system/deluq-engine.service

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

# kiosk-only: lightdm logs the user into the kiosk-only session (no Xfce, no window manager), and the engine starts at
# boot as a system service, holding the board's lock while it plays. The desktop's files stay, for desktop to go back to.
rm -rf "${T:?}/root" "${T:?}/home" "$T/systemctl.log"
mkdir -p "$T/root/etc/lightdm" "$T/home/deluq-kiosk"
printf '#!/bin/sh\necho "$*" >> "%s/systemctl.log"\n' "$T" > "$T/bin/systemctl"
chmod +x "$T/bin/systemctl"
sysd() { PATH=$T/bin:$PATH board "$@"; }
bad=""
sysd kiosk-only || bad="$bad; kiosk-only failed ($(tail -1 "$T/out.txt"))"
for f in $LIGHTDM $KIOSK $LOCKER $APPLAB $SESSION $XSESSION $ONLY $SERVICE; do [ -f "$T/$f" ] || bad="$bad; no $f"; done
grep -q '^autologin-user=arduino$' "$T/$LIGHTDM" 2>/dev/null || bad="$bad; no autologin-user=arduino"
grep -q '^autologin-session=deluq-kiosk$' "$T/$LIGHTDM" 2>/dev/null || bad="$bad; autologin isn't into the deluq-kiosk session"
grep -q '^xserver-command=X -s 0 -dpms$' "$T/$LIGHTDM" 2>/dev/null || bad="$bad; X not started with blanking off"
grep -q "^Exec=$T/home/deluq-kiosk/kiosk-only-session.sh$" "$T/$XSESSION" 2>/dev/null || bad="$bad; the session doesn't run kiosk-only-session.sh"
[ -x "$T/$ONLY" ] || bad="$bad; kiosk-only-session.sh not executable"
grep -q 'xset -dpms' "$T/$ONLY" 2>/dev/null || bad="$bad; the kiosk-only session doesn't turn blanking off"
grep -qE 'startxfce4|xfwm4|xfconf' "$T/$ONLY" 2>/dev/null && bad="$bad; the kiosk-only session starts Xfce"
for l in "^User=arduino$" "^Environment=HEADLESS_AUDIO=hw:EVO4$" "^Environment=HEADLESS_CARD=$T/home/deluq-kiosk/card.img$" \
	"^Environment=HEADLESS_PUSH2_DISPLAY=1$" "^Environment=HEADLESS_HDMI_MIRROR=1$" "^LimitRTPRIO=95$" "^LimitMEMLOCK=infinity$" \
	"^ExecStart=/usr/bin/flock $T/home/deluge-run/.board.lock $T/home/deluq-kiosk/deluq$" \
	"^Restart=always$" "^WantedBy=multi-user.target$"; do
	grep -q -- "$l" "$T/$SERVICE" 2>/dev/null || bad="$bad; service has no '$l'"
done
# drxaap06: the engine's own program, which plays until the service stops it: no test runner, no run length.
grep -qE 'HeadlessTests|HEADLESS_PLAY_SECONDS' "$T/$SERVICE" 2>/dev/null && bad="$bad; the service still runs a test, or for a set time"
grep -qx 'daemon-reload' "$T/systemctl.log" 2>/dev/null || bad="$bad; no systemctl daemon-reload"
# enable --now leaves a service that is already running as it is: a redeploy would keep the old deluq. So it is
# enabled, then restarted (which starts it if it isn't running).
grep -qx 'enable deluq-engine.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the engine's service not enabled"
grep -qx 'restart deluq-engine.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the engine's service not restarted (a redeploy keeps the old deluq)"
grep -q 'restart lightdm' "$T/systemctl.log" 2>/dev/null && bad="$bad; restarted lightdm without being asked"
check kiosk-only "$bad"

before=$(listing)
sysd kiosk-only
check kiosk-only-twice "$([ "$before" = "$(listing)" ] || echo "; files changed")"

# desktop: one command back to what install sets up, the engine's service stopped and gone; with now, lightdm restarts
# so it shows at once.
rm -f "$T/systemctl.log"
sysd desktop now
bad=""
for f in $XSESSION $ONLY $SERVICE; do [ -e "$T/$f" ] && bad="$bad; $f left"; done
for f in $LIGHTDM $KIOSK $LOCKER $APPLAB $SESSION; do [ -f "$T/$f" ] || bad="$bad; no $f"; done
grep -q '^autologin-session=' "$T/$LIGHTDM" 2>/dev/null && bad="$bad; still logs into the kiosk-only session"
grep -qx 'disable --now deluq-engine.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the engine's service not stopped and disabled"
grep -qx 'restart lightdm' "$T/systemctl.log" 2>/dev/null || bad="$bad; now didn't restart lightdm"
desktop=$(listing)
rm -rf "${T:?}/root" "${T:?}/home"
mkdir -p "$T/root/etc/lightdm" "$T/home/deluq-kiosk"
sysd install
[ "$desktop" = "$(listing)" ] || bad="$bad; desktop doesn't leave what install does"
check desktop-is-one-command-back "$bad"

# kiosk-only again after desktop, then remove: nothing of either is left, and the service is stopped.
sysd kiosk-only
rm -f "$T/systemctl.log"
sysd remove
bad=""
for f in $LIGHTDM $KIOSK $LOCKER $APPLAB $SESSION $XSESSION $ONLY $SERVICE; do [ -e "$T/$f" ] && bad="$bad; $f left"; done
grep -qx 'disable --now deluq-engine.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the engine's service not stopped"
check remove-after-kiosk-only "$bad"

# An engine service install didn't write is neither overwritten nor stopped.
mkdir -p "$T/root/etc/systemd/system"
printf '[Unit]\nDescription=mine\n' > "$T/$SERVICE"
rm -f "$T/systemctl.log"
sysd kiosk-only
sysd desktop
bad=""
grep -q 'Description=mine' "$T/$SERVICE" || bad="$bad; overwrote or removed the user's deluq-engine.service"
grep -q 'deluq-engine' "$T/systemctl.log" 2>/dev/null && bad="$bad; enabled or stopped a service it didn't write"
check users-own-service-kept "$bad"
rm -f "$T/$SERVICE"

# The kiosk-only session starts the kiosk again whenever it ends: there is no desktop under it. A stand-in kiosk counts
# its runs and, on the third, ends the session.
rm -rf "${T:?}/home"
mkdir -p "$T/home/deluq-kiosk"
sysd kiosk-only
printf '#!/bin/sh\nn=$(($(cat runs 2>/dev/null || echo 0) + 1)); echo $n > runs; [ $n -lt 3 ] || kill $PPID\nexit 0\n' \
	> "$T/home/deluq-kiosk/HdmiKiosk"
chmod +x "$T/home/deluq-kiosk/HdmiKiosk"
(cd "$T/home/deluq-kiosk" && PATH=$T/bin:$PATH HOME=$T/home timeout 20 sh ./kiosk-only-session.sh; true) > /dev/null 2>&1
check kiosk-only-restarts-the-kiosk "$([ "$(cat "$T/home/deluq-kiosk/runs" 2>/dev/null)" = 3 ] ||
	echo "; ran $(cat "$T/home/deluq-kiosk/runs" 2>/dev/null || echo 0) times, not 3")"

# x2wc6nsg: the kiosk-only session's watch turns on a monitor plugged in after boot or plugged back (xrandr --auto,
# which sizes the screen to it; the kiosk then starts again at that size). A stand-in xrandr logs each call and prints
# a listing: xrandr.before for its first 3 listings, if there is one, then xrandr.out; turning DP-1 on (--auto) puts
# its mode into xrandr.out. The listings follow xrandr's format, not a capture of the board (which can't be put in
# these states by reading it). HDMI-2 is always disconnected.
# watch_session: a kiosk-only session of about 2 s, the watch looking every 0.1 s.
xrandr_listing() { # xrandr_listing <file> <DP-1's line>
	printf '%s\n' 'Screen 0: minimum 320 x 200, current 1024 x 768, maximum 16383 x 16383' "$2" \
		'   1920x1080     60.00 +  50.00' 'HDMI-2 disconnected (normal left inverted right x axis y axis)' > "$1"
}
watch_session() {
	rm -rf "${T:?}/home"
	mkdir -p "$T/home/deluq-kiosk"
	sysd kiosk-only
	cat > "$T/bin/xrandr" <<-XR
	#!/bin/sh
	echo "\$*" >> "$T/xrandr.log"
	case "\$*" in
	"--output DP-1 --auto") sed -i 's/^DP-1 connected (/DP-1 connected 1920x1080+0+0 (/' "$T/xrandr.out" ;;
	--output*) ;;
	*)
		n=\$((\$(cat "$T/xrandr.n" 2>/dev/null || echo 0) + 1)); echo \$n > "$T/xrandr.n"
		if [ -f "$T/xrandr.before" ] && [ \$n -le 3 ]; then cat "$T/xrandr.before"; else cat "$T/xrandr.out"; fi ;;
	esac
	XR
	chmod +x "$T/bin/xrandr"
	: > "$T/xrandr.log"
	rm -f "$T/xrandr.n"
	printf '#!/bin/sh\nsleep 1\nn=$(($(cat runs 2>/dev/null || echo 0) + 1)); echo $n > runs; [ $n -lt 2 ] || kill $PPID\nexit 0\n' \
		> "$T/home/deluq-kiosk/HdmiKiosk"
	chmod +x "$T/home/deluq-kiosk/HdmiKiosk"
	(cd "$T/home/deluq-kiosk" && PATH=$T/bin:$PATH HOME=$T/home DELUQ_WATCH_SECONDS=0.1 timeout 20 sh ./kiosk-only-session.sh; true) \
		> /dev/null 2>&1
	sleep 0.5
}
outputs_set() { grep -- '--output' "$T/xrandr.log" 2>/dev/null | tr '\n' ','; }

# After boot: DP-1 connected but off (X found no monitor at boot). Turned on once, and the watch then reads X's
# outputs as they stand (--current), and ends with the session.
rm -f "$T/xrandr.before"
xrandr_listing "$T/xrandr.out" 'DP-1 connected (normal left inverted right x axis y axis)'
watch_session
bad=""
[ "$(outputs_set)" = "--output DP-1 --auto," ] || bad="$bad; not exactly one xrandr --output DP-1 --auto ($(outputs_set))"
grep -q 'HDMI-2' "$T/xrandr.log" && bad="$bad; touched HDMI-2, which is disconnected"
[ "$(grep -c '^--current$' "$T/xrandr.log")" -ge 3 ] || bad="$bad; the watch didn't keep looking with xrandr --current"
grep -q 'DP-1' "$T/home/deluq-kiosk/kiosk.log" 2>/dev/null || bad="$bad; kiosk.log doesn't say DP-1 was turned on"
calls=$(wc -l < "$T/xrandr.log")
sleep 0.5
[ "$calls" = "$(wc -l < "$T/xrandr.log")" ] || bad="$bad; the watch goes on after the session ended"
check kiosk-only-turns-a-late-monitor-on "$bad"

# Plugged back: X keeps DP-1's mode while it is unplugged (disconnected 1920x1080+0+0), then it is connected again.
# Its mode is set afresh once (--off, then --auto), so the monitor gets a picture whatever the link did meanwhile.
xrandr_listing "$T/xrandr.before" 'DP-1 disconnected 1920x1080+0+0 (normal left inverted right x axis y axis) 0mm x 0mm'
xrandr_listing "$T/xrandr.out" 'DP-1 connected primary 1920x1080+0+0 (normal left inverted right x axis y axis) 340mm x 190mm'
watch_session
bad=""
[ "$(outputs_set)" = "--output DP-1 --off,--output DP-1 --auto," ] || bad="$bad; not DP-1 off then on, once ($(outputs_set))"
grep -q 'plugged back' "$T/home/deluq-kiosk/kiosk.log" 2>/dev/null || bad="$bad; kiosk.log doesn't say DP-1 was plugged back"
check kiosk-only-turns-a-replugged-monitor-on "$bad"

# A monitor there from boot, on: the watch leaves it alone (no blink at every boot).
rm -f "$T/xrandr.before"
watch_session
check kiosk-only-leaves-a-monitor-on-alone "$([ -z "$(outputs_set)" ] || echo "; set outputs: $(outputs_set)")"
rm -f "$T/bin/xrandr" "$T/xrandr.before" "$T/xrandr.out" "$T/xrandr.n" "$T/xrandr.log"

# install removes the shared memory an engine from before version 4 left, by its one name, and nothing else in
# /dev/shm.
mkdir -p "$T/root/dev/shm"
touch "$T/root/dev/shm/deluq-hdmi-mirror-3" "$T/root/dev/shm/deluq-hdmi-mirror-4" "$T/root/dev/shm/other"
board install
bad=""
[ -e "$T/root/dev/shm/deluq-hdmi-mirror-3" ] && bad="$bad; deluq-hdmi-mirror-3 left"
[ -e "$T/root/dev/shm/deluq-hdmi-mirror-4" ] || bad="$bad; removed deluq-hdmi-mirror-4, today's"
[ -e "$T/root/dev/shm/other" ] || bad="$bad; removed another file in /dev/shm"
board install
grep -q 'mirror-3' "$T/out.txt" && bad="$bad; a second install talks of mirror-3"
check stale-mirror-removed "$bad"
board remove

rm -rf "$T"
exit $failed
