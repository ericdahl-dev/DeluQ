#!/bin/sh
# The address check: the files the public site is built from (docs/manual.md, the README, site/*.html) never hold a
# home-network (RFC 1918: 10/8, 172.16/12, 192.168/16), carrier-NAT or tailnet (100.64/10) address, such as the
# board's or its share's. Write <board> instead. site/build.py checks the built site the same way.
# Exit 0 passes; 1 fails and prints the file and line number of each line with one (never the address, which
# would land in a public CI log), or a file that isn't there.
# Usage: sh scripts/address-check.sh FILE...
# Tests: scripts/address-check-test.sh.
PRIVATE='(^|[^0-9.])(10\.[0-9]{1,3}|192\.168|172\.(1[6-9]|2[0-9]|3[01])|100\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7]))\.[0-9]{1,3}\.[0-9]{1,3}($|[^0-9]|\.($|[^0-9]))'
status=0
for f in "$@"; do
	if [ ! -f "$f" ]; then
		echo "address-check: $f: not there"
		status=1
	elif hits=$(grep -nE "$PRIVATE" "$f"); then
		printf '%s\n' "$hits" | cut -d: -f1 | sed "s|^|$f:|; s|\$|: private network address|"
		status=1
	fi
done
[ $status = 0 ] || echo "address-check: private network addresses above; write <board> instead"
exit $status
