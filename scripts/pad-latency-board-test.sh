#!/bin/sh
# Checks pad-latency-board.sh without a board: a stand-in systemctl, sudo and deluq. The service is stopped before the first
# run and started again after the last, and also when a run fails or the script is stopped; each arm gets its settings; the
# user's card, share and settings are in no run.
cd "$(dirname "$0")" || exit 1
T=$(mktemp -d) || exit 1
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/home/deluge-run"
cat > "$T/bin/systemctl" <<EOF
#!/bin/sh
case \$1 in
is-active) cat "$T/state" ;;
stop) echo stop >> "$T/log"; echo inactive > "$T/state" ;;
start) echo start >> "$T/log"; echo active > "$T/state" ;;
esac
EOF
printf '#!/bin/sh\nshift\nexec "$@"\n' > "$T/bin/sudo"
cat > "$T/deluq" <<EOF
#!/bin/sh
echo "run once=\$DELUQ_NOTES_AT_ONCE whole=\$DELUQ_WHOLE_PERIODS hits=\$DELUQ_PAD_LATENCY card=\${HEADLESS_CARD##*/} share=\${DELUQ_SHARE-none} settings=\${DELUQ_SETTINGS-none}" >> "$T/log"
[ ! -e "$T/fail" ] || { echo "no such song"; exit 1; }
[ ! -e "$T/hang" ] || { trap 'echo "deluq stopped" >> "$T/log"; exit 0' TERM; touch "$T/running"; while :; do sleep 0.1; done; }
echo "pad latency: 5 hits heard"; echo "pad to sound 1"; echo "each hit: x"
EOF
chmod +x "$T/bin/systemctl" "$T/bin/sudo" "$T/deluq"
: > "$T/pad.img"
failed=0
# check <name> <expected log> <expected exit> <actual exit>
check() {
	if [ "$(cat "$T/log" 2> /dev/null)" = "$2" ] && [ "$3" = "$4" ]; then echo "PASS $1"
	else echo "FAIL $1 (exit $4)"; cat "$T/log" "$T/said"; failed=1; fi
}
go() { PATH="$T/bin:$PATH" HOME="$T/home" sh ./pad-latency-board.sh "$T/deluq" "$T/pad.img" "$T/out" "$@" > "$T/said" 2>&1; }
line() { echo "run once=$1 whole=$2 hits=$3 card=pad.img share=none settings=none"; }

echo active > "$T/state"; rm -f "$T/log"
go; code=$?
check "three arms, the service stopped and started again" "stop
$(line 0 0 3000)
$(line 1 0 3000)
$(line 1 1 3000)
start" 0 $code

echo inactive > "$T/state"; rm -f "$T/log"
ARMS=whole go 200; code=$?
check "a service that wasn't running stays so" "$(line 0 1 200)" 0 $code

echo active > "$T/state"; rm -f "$T/log"; touch "$T/fail"
ARMS=today go 10; code=$?
rm -f "$T/fail"
check "a run that fails: said, and the service started again" "stop
$(line 0 0 10)
start" 1 $code

for signal in TERM HUP; do
	echo active > "$T/state"; rm -f "$T/log" "$T/running"; touch "$T/hang"
	(PATH="$T/bin:$PATH" HOME="$T/home" ARMS=today exec sh ./pad-latency-board.sh "$T/deluq" "$T/pad.img" "$T/out" 10) > "$T/said" 2>&1 &
	pid=$!
	n=0; while [ ! -e "$T/running" ] && [ $n -lt 100 ]; do sleep 0.1; n=$((n + 1)); done
	kill -$signal $pid; wait $pid; code=$?
	rm -f "$T/hang"
	want=143; [ $signal = TERM ] || want=129
	check "stopped by $signal: deluq stopped first, then the service started" "stop
$(line 0 0 10)
deluq stopped
start" $want $code
done

rm -f "$T/log"
ARMS=never go 10; code=$?
check "an arm it doesn't know: nothing done" "" 2 $code
exit $failed
