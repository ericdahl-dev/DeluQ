#!/bin/sh
# Checks address-check.sh: a published file with a home-network (RFC 1918), carrier-NAT or tailnet address fails, and
# public addresses and version numbers pass. Needs only sh and grep.
# Usage: scripts/address-check-test.sh
cd "$(dirname "$0")" || exit 1
CHECK=$PWD/address-check.sh
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
failed=0

# expect <pass|fail> <name> <the file's text>
expect() {
	want=$1 name=$2
	printf '%s\n' "$3" > "$tmp/doc.md"
	if sh "$CHECK" "$tmp/doc.md" > /dev/null 2>&1; then got=pass; else got=fail; fi
	if [ "$got" = "$want" ]; then
		echo "ok: $name"
	else
		echo "FAIL: $name (wanted $want, got $got)"
		failed=1
	fi
}

expect fail "a share path with a home-network address" 'Connect to `smb://192.168.50.20/deluq-share`.'
expect fail "a Windows share path" 'Type `\\192.168.50.20\deluq-share` in Explorer.'
expect fail "a 10. address" "ssh arduino@10.0.0.12"
expect fail "a 172.16 to 172.31 address" "at 172.20.1.5 now"
expect fail "a tailnet (100.64/10) address" "tailnet 100.92.78.10"
expect fail "an address at the start of a line" "192.168.1.1 is the router"
expect pass "the board written as <board>" 'Connect to `smb://<board>/deluq-share`.'
expect pass "public addresses" "8.8.8.8 and 1.1.1.1"
expect pass "just outside the private ranges" "172.15.0.1 172.32.0.1 100.63.0.1 100.128.0.1 192.169.1.1"
expect pass "a version number" "macOS 10.15.7"
if sh "$CHECK" "$tmp/missing.md" > /dev/null 2>&1; then echo "FAIL: a missing file passes"; failed=1; else echo "ok: a missing file fails"; fi

# The failure message names the file and line, and doesn't print the address.
printf 'ok\nssh me@192.168.77.88\n' > "$tmp/doc.md"
said=$(sh "$CHECK" "$tmp/doc.md" 2>&1)
case $said in *192.168.77.88*) echo "FAIL: the message prints the address"; failed=1 ;; *"doc.md:2: "*) echo "ok: the message gives the line, not the address" ;; *) echo "FAIL: the message has no line number: $said"; failed=1 ;; esac

[ $failed = 0 ] && echo "address-check-test: all passed" || echo "address-check-test: FAILED"
exit $failed
