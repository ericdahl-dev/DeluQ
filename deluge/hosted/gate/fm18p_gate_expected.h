/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What each factory tone's gate script (fm18p_gate.h) hashes to, and its loudest sample, in fm1-8p's own tree at the
 * pin (../fm1-8p/PIN.md), compiled its own way (cc -O2 -g, x86-64): made by gate-reference.sh, never by hand and
 * never from DeluQ's build. A hash that moves at a new pin is a sound change. */
#ifndef FM18P_GATE_EXPECTED_H
#define FM18P_GATE_EXPECTED_H
#include <stdint.h>
static const struct {
	const char* id;
	uint64_t hash;
	int32_t peak;
} fm18p_gate_expected[] = {
	{"factory-01", 0x3ae39bb283086c01ull, 24103},
	{"factory-02", 0x9019f83b2bab5cbdull, 19157},
	{"factory-03", 0x1a332c0f82b42a85ull, 26850},
	{"factory-04", 0xea4dea539abf5731ull, 12111},
	{"factory-05", 0xcc2080217f78a20cull, 18754},
	{"factory-06", 0xb58b9bafb19a3da2ull, 15449},
	{"factory-07", 0x3ea818715fc605f2ull, 10887},
	{"factory-08", 0xb2f51688ca98f4fcull, 8774},
	{"factory-09", 0x75b763d5de95b2aaull, 20673},
	{"factory-10", 0x1f3f7194e46bdfd8ull, 27804},
	{"factory-11", 0xfef5b34bb3c86b90ull, 11838},
	{"factory-12", 0x108897fdb4d7a2adull, 18881},
	{"factory-13", 0x45f4c56e0ab63f28ull, 27772},
	{"factory-14", 0x35aa45f7d89262d5ull, 21881},
	{"factory-15", 0xe27afd80d5be884dull, 30789},
	{"factory-16", 0xc61e863d42e388a5ull, 30867},
	{"factory-17", 0x9c95412de75e334dull, 11474},
	{"factory-18", 0x885762f021e918e8ull, 13751},
	{"factory-19", 0x56800accb3dbd19dull, 11099},
	{"factory-20", 0x465948333c818b61ull, 25319},
	{"factory-21", 0xe601cab5687f6165ull, 28942},
	{"factory-22", 0x00d48f5d02b9f785ull, 27885},
	{"factory-23", 0x67c2f54c5a29fbf1ull, 16774},
	{"factory-24", 0xb74efd2e968c8269ull, 24115},
	{"factory-25", 0xbbd8182e35532019ull, 17348},
	{"factory-26", 0x741890241b9bbd8bull, 22723},
	{"factory-27", 0x1d50212614a97305ull, 16409},
	{"factory-28", 0xcf258a837e5a1ccdull, 12896},
	{"factory-29", 0xd5a5c921835bd18dull, 26443},
	{"factory-30", 0xfef73ee881a80c9cull, 29810},
	{"factory-31", 0xaf5c18df7cf54b59ull, 9223},
	{"factory-32", 0x4b3d2f00212c77d5ull, 17707},
};
#endif
