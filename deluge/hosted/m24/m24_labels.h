/* SPDX-License-Identifier: GPL-3.0-or-later */
// M24's models as a player meets them: the order and groups of the map, their names, a line on each, what the three
// knobs and the second output are called, and each one's home sound (the design: Dex f2h0bqs3). Plain data that needs
// nothing else, so that a screen's side can have it too.
//
// A model's `number` is what songs, presets and automation hold. It never changes and is never given to another model;
// its place in the map is only this table's order, which may change.
#pragma once

#include <cstdint>

namespace hosted::m24 {

struct Model {
	uint8_t number;
	bool plays; ///< false: a number kept for a model this build doesn't have, which is not in the map
	const char* group;
	const char* name;
	const char* knobs[4]; ///< encoders 2, 3, 4 and 8; "" for none
	const char* line;     ///< what it is, in at most 44 characters
	/// The home sound, in percent: encoders 2, 3, 4, then DECAY, ENV AMT, the second output, SUSTAIN; and the attack in ms
	uint8_t home[3];
	uint8_t decay, env, second, sustain;
	uint16_t attackMs;
};

inline constexpr Model kModels[] = {
    // ANALOG
    {1, true, "ANALOG", "FILTER", {"RES", "CUTOFF", "WAVE", "HIGHS"}, "SAW OR SQUARE THROUGH A FILTER", {12, 36, 25}, 42, 55, 0, 0, 0},
    {9, true, "ANALOG", "DUO", {"DETUNE", "SQUARE", "SAW", "SYNC"}, "TWO OSCILLATORS, FROM UNISON TO OCTAVES", {57, 45, 25}, 55, 0, 0, 0, 0},
    {10, true, "ANALOG", "FOLD", {"SHAPE", "FOLD", "SKEW", "SINE"}, "A SIMPLE WAVE FOLDED UNTIL IT RINGS", {50, 32, 50}, 52, 55, 0, 0, 0},
    // DIGITAL
    {2, true, "DIGITAL", "PHASE", {"RATIO", "BEND", "SKEW", "FREE"}, "A SINE BENT OUT OF SHAPE, HARD AND BUZZY", {35, 35, 30}, 50, 55, 0, 0, 0},
    {14, true, "DIGITAL", "WAVES", {"BANK", "WAVE X", "WAVE Y", "LO-FI"}, "A MAP OF SINGLE WAVES TO WALK ACROSS", {28, 30, 40}, 62, 0, 0, 0, 0},
    {13, true, "DIGITAL", "PARTIALS", {"PEAKS", "CENTER", "FOCUS", "ORGAN"}, "24 SINES, SOFT AND CLEAR LIKE AN ORGAN", {10, 25, 50}, 62, 0, 0, 0, 0},
    {6, true, "DIGITAL", "TERRAIN", {"LAND", "SIZE", "PLACE", "BITE"}, "AN ORBIT OVER A LANDSCAPE, GLASSY", {30, 45, 45}, 62, 0, 0, 0, 0},
    // FM
    {11, true, "FM", "FM", {"RATIO", "FM", "FEEDBACK", "SUB"}, "TWO SINES: BELLS, BASSES, CLANG", {32, 25, 50}, 62, 55, 0, 0, 0},
    {3, false, "FM", "FM BASS", {"SOUND", "BRIGHT", "LENGTH", ""}, "32 FM SOUNDS: BASSES AND SYNTHS", {0, 50, 50}, 0, 0, 0, 0, 0},
    {4, false, "FM", "FM KEYS", {"SOUND", "BRIGHT", "LENGTH", ""}, "32 FM SOUNDS: KEYS, BELLS, MALLETS", {0, 50, 50}, 0, 0, 0, 0, 0},
    {5, false, "FM", "FM PADS", {"SOUND", "BRIGHT", "LENGTH", ""}, "32 FM SOUNDS: ORGANS AND PADS", {0, 50, 50}, 0, 0, 0, 0, 0},
    // HARMONY
    {7, true, "HARMONY", "STRINGS", {"CHORD", "TONE", "REGISTER", ""}, "A STRING MACHINE: ONE KEY, ONE CHORD, STEREO", {50, 68, 20}, 60, 0, 0, 100, 600},
    {15, true, "HARMONY", "CHORDS", {"CHORD", "INVERT", "WAVE", "ROOT"}, "ONE KEY PLAYS A CHORD", {41, 30, 15}, 62, 0, 0, 0, 0},
    {8, true, "HARMONY", "CHIP", {"CHORD", "ARP", "PULSE", "BASS"}, "A GAME CONSOLE'S ARPEGGIO", {41, 30, 50}, 42, 0, 38, 0, 0},
    // VOICE
    {12, true, "VOICE", "FORMANT", {"SPREAD", "FORMANT", "WIDTH", "FILTERED"}, "TWO RESONANCES, LIKE A THROAT", {50, 50, 45}, 58, 0, 0, 0, 0},
    {16, true, "VOICE", "VOWELS", {"VOICE", "SIZE", "VOWEL", "BUZZ"}, "A MACHINE THAT SINGS A, E, I, O, U", {10, 50, 10}, 60, 0, 0, 60, 0},
    // STRUCK
    {20, true, "STRUCK", "PLUCK", {"MATERIAL", "BRIGHT", "LENGTH", "PICK"}, "A PLUCKED STRING", {25, 45, 62}, 0, 0, 0, 0, 0},
    {21, true, "STRUCK", "BELL", {"MATERIAL", "BRIGHT", "LENGTH", "STRIKE"}, "A STRUCK BAR, PLATE OR BELL", {30, 40, 55}, 0, 0, 0, 0, 0},
    // TEXTURE
    {17, true, "TEXTURE", "SWARM", {"SPREAD", "RATE", "OVERLAP", "SINES"}, "EIGHT SAWS DRIFTING APART", {45, 42, 80}, 60, 0, 0, 100, 600},
    {18, true, "TEXTURE", "NOISE", {"FILTER", "RATE", "RES", "SPLIT"}, "NOISE YOU CAN PLAY IN TUNE", {30, 85, 62}, 55, 0, 0, 0, 0},
    {19, true, "TEXTURE", "DUST", {"SCATTER", "DENSITY", "RING", "CLICKS"}, "DROPLETS, CRACKLE AND RAIN", {40, 80, 30}, 60, 0, 0, 100, 600},
    // DRUMS
    {22, true, "DRUMS", "KICK", {"PUNCH", "TONE", "DECAY", "KICK 2"}, "A KICK, FROM ROUND TO DRIVEN", {30, 50, 50}, 0, 0, 0, 0, 0},
    {23, true, "DRUMS", "SNARE", {"NOISE", "TONE", "DECAY", "SNARE 2"}, "A SNARE: DRUM AGAINST RATTLE", {55, 45, 62}, 0, 0, 0, 0, 0},
    {24, true, "DRUMS", "HAT", {"NOISE", "BRIGHT", "DECAY", "HAT 2"}, "A HI-HAT: METAL AGAINST NOISE", {20, 62, 30}, 0, 0, 0, 0, 0},
};
inline constexpr int32_t kNumbers = 64; ///< how many numbers a control's range has room for; 0 is no model

/// The row of each number, counted from 1; 0 for none. Looked up some 15 times for every 12 frames of a voice, where a walk
/// through the table took a sixth of what the last models in it cost.
struct Rows {
	uint8_t of[kNumbers] = {};
};
inline constexpr Rows kRows = [] {
	Rows rows;
	uint8_t row = 0;
	for (const Model& model : kModels) {
		rows.of[model.number] = ++row;
	}
	return rows;
}();
/// The row of a number; nullptr for one this build has never heard of.
constexpr const Model* modelOf(int32_t number) {
	const uint8_t row = number > 0 && number < kNumbers ? kRows.of[number] : 0;
	return row > 0 ? &kModels[row - 1] : nullptr;
}
/// The model that is heard for a number: itself, or for one this build can't play another that sounds.
constexpr const Model& heardFor(int32_t number) {
	const Model* const model = modelOf(number);
	return model != nullptr && model->plays ? *model : *modelOf(model != nullptr ? 11 : 1); // FM, or FILTER
}
/// How many the map has, and the model at a place in it.
constexpr int32_t places() {
	int32_t n = 0;
	for (const Model& model : kModels) {
		n += model.plays ? 1 : 0;
	}
	return n;
}
constexpr const Model* atPlace(int32_t place) {
	for (const Model& model : kModels) {
		if (model.plays && place-- == 0) {
			return &model;
		}
	}
	return nullptr;
}
constexpr int32_t placeOf(const Model& wanted) {
	int32_t place = 0;
	for (const Model& model : kModels) {
		if (&model == &wanted) {
			return place;
		}
		place += model.plays ? 1 : 0;
	}
	return 0;
}

} // namespace hosted::m24
