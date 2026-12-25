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
	{"factory-01", 0xf2929f403e981d0cull, 7623},
	{"factory-02", 0x3c168549f735fad5ull, 16418},
	{"factory-03", 0x6a5b793b5b64501full, 9485},
	{"factory-04", 0xd29c142e9d1e6c9dull, 12111},
	{"factory-05", 0x26edc6a4b4599bfeull, 18754},
	{"factory-06", 0x84e3a4559a9c4322ull, 15449},
	{"factory-07", 0xb09764db4a311547ull, 10887},
	{"factory-08", 0x8251b5532cde2523ull, 8774},
	{"factory-09", 0x9f1bddf8c6f96561ull, 12007},
	{"factory-10", 0x0237ff917d9083d3ull, 14572},
	{"factory-11", 0x1dd8af009d68e2fdull, 11838},
	{"factory-12", 0x1b5920a11d29aeb5ull, 18460},
	{"factory-13", 0x228d237d14e363d1ull, 9403},
	{"factory-14", 0x519c991073e20531ull, 12364},
	{"factory-15", 0x8ca66bd808a7cd01ull, 26926},
	{"factory-16", 0x11e1cb35d8208eb3ull, 28854},
	{"factory-17", 0x09d905b8ccfb2479ull, 11474},
	{"factory-18", 0x02e15b391ec14a30ull, 13499},
	{"factory-19", 0x846cc3c6c06cb462ull, 7972},
	{"factory-20", 0x6ce03ff1abe9458bull, 13786},
	{"factory-21", 0x2623a0d18f35e009ull, 28787},
	{"factory-22", 0x22b1e271961710a1ull, 12587},
	{"factory-23", 0xa049969ab09fea11ull, 16774},
	{"factory-24", 0xf6e04ef588d859f1ull, 16164},
	{"factory-25", 0xa53e8ea54a294e59ull, 12791},
	{"factory-26", 0x3e7ef491d4424a07ull, 22723},
	{"factory-27", 0x6bbf2f7ab87b572full, 16409},
	{"factory-28", 0x1c184eed7b2985e5ull, 12896},
	{"factory-29", 0xf8c99839823785b9ull, 22812},
	{"factory-30", 0x3a260deed9b86034ull, 11680},
	{"factory-31", 0xd69579cb2c75d149ull, 3091},
	{"factory-32", 0xcfb4f9de7be9db19ull, 15454},
};
#endif
