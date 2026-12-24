/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Prints the gate's expected hashes (fm18p_gate.h): built by gate-reference.sh inside fm1-8p's own tree with its own
 * compiler flags, so the table is what fm1-8p itself plays. Reads tests/vectors/records.txt on stdin and plays the
 * records named factory-NN. */
#include "fm18p_gate.h"
#include <stdio.h>
#include <string.h>

int main(void) {
	static fm_engine engine;
	static char line[4096];
	char id[64] = "";
	while (fgets(line, sizeof line, stdin)) {
		if (!strncmp(line, "record ", 7)) {
			sscanf(line + 7, "%63s", id);
		}
		else if (!strncmp(line, "hex ", 4) && !strncmp(id, "factory-", 8)) {
			uint8_t rec[PATCH_REC_BYTES];
			store_patch patch;
			uint32_t n = fm18p_gate_unhex(line + 4, rec, sizeof rec);
			int32_t peak;
			if (!n || store_decode(rec, n, &patch)) {
				fprintf(stderr, "%s: not a record\n", id);
				return 1;
			}
			unsigned long long h = fm18p_gate_play(&engine, &patch, 64, &peak);
			printf("\t{\"%s\", 0x%016llxull, %ld},\n", id, h, (long)peak);
		}
	}
	return 0;
}
