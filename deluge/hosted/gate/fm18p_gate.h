/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The no-sound gate for the hosted fm1-8p engine: each factory tone plays one fixed script and the bytes that come
 * out are hashed. The same script runs in fm1-8p's own tree, built its own way (gate_reference.c, gate-reference.sh),
 * which gives the expected hashes (fm18p_gate_expected.h), and in DeluQ's build (fm18p_gate_tests.cpp). Plain C, so
 * both can include it.
 *
 * The script, at 4 voices and 44100 Hz, as fm1-8p's own gate renders: the patch load (all notes off, the params,
 * fm_engine_patch_loaded), five notes held for a second (one more than there are voices, so a voice is stolen), a
 * pitch bend half way, then a second and a half of release. */
#ifndef FM18P_GATE_H
#define FM18P_GATE_H

#include "../fm1-8p/firmware/patch_codec.h"
#include <stdint.h>

#define FM18P_GATE_VOICES 4u
#define FM18P_GATE_RATE 44100u
#define FM18P_GATE_FRAMES (FM18P_GATE_RATE * 5u / 2u)
#define FM18P_GATE_MAX_BLOCK 128u

static inline uint64_t fm18p_gate_hash_(uint64_t h, const int16_t* samples, uint32_t count) {
	for (uint32_t i = 0; i < count; i++) {
		uint16_t s = (uint16_t)samples[i];
		h = (h ^ (s & 0xFFu)) * 1099511628211ull; /* FNV-1a, low byte first */
		h = (h ^ (s >> 8)) * 1099511628211ull;
	}
	return h;
}

/* Loads `patch` as a patch load does. */
static inline void fm18p_gate_load(fm_engine* e, const store_patch* patch) {
	fm_engine_controller(e, 123, 0);
	for (uint16_t id = 0; id < FM_PARAM_COUNT; id++) {
		fm_engine_set_param(e, id, patch->v[id]);
	}
	fm_engine_patch_loaded(e);
}

/* Plays the script on `e` (storage the caller owns), rendering `block` frames at a time (1..FM18P_GATE_MAX_BLOCK),
 * and returns the hash of every sample. `peak`, when not null, gets the loudest sample's size. */
static inline uint64_t fm18p_gate_play(fm_engine* e, const store_patch* patch, uint32_t block, int32_t* peak) {
	static const uint8_t notes[5] = {48, 60, 64, 67, 72};
	int16_t out[2u * FM18P_GATE_MAX_BLOCK];
	uint64_t h = 14695981039346656037ull;
	int32_t loudest = 0;
	fm_engine_init(e, FM18P_GATE_RATE, FM18P_GATE_VOICES);
	fm18p_gate_load(e, patch);
	for (uint32_t at = 0; at < FM18P_GATE_FRAMES;) {
		uint32_t n = block;
		/* events land on the same frame whatever the block size */
		const uint32_t marks[4] = {0u, FM18P_GATE_RATE / 2u, FM18P_GATE_RATE, FM18P_GATE_FRAMES};
		for (uint32_t m = 0; m < 4u; m++) {
			if (marks[m] == at && m == 0u) {
				for (uint32_t i = 0; i < 5u; i++) {
					fm_engine_note_on(e, notes[i], (uint8_t)(70u + 10u * i));
				}
			}
			else if (marks[m] == at && m == 1u) {
				fm_engine_pitch_bend(e, 12288);
			}
			else if (marks[m] == at && m == 2u) {
				for (uint32_t i = 0; i < 5u; i++) {
					fm_engine_note_off(e, notes[i]);
				}
			}
			if (marks[m] > at && marks[m] - at < n) {
				n = marks[m] - at;
			}
		}
		fm_engine_render(e, out, n);
		for (uint32_t i = 0; i < 2u * n; i++) {
			int32_t size = out[i] < 0 ? -(int32_t)out[i] : out[i];
			if (size > loudest) {
				loudest = size;
			}
		}
		h = fm18p_gate_hash_(h, out, 2u * n);
		at += n;
	}
	if (peak) {
		*peak = loudest;
	}
	return h;
}

/* One hex digit's value, or -1. */
static inline int fm18p_gate_hex_(char c) {
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'a' && c <= 'f') {
		return c - 'a' + 10;
	}
	return -1;
}

/* Reads a record's hex text (as in tests/vectors/records.txt and in a song) into `rec`; returns its bytes, or 0
 * when the text isn't whole hex bytes or is longer than `max`. Stops at the first character that isn't a hex digit. */
static inline uint32_t fm18p_gate_unhex(const char* text, uint8_t* rec, uint32_t max) {
	uint32_t n = 0;
	while (fm18p_gate_hex_(text[0]) >= 0) {
		if (fm18p_gate_hex_(text[1]) < 0 || n == max) {
			return 0;
		}
		rec[n++] = (uint8_t)(fm18p_gate_hex_(text[0]) * 16 + fm18p_gate_hex_(text[1]));
		text += 2;
	}
	return n;
}

#endif
