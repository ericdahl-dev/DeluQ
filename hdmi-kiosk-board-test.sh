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
TUNING=root/etc/systemd/system/deluq-tuning.service
WIFI=root/etc/systemd/system/deluq-wifi-core.service
TUNING_SH=root/usr/local/lib/deluq/board-tuning.sh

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
printf '#!/bin/sh\necho tuning > /dev/null\n' > "$T/home/deluq-kiosk/board-tuning.sh"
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
for l in "^User=arduino$" "^After=sound.target time-sync.target deluq-tuning.service$" "^Wants=time-sync.target deluq-tuning.service$" "^Environment=HEADLESS_AUDIO=auto$" "^Environment=HEADLESS_CARD=$T/home/deluq-kiosk/card.img$" \
	"^Environment=HEADLESS_PUSH2_DISPLAY=1$" "^Environment=HEADLESS_HDMI_MIRROR=1$" \
	"^Environment=DELUQ_SHARE=$T/home/deluq-share$" "^Environment=DELUQ_SETTINGS=$T/home/deluq-kiosk/settings.flash$" \
	"^Environment=DELUQ_PUSH_PALETTE=$T/home/deluq-kiosk/push-palette.txt$" "^CPUAffinity=0-2$" "^LimitRTPRIO=95$" "^LimitMEMLOCK=infinity$" \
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
# om6114nb: flock can't make the folder its lock is in, so on a fresh board the engine would never start.
[ -d "$T/home/deluge-run" ] || bad="$bad; no ~/deluge-run for the board's lock"
check kiosk-only "$bad"

# The board's tuning (1bh1qsw7): a oneshot unit that runs board-tuning.sh apply as root before the engine starts, and
# revert when it stops; enabled, and restarted so a redeploy applies the new script. Root runs its own copy of the
# script (in /usr/local/lib/deluq), not the one in the user's folder, which the user can write.
bad=""
[ -f "$T/$TUNING" ] || bad="$bad; no $TUNING"
cmp -s "$T/$TUNING_SH" "$T/home/deluq-kiosk/board-tuning.sh" || bad="$bad; board-tuning.sh not installed as $TUNING_SH"
for l in "^Type=oneshot$" "^RemainAfterExit=yes$" "^Before=deluq-engine.service$" \
	"^ExecStart=/bin/sh $T/$TUNING_SH apply$" \
	"^ExecStop=/bin/sh $T/$TUNING_SH revert$" "^WantedBy=multi-user.target$"; do
	grep -q -- "$l" "$T/$TUNING" 2>/dev/null || bad="$bad; tuning unit has no '$l'"
done
grep -q '^User=' "$T/$TUNING" 2>/dev/null && bad="$bad; the tuning unit isn't root's (sysfs needs it)"
grep -qx 'enable deluq-tuning.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the tuning unit not enabled"
grep -qx 'restart deluq-tuning.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the tuning unit not restarted"
check kiosk-only-tuning "$bad"

# The Wi-Fi driver's receive thread (do48d05c): a unit that lives as long as the engine's, enabled before the engine is
# restarted, which starts it. The engine's own unit is what keeps the engine off that core.
bad=""
for l in "^BindsTo=deluq-engine.service$" "^After=deluq-engine.service$" "^WantedBy=deluq-engine.service$" \
	"^ExecStart=/bin/sh $T/$TUNING_SH wifi$" "^ExecStopPost=/bin/sh $T/$TUNING_SH wifi-off$"; do
	grep -q -- "$l" "$T/$WIFI" 2>/dev/null || bad="$bad; Wi-Fi unit has no '$l'"
done
[ "$(grep -x 'enable deluq-wifi-core.service\|restart deluq-engine.service' "$T/systemctl.log" | tr '\n' '/')" = \
	"enable deluq-wifi-core.service/restart deluq-engine.service/" ] || bad="$bad; not enabled before the engine starts"
check kiosk-only-wifi-core "$bad"

# A tuning that fails to start doesn't stop the deploy: the engine's service is still written and restarted.
mv "$T/bin/systemctl" "$T/systemctl.real"
printf '#!/bin/sh\necho "$*" >> "%s/systemctl.log"\n[ "$*" = "restart deluq-tuning.service" ] && exit 1\nexit 0\n' "$T" > "$T/bin/systemctl"
chmod +x "$T/bin/systemctl"
rm -f "$T/systemctl.log"
bad=""
sysd kiosk-only || bad="$bad; kiosk-only failed ($(tail -1 "$T/out.txt"))"
grep -qx 'restart deluq-engine.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the engine's service not restarted"
grep -q 'deluq-tuning' "$T/out.txt" || bad="$bad; didn't say the tuning failed"
check kiosk-only-tuning-fails-engine-still-starts "$bad"
mv "$T/systemctl.real" "$T/bin/systemctl"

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
[ -e "$T/$TUNING" ] && bad="$bad; $TUNING left"
[ -e "$T/$WIFI" ] && bad="$bad; $WIFI left"
[ -e "$T/$TUNING_SH" ] && bad="$bad; $TUNING_SH left"
grep -qx 'disable --now deluq-tuning.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the tuning unit not stopped (reverted) and disabled"
grep -qx 'restart lightdm' "$T/systemctl.log" 2>/dev/null || bad="$bad; now didn't restart lightdm"
desktop=$(listing)
rm -rf "${T:?}/root" "${T:?}/home"
mkdir -p "$T/root/etc/lightdm" "$T/home/deluq-kiosk"
printf '#!/bin/sh\necho tuning > /dev/null\n' > "$T/home/deluq-kiosk/board-tuning.sh"
sysd install
[ "$desktop" = "$(listing)" ] || bad="$bad; desktop doesn't leave what install does"
check desktop-is-one-command-back "$bad"

# kiosk-only again after desktop, then remove: nothing of either is left, and the service is stopped.
echo "saved settings" > "$T/home/deluq-kiosk/settings.flash"
echo "factory colors" > "$T/home/deluq-kiosk/push-palette.txt"
sysd kiosk-only
sysd desktop
sysd kiosk-only
rm -f "$T/systemctl.log"
sysd remove
bad=""
# nsapv3zr: the Deluge's saved settings are the engine's to write; no step of this script touches them.
[ "$(cat "$T/home/deluq-kiosk/settings.flash")" = "saved settings" ] || bad="$bad; the saved settings changed or gone"
[ "$(cat "$T/home/deluq-kiosk/push-palette.txt")" = "factory colors" ] || bad="$bad; the Push 2's colors changed or gone"
for f in $LIGHTDM $KIOSK $LOCKER $APPLAB $SESSION $XSESSION $ONLY $SERVICE; do [ -e "$T/$f" ] && bad="$bad; $f left"; done
grep -qx 'disable --now deluq-engine.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the engine's service not stopped"
[ -e "$T/$TUNING" ] && bad="$bad; $TUNING left"
[ -e "$T/$WIFI" ] && bad="$bad; $WIFI left"
grep -qx 'disable --now deluq-tuning.service' "$T/systemctl.log" 2>/dev/null || bad="$bad; the tuning unit not stopped (reverted)"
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
# which sizes the screen to it; the kiosk then starts again at that size). It reads the kernel's connector status
# (DELUQ_DRM, /sys/class/drm, here a fake folder: card0-DP-1 and card0-HDMI-A-2, always disconnected) every 0.1 s, and
# calls xrandr only when a status changes. A stand-in xrandr logs each call; --current prints xrandr.out, or fails once
# if xrandr.fail is there; --auto gives DP-1 its mode (unless xrandr.nomode is there: a monitor whose EDID can't be
# read), --off takes it away. DP-1's line on with its mode is the board's own (xrandr --current, 2026-12-21); off, it
# follows xrandr's format (the board can't be put in that state by reading it).
DP_ON='DP-1 connected primary 1920x1080+0+0 (normal left inverted right x axis y axis) 340mm x 190mm'
DP_OFF='DP-1 connected (normal left inverted right x axis y axis)'
xrandr_listing() { # xrandr_listing <DP-1's line>
	printf '%s\n' 'Screen 0: minimum 320 x 200, current 1024 x 768, maximum 16383 x 16383' "$1" \
		'   1920x1080     60.00 +  50.00' 'HDMI-2 disconnected (normal left inverted right x axis y axis)' > "$T/xrandr.out"
}
cat > "$T/bin/xrandr" <<-XR
	#!/bin/sh
	echo "\$*" >> "$T/xrandr.log"
	case "\$*" in
	--current)
		if [ -f "$T/xrandr.fail" ]; then rm -f "$T/xrandr.fail"; exit 1; fi
		cat "$T/xrandr.out" ;;
	"--output DP-1 --auto") [ -f "$T/xrandr.nomode" ] || sed -i 's/^DP-1 connected (.*/$DP_ON/' "$T/xrandr.out" ;;
	"--output DP-1 --off") sed -i 's/^DP-1 connected .*/$DP_OFF/' "$T/xrandr.out" ;;
	esac
	XR
chmod +x "$T/bin/xrandr"
# The watch sleeps WATCH_SECONDS (DELUQ_WATCH_SECONDS) between its looks, and a stand-in sleep on PATH counts those sleeps: the
# watch calls it after each look, so a count that has risen is a look done. A change of status is waited for in looks,
# not in seconds (tm1efam6): on a slow runner a pretend monitor that changed after a fixed time could be plugged back
# before the watch had looked at it unplugged, and the watch then rightly saw nothing. Only a sleep of exactly that long is
# counted; the stand-in kiosk below waits with 0.05.
WATCH_SECONDS=0.1
REAL_SLEEP=$(command -v sleep)
cat > "$T/bin/sleep" <<-SL
	#!/bin/sh
	[ "\$1" != $WATCH_SECONDS ] || echo >> "$T/looks"
	exec $REAL_SLEEP "\$@"
	SL
chmod +x "$T/bin/sleep"
# looks_done: how many sleeps of the watch so far.
looks_done() { wc -l < "$T/looks" 2> /dev/null || echo 0; }
# The longest the pretend monitor waits for the watch to look, in seconds, before the test fails (a hung watch).
LOOK_LIMIT=12
# wait_looks <n>: waits until the watch has slept n times more than it has now. One look may have read DP-1 just before
# the status was written, so after a write the caller asks for 2: the second look began after it. False, and a note in
# $T/watch-timeout, if the watch didn't in LOOK_LIMIT seconds.
wait_looks() {
	want=$(( $(looks_done) + $1 ))
	until=$(( $(date +%s) + LOOK_LIMIT ))
	while [ "$(looks_done)" -lt "$want" ]; do
		if [ "$(date +%s)" -ge "$until" ]; then
			echo "the watch made no look in $LOOK_LIMIT s (waiting for look $want, at $(looks_done))" > "$T/watch-timeout"
			return 1
		fi
		$REAL_SLEEP 0.05
	done
}
# watch_session <DP-1's status at the start> [<status>]...: a kiosk-only session. The watch has looked at the first status
# before DP-1 becomes each next one, and at the last before the session ends. watch_bad is set if the watch never looked.
watch_session() {
	rm -rf "${T:?}/home" "${T:?}/drm" "$T/looks" "$T/watch-timeout" "$T/states-done"
	watch_bad=""
	mkdir -p "$T/home/deluq-kiosk" "$T/drm/card0-DP-1" "$T/drm/card0-HDMI-A-2"
	echo disconnected > "$T/drm/card0-HDMI-A-2/status"
	echo "$1" > "$T/drm/card0-DP-1/status"
	shift
	sysd kiosk-only
	: > "$T/xrandr.log"
	# The stand-in kiosk's second run ends the session, but not before the pretend monitor has gone through its states.
	printf '#!/bin/sh\nsleep 1\nn=$(($(cat runs 2>/dev/null || echo 0) + 1)); echo $n > runs\n[ $n -ge 2 ] || exit 0\ni=0; while [ ! -e "%s/states-done" ] && [ $i -lt 300 ]; do sleep 0.05; i=$((i + 1)); done\nkill $PPID\nexit 0\n' \
		"$T" > "$T/home/deluq-kiosk/HdmiKiosk"
	chmod +x "$T/home/deluq-kiosk/HdmiKiosk"
	(
		wait_looks 1 && while [ $# -ge 1 ]; do
			echo "$1" > "$T/drm/card0-DP-1/status"; shift
			wait_looks 2 || break
		done
		: > "$T/states-done"
	) &
	(cd "$T/home/deluq-kiosk" && PATH=$T/bin:$PATH HOME=$T/home DELUQ_DRM=$T/drm DELUQ_WATCH_SECONDS=$WATCH_SECONDS \
		timeout 30 sh ./kiosk-only-session.sh; true) > /dev/null 2>&1
	wait
	sleep 0.5
	[ ! -f "$T/watch-timeout" ] || watch_bad="; $(cat "$T/watch-timeout")"
}
outputs_set() { grep -- '--output' "$T/xrandr.log" 2>/dev/null | tr '\n' ','; }
said() { grep -c "monitor watch: DP-1 $1" "$T/home/deluq-kiosk/kiosk.log" 2>/dev/null; }

# After boot: no monitor, then one plugged in; X leaves its output off. Turned on once, said once; HDMI-2 untouched;
# the watch ends with the session.
xrandr_listing "$DP_OFF"
watch_session disconnected connected
bad="$watch_bad"
[ "$(outputs_set)" = "--output DP-1 --auto," ] || bad="$bad; not exactly one xrandr --output DP-1 --auto ($(outputs_set))"
grep -q 'HDMI' "$T/xrandr.log" && bad="$bad; touched HDMI-2, which is disconnected"
[ "$(said 'is plugged in')" = 1 ] || bad="$bad; kiosk.log doesn't say once that DP-1 was plugged in"
calls=$(wc -l < "$T/xrandr.log")
echo disconnected > "$T/drm/card0-DP-1/status"
sleep 0.5
[ "$calls" = "$(wc -l < "$T/xrandr.log")" ] || bad="$bad; the watch goes on after the session ended"
check kiosk-only-turns-a-late-monitor-on "$bad"

# Plugged back: X keeps DP-1's mode while it is unplugged. Its mode is set afresh once (--off, then --auto), so the
# monitor gets a picture whatever the link did meanwhile.
xrandr_listing "$DP_ON"
watch_session connected disconnected connected
bad="$watch_bad"
[ "$(outputs_set)" = "--output DP-1 --off,--output DP-1 --auto," ] || bad="$bad; not DP-1 off then on, once ($(outputs_set))"
[ "$(said 'is plugged back')" = 1 ] || bad="$bad; kiosk.log doesn't say once that DP-1 was plugged back"
check kiosk-only-turns-a-replugged-monitor-on "$bad"

# A monitor there from boot, on: the watch leaves it alone (no blink at every boot), and asks xrandr once.
xrandr_listing "$DP_ON"
watch_session connected
bad="$watch_bad"
[ -z "$(outputs_set)" ] || bad="$bad; set outputs: $(outputs_set)"
[ "$(wc -l < "$T/xrandr.log")" -le 1 ] || bad="$bad; called xrandr $(wc -l < "$T/xrandr.log") times"
check kiosk-only-leaves-a-monitor-on-alone "$bad"

# A monitor whose mode X can't set (its EDID unread): turned on once and said once, not again at every look.
xrandr_listing "$DP_OFF"
touch "$T/xrandr.nomode"
watch_session disconnected connected
rm -f "$T/xrandr.nomode"
bad="$watch_bad"
[ "$(outputs_set)" = "--output DP-1 --auto," ] || bad="$bad; not exactly one xrandr --output DP-1 --auto ($(outputs_set))"
[ "$(wc -l < "$T/xrandr.log")" -le 2 ] || bad="$bad; called xrandr $(wc -l < "$T/xrandr.log") times"
[ "$(grep -c 'monitor watch' "$T/home/deluq-kiosk/kiosk.log")" = 1 ] || bad="$bad; said it more than once"
check kiosk-only-tries-a-modeless-monitor-once "$bad"

# xrandr failing once (X busy) doesn't end the watch: it tries again at its next look.
xrandr_listing "$DP_OFF"
touch "$T/xrandr.fail"
watch_session disconnected connected
bad="$watch_bad"
[ ! -f "$T/xrandr.fail" ] || bad="$bad; xrandr never called"
[ "$(outputs_set)" = "--output DP-1 --auto," ] || bad="$bad; not turned on after xrandr failed once ($(outputs_set))"
check kiosk-only-watch-outlives-an-xrandr-failure "$bad"
rm -rf "$T/bin/xrandr" "$T/xrandr.out" "$T/xrandr.log" "$T/xrandr.fail" "${T:?}/drm"

# install removes the shared memory engines from before version 6 left, by their names, and nothing else in /dev/shm.
mkdir -p "$T/root/dev/shm"
touch "$T/root/dev/shm/deluq-hdmi-mirror-3" "$T/root/dev/shm/deluq-hdmi-mirror-4" "$T/root/dev/shm/deluq-hdmi-mirror-5" \
	"$T/root/dev/shm/deluq-hdmi-mirror-6" "$T/root/dev/shm/other"
board install
bad=""
[ -e "$T/root/dev/shm/deluq-hdmi-mirror-3" ] && bad="$bad; deluq-hdmi-mirror-3 left"
[ -e "$T/root/dev/shm/deluq-hdmi-mirror-4" ] && bad="$bad; deluq-hdmi-mirror-4 left"
[ -e "$T/root/dev/shm/deluq-hdmi-mirror-5" ] && bad="$bad; deluq-hdmi-mirror-5 left"
[ -e "$T/root/dev/shm/deluq-hdmi-mirror-6" ] || bad="$bad; removed deluq-hdmi-mirror-6, today's"
[ -e "$T/root/dev/shm/other" ] || bad="$bad; removed another file in /dev/shm"
board install
grep -qE 'mirror-[345]' "$T/out.txt" && bad="$bad; a second install talks of an old mirror"
check stale-mirror-removed "$bad"
board remove

rm -rf "$T"
exit $failed
