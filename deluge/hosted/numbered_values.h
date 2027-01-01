/* SPDX-License-Identifier: GPL-3.0-or-later */
// The numbers under which a host outside DeluQ (a plugin's: Ableton Live) knows what can be set on DeluQ's six synths: the eight
// knobs that all six share, and every value of each synth's record. A host stores automation by number, so A NUMBER THAT HAS BEEN
// RELEASED NEVER CHANGES ITS MEANING AND IS NEVER GIVEN AWAY AGAIN. README.md, "Numbers for a host", has the rule for adding one
// and what a plugin does with the eight.
//
// Plain data and small functions: no firmware, no memory taken, nothing that changes, so callable from any thread that may call
// the engine it is given.
#pragma once

#include "control_curves.h"
#include "hosted_engine.h"
#include "hosted_slot.h"

#include <bit>
#include <cstdint>
#include <span>

namespace hosted::numbered {

// ---- the ranges ----

/// All numbers have five digits. Each range is for one thing for ever, used or not.
inline constexpr int32_t kFirstKnob = 10001;      ///< 10001 to 10008: the eight knobs. 10000 to 10999 is for what all synths share
inline constexpr int32_t kRange = 1000;           ///< how many numbers a synth has
inline constexpr int32_t kFirstSynth = 11000;     ///< a synth each kRange, in the order of kSynths; to 39999
inline constexpr int32_t kAroundTheSynth = 40000; ///< to 49999: filters, envelopes and effects a Sound has around its synth
inline constexpr int32_t kDelugeSynths = 50000;   ///< to 59999: the Deluge's own synths. 60000 to 99999 are free

/// Whose range is whose. A new synth goes at the end.
inline constexpr Kind kSynths[] = {Kind::FM1_8P, Kind::BASS_303, Kind::MINI, Kind::DRUM, Kind::RXL, Kind::M24};

constexpr int32_t firstOf(Kind kind) {
	int32_t first = kFirstSynth;
	for (const Kind synth : kSynths) {
		if (synth == kind) {
			return first;
		}
		first += kRange;
	}
	return 0;
}
/// The synth whose range a number is in; NONE for a knob's, and for any other number.
constexpr Kind kindOf(int32_t number) {
	for (const Kind synth : kSynths) {
		if (number >= firstOf(synth) && number < firstOf(synth) + kRange) {
			return synth;
		}
	}
	return Kind::NONE;
}

// ---- the values ----

enum class Unit : uint8_t {
	NUMBER,           ///< a plain count or step
	CHOICE,           ///< one of Value::choices, from `min` on
	MODEL,            ///< a model's number (m24/m24_labels.h); not every number is a model
	POT,              ///< 0 to 127 over a curve of the synth's own, which its header describes
	NOTE,             ///< a MIDI note
	HALF_SEMITONES,
	SEMITONES,
	OCTAVES,
	CENTS,
	CENTS_OVER_NOTE_0, ///< a frequency, as cents above MIDI note 0 (8.176 Hz)
	MS,
	HUNDREDTHS_HZ,
	PERCENT,
	PERMILLE,
};

/// One value of a synth's record.
struct Value {
	int32_t number;
	const char* name;  ///< at most 24 characters, no two the same in a synth
	const char* group; ///< what it belongs to, for an editor's headings
	Unit unit;
	int32_t min, max;
	int32_t center = -1;                        ///< where a pot does nothing or stands in tune; -1 for none
	int8_t knob = -1;                           ///< the live control that lies on top of it, 0 to 7
	int8_t setting = -1;                        ///< its place on the engine's setting pages, eight a page
	std::span<const char* const> choices = {}; ///< the names of a CHOICE's values
};

namespace names {
inline constexpr const char* kOffOn[] = {"OFF", "ON"};
inline constexpr const char* kEnvelopes[] = {"FILTER", "LOUDNESS"};
inline constexpr const char* kFmVoices[] = {"POLY", "UNISON"};
inline constexpr const char* kFmWaves[] = {"SAW", "PULSE", "SQUARE", "NOISE", "SPIKE"};
inline constexpr const char* kFmLfoWaves[] = {"TRI", "SAW", "SQUARE", "RANDOM"};
inline constexpr const char* kFmChorus[] = {"OFF", "I", "II", "FAST"};
inline constexpr const char* kFmHighpass[] = {"OFF", "1", "2", "3", "BASS"};
inline constexpr const char* kFmAmp[] = {"ENVELOPE", "GATE"};
inline constexpr const char* k303Waves[] = {"SAW", "SQUARE"};
inline constexpr const char* k303Drives[] = {"OFF", "SOFT", "HARD"};
inline constexpr const char* kMiniRanges[] = {"LO", "32'", "16'", "8'", "4'", "2'"};
inline constexpr const char* kMiniWaves[] = {"TRI", "TRI SAW", "SAW", "SQUARE", "WIDE", "NARROW"};
inline constexpr const char* kMiniNoises[] = {"WHITE", "PINK"};
inline constexpr const char* kMiniTracking[] = {"OFF", "1/3", "2/3", "FULL"};
inline constexpr const char* kDrumWaves[] = {"SINE", "TRI", "SAW", "SQUARE"};
inline constexpr const char* kRxlTypes[] = {"TONE", "SNARE", "CYMBAL", "HAT"};
inline constexpr const char* kRxlWaves[] = {"SINE", "TRI", "SAW", "SQUARE", "NOISE"};
inline constexpr const char* kRxlMix[] = {"FM", "MIX"};
inline constexpr const char* kRxlFilters[] = {"LOW", "HIGH", "BAND", "NOTCH", "PEAK", "LOW 2", "OFF"};
inline constexpr const char* kRxlClicks[] = {"SNAP", "STEP", "TICK", "KNOCK", "STICK"};
inline constexpr const char* kM24Voices[] = {"1", "2", "3", "4", "5", "6", "7", "8"};
} // namespace names

// A row's number is its synth's first number plus the engine's own param id, which is its place in the record and doesn't change
// either. Append only. numbered_values_tests.cpp holds each number to its meaning.

inline constexpr Value kFm18p[] = {
    {11000, "Attack", "Loudness envelope", Unit::MS, 0, 40000, -1, 3},
    {11001, "Decay", "Loudness envelope", Unit::MS, 0, 32000, -1, 4},
    {11002, "Sustain", "Loudness envelope", Unit::PERMILLE, 0, 1000},
    {11003, "Release", "Loudness envelope", Unit::MS, 0, 32000, -1, 5},
    {11004, "Bend range", "Voices", Unit::SEMITONES, 0, 24},
    {11005, "Voice mode", "Voices", Unit::CHOICE, 0, 1, -1, -1, -1, names::kFmVoices},
    {11006, "Unison detune", "Voices", Unit::CENTS, 0, 100},
    {11007, "Osc 1 wave", "Oscillator 1", Unit::CHOICE, 0, 4, -1, -1, -1, names::kFmWaves},
    {11008, "Osc 1 pulse width", "Oscillator 1", Unit::PERCENT, 1, 99, 50},
    {11009, "Osc 1 octave", "Oscillator 1", Unit::OCTAVES, -2, 2, 0},
    {11010, "Osc 1 fine", "Oscillator 1", Unit::CENTS, -100, 100, 0},
    {11011, "Osc 2 wave", "Oscillator 2", Unit::CHOICE, 0, 4, -1, -1, -1, names::kFmWaves},
    {11012, "Osc 2 pulse width", "Oscillator 2", Unit::PERCENT, 1, 99, 50},
    {11013, "Osc 2 octave", "Oscillator 2", Unit::OCTAVES, -2, 2, 0},
    {11014, "Osc 2 fine", "Oscillator 2", Unit::CENTS, -100, 100, 0},
    {11015, "Osc 2 level", "Mix", Unit::PERMILLE, 0, 1000, -1, 6}, // the knob OSC MIX turns both levels
    {11016, "Chorus", "Output", Unit::CHOICE, 0, 3, -1, 7, -1, names::kFmChorus},
    {11017, "LFO wave", "LFO", Unit::CHOICE, 0, 3, -1, -1, -1, names::kFmLfoWaves},
    {11018, "LFO rate", "LFO", Unit::HUNDREDTHS_HZ, 1, 3000},
    {11019, "LFO delay", "LFO", Unit::MS, 0, 5000},
    {11020, "LFO to pitch", "LFO", Unit::CENTS, 0, 1200}, // osc 1's alone where 11038 is 0 or more
    {11021, "Loudness velocity", "Output", Unit::PERCENT, 0, 100},
    {11022, "LFO to pulse width", "LFO", Unit::PERCENT, 0, 49},
    {11023, "Osc sync", "Mix", Unit::CHOICE, 0, 1, -1, -1, -1, names::kOffOn},
    {11024, "Cross modulation", "Mix", Unit::PERMILLE, 0, 1000},
    {11025, "Cutoff", "Filter", Unit::CENTS_OVER_NOTE_0, 0, 14400, -1, 0},
    {11026, "Resonance", "Filter", Unit::PERMILLE, 0, 1000, -1, 1},
    {11027, "Key tracking", "Filter", Unit::PERMILLE, 0, 1300},
    {11028, "Filter attack", "Filter envelope", Unit::MS, 0, 40000},
    {11029, "Filter decay", "Filter envelope", Unit::MS, 0, 32000},
    {11030, "Filter sustain", "Filter envelope", Unit::PERMILLE, 0, 1000},
    {11031, "Filter release", "Filter envelope", Unit::MS, 0, 32000},
    {11032, "Envelope amount", "Filter", Unit::CENTS, -16400, 16400, 0, 2},
    {11033, "Highpass", "Filter", Unit::CHOICE, 0, 4, -1, -1, -1, names::kFmHighpass},
    {11034, "Osc 2 semitones", "Oscillator 2", Unit::SEMITONES, -12, 12, 0},
    {11035, "Envelope to mix", "Mix", Unit::PERMILLE, -1000, 1000, 0},
    {11036, "Mix envelope", "Mix", Unit::CHOICE, 0, 1, -1, -1, -1, names::kEnvelopes},
    {11037, "Cutoff envelope", "Filter", Unit::CHOICE, 0, 1, -1, -1, -1, names::kEnvelopes},
    {11038, "LFO to osc 2 pitch", "LFO", Unit::CENTS, -1, 1200}, // -1: as 11020 says for both
    {11039, "Env to osc 1 pitch", "Pitch envelope", Unit::CENTS, -3200, 3200, 0},
    {11040, "Env to osc 2 pitch", "Pitch envelope", Unit::CENTS, -3200, 3200, 0},
    {11041, "Pitch envelope", "Pitch envelope", Unit::CHOICE, 0, 1, -1, -1, -1, names::kEnvelopes},
    {11042, "Pitch env dynamics", "Pitch envelope", Unit::NUMBER, 0, 3},
    {11043, "Osc 1 level", "Mix", Unit::PERMILLE, 0, 1000, -1, 6},
    {11044, "Ring modulation", "Mix", Unit::CHOICE, 0, 1, -1, -1, -1, names::kOffOn},
    {11045, "Filter env dynamics", "Filter envelope", Unit::NUMBER, 0, 3},
    {11046, "Loudness env key", "Loudness envelope", Unit::PERMILLE, 0, 1000},
    {11047, "Filter env key", "Filter envelope", Unit::PERMILLE, 0, 1000},
    {11048, "Loudness dynamics", "Output", Unit::NUMBER, 0, 3},
    {11049, "Mix env dynamics", "Mix", Unit::NUMBER, 0, 3},
    {11050, "Level", "Output", Unit::PERMILLE, 0, 1000},
    {11051, "Settings glide", "Output", Unit::CHOICE, 0, 1, -1, -1, -1, names::kOffOn},
    {11052, "Loudness follows", "Output", Unit::CHOICE, 0, 1, -1, -1, -1, names::kFmAmp},
    {11053, "Wheel to pitch", "Mod wheel", Unit::CENTS, 0, 1200},
    {11054, "Wheel to pulse width", "Mod wheel", Unit::PERCENT, 0, 49},
    {11055, "Osc 1 semitones", "Oscillator 1", Unit::SEMITONES, -12, 12, 0},
    {11056, "Portamento", "Voices", Unit::MS, 0, 10000},
    {11057, "LFO to cutoff", "LFO", Unit::CENTS, 0, 5600},
    {11058, "Wheel to cutoff", "Mod wheel", Unit::CENTS, 0, 5600},
};

inline constexpr Value k303[] = {
    {12000, "Cutoff", "Filter", Unit::POT, 0, 127, -1, 0},
    {12001, "Resonance", "Filter", Unit::POT, 0, 127, -1, 1},
    {12002, "Envelope amount", "Filter", Unit::POT, 0, 127, -1, 2},
    {12003, "Decay", "Envelope", Unit::POT, 0, 127, -1, 3},
    {12004, "Accent", "Envelope", Unit::POT, 0, 127, -1, 4},
    {12005, "Wave", "Oscillator", Unit::CHOICE, 0, 1, -1, 7, -1, names::k303Waves},
    {12006, "Tune", "Oscillator", Unit::POT, 0, 127, 64},
    {12007, "Volume", "Output", Unit::POT, 0, 127},
    {12008, "Drive", "Output", Unit::POT, 0, 127, -1, 5},
    {12009, "Drive type", "Output", Unit::CHOICE, 0, 2, -1, -1, -1, names::k303Drives},
    {12010, "Slide time", "Oscillator", Unit::POT, 0, 127, -1, 6},
    {12011, "Accent decay", "Envelope", Unit::POT, 0, 127},
};

inline constexpr Value kMini[] = {
    {13000, "Cutoff", "Filter", Unit::POT, 0, 127, -1, 0},
    {13001, "Emphasis", "Filter", Unit::POT, 0, 127, -1, 1},
    {13002, "Contour amount", "Filter", Unit::POT, 0, 127, -1, 2},
    {13003, "Filter attack", "Filter contour", Unit::POT, 0, 127, -1, 3},
    {13004, "Filter decay", "Filter contour", Unit::POT, 0, 127, -1, 4},
    {13005, "Filter sustain", "Filter contour", Unit::POT, 0, 127, -1, 5},
    {13006, "Glide", "Oscillators", Unit::POT, 0, 127, -1, 6},
    {13007, "Drive", "Mixer", Unit::POT, 0, 127, 64, 7},
    {13008, "Loudness attack", "Loudness contour", Unit::POT, 0, 127},
    {13009, "Loudness decay", "Loudness contour", Unit::POT, 0, 127},
    {13010, "Loudness sustain", "Loudness contour", Unit::POT, 0, 127},
    {13011, "Decay after release", "Loudness contour", Unit::CHOICE, 0, 1, -1, -1, -1, names::kOffOn},
    {13012, "Osc 1 range", "Oscillators", Unit::CHOICE, 0, 5, -1, -1, -1, names::kMiniRanges},
    {13013, "Osc 2 range", "Oscillators", Unit::CHOICE, 0, 5, -1, -1, -1, names::kMiniRanges},
    {13014, "Osc 3 range", "Oscillators", Unit::CHOICE, 0, 5, -1, -1, -1, names::kMiniRanges},
    {13015, "Osc 1 wave", "Oscillators", Unit::CHOICE, 0, 5, -1, -1, -1, names::kMiniWaves},
    {13016, "Osc 2 wave", "Oscillators", Unit::CHOICE, 0, 5, -1, -1, -1, names::kMiniWaves},
    {13017, "Osc 3 wave", "Oscillators", Unit::CHOICE, 0, 5, -1, -1, -1, names::kMiniWaves},
    {13018, "Osc 1 level", "Mixer", Unit::POT, 0, 127},
    {13019, "Osc 2 level", "Mixer", Unit::POT, 0, 127},
    {13020, "Osc 3 level", "Mixer", Unit::POT, 0, 127},
    {13021, "Noise level", "Mixer", Unit::POT, 0, 127},
    {13022, "Noise color", "Mixer", Unit::CHOICE, 0, 1, -1, -1, -1, names::kMiniNoises},
    {13023, "Osc 2 semitones", "Oscillators", Unit::NUMBER, 0, 14, 7}, // 7 semitones less than the value says
    {13024, "Osc 3 semitones", "Oscillators", Unit::NUMBER, 0, 14, 7},
    {13025, "Osc 2 fine", "Oscillators", Unit::POT, 0, 127, 64},
    {13026, "Osc 3 fine", "Oscillators", Unit::POT, 0, 127, 64},
    {13027, "Key tracking", "Filter", Unit::CHOICE, 0, 3, -1, -1, -1, names::kMiniTracking},
    {13028, "Volume", "Output", Unit::POT, 0, 127},
};

inline constexpr Value kDrum[] = {
    {14000, "Pitch", "Tone", Unit::NOTE, 0, 127, -1, 0},
    {14001, "Drop", "Tone", Unit::HALF_SEMITONES, 0, 127, -1, 1},
    {14002, "Drop time", "Tone", Unit::POT, 0, 127, -1, 2},
    {14003, "Tone decay", "Tone", Unit::POT, 0, 127, -1, 3},
    {14004, "Noise filter", "Noise", Unit::POT, 0, 127, -1, 4},
    {14005, "Noise decay", "Noise", Unit::POT, 0, 127, -1, 5},
    {14006, "Mix", "Together", Unit::POT, 0, 127, -1, 6},
    {14007, "Drive", "Together", Unit::POT, 0, 127, -1, 7},
    {14008, "Wave", "Tone", Unit::CHOICE, 0, 3, -1, -1, 0, names::kDrumWaves},
    {14009, "Fine", "Tone", Unit::POT, 0, 127, 64, -1, 8},
    {14010, "Tone attack", "Tone", Unit::POT, 0, 127, -1, -1, 1},
    {14011, "Filter type", "Noise", Unit::POT, 0, 127, 64, -1, 4},
    {14012, "Filter resonance", "Noise", Unit::POT, 0, 127, -1, -1, 5},
    {14013, "Noise attack", "Noise", Unit::POT, 0, 127, -1, -1, 6},
    {14014, "Clap", "Noise", Unit::NUMBER, 0, 4, -1, -1, 7},
    {14015, "Vibrato rate", "Tone", Unit::POT, 0, 127, -1, -1, 2},
    {14016, "Vibrato depth", "Tone", Unit::POT, 0, 127, -1, -1, 3},
    {14017, "Level", "Together", Unit::POT, 0, 127, -1, -1, 15},
    {14018, "Click", "Together", Unit::POT, 0, 127, -1, -1, 9},
    {14019, "Noise slope", "Noise", Unit::POT, 0, 127, -1, -1, 13},
    {14020, "EQ frequency", "EQ", Unit::POT, 0, 127, -1, -1, 10},
    {14021, "EQ gain", "EQ", Unit::POT, 0, 127, 64, -1, 11},
    {14022, "Noise width", "Noise", Unit::POT, 0, 127, -1, -1, 12},
};

// The knobs 2, 3, 6 and 7 are something else in each type of drum; the engine says what (controlInfo()).
inline constexpr Value kRxl[] = {
    {15000, "Pitch", "Oscillators", Unit::NOTE, 0, 127, -1, 0},
    {15001, "Sweep or pitch 2", "Oscillators", Unit::POT, 0, 127, -1, 1},
    {15002, "Sweep time or pitch 3", "Oscillators", Unit::POT, 0, 127, -1, 2},
    {15003, "Decay", "Envelope", Unit::POT, 0, 127, -1, 3},
    {15004, "Filter", "Filter", Unit::POT, 0, 127, -1, 4},
    {15005, "Color", "Oscillators", Unit::POT, 0, 127, -1, 5},
    {15006, "Amount", "Oscillators", Unit::POT, 0, 127, -1, 6},
    {15007, "Click", "Click", Unit::POT, 0, 127, -1, 7},
    {15008, "Drive", "Output", Unit::POT, 0, 127, -1, -1, 0},
    {15009, "Type", "Oscillators", Unit::CHOICE, 0, 3, -1, -1, 1, names::kRxlTypes},
    {15010, "Wave", "Oscillators", Unit::CHOICE, 0, 4, -1, -1, 2, names::kRxlWaves},
    {15011, "Wave 2", "Oscillators", Unit::CHOICE, 0, 4, -1, -1, 3, names::kRxlWaves},
    {15012, "Wave 3", "Oscillators", Unit::CHOICE, 0, 4, -1, -1, 4, names::kRxlWaves},
    {15013, "FM or mix", "Oscillators", Unit::CHOICE, 0, 1, -1, -1, 5, names::kRxlMix},
    {15014, "Attack", "Envelope", Unit::POT, 0, 127, -1, -1, 6},
    {15015, "Slope", "Envelope", Unit::POT, 0, 127, 64, -1, 7},
    {15016, "Sweep slope", "Oscillators", Unit::POT, 0, 127, 64, -1, 8},
    {15017, "Filter type", "Filter", Unit::CHOICE, 0, 6, -1, -1, 9, names::kRxlFilters},
    {15018, "Filter resonance", "Filter", Unit::POT, 0, 127, -1, -1, 10},
    {15019, "Filter drive", "Filter", Unit::POT, 0, 127, -1, -1, 11},
    {15020, "Click type", "Click", Unit::CHOICE, 0, 4, -1, -1, 12, names::kRxlClicks},
    {15021, "Click pitch", "Click", Unit::POT, 0, 127, 64, -1, 13},
    {15022, "Repeats", "Envelope", Unit::NUMBER, 0, 7, -1, -1, 14},
    {15023, "Repeat time", "Envelope", Unit::POT, 0, 127, -1, -1, 15},
    {15024, "Fine", "Oscillators", Unit::POT, 0, 127, 64, -1, 16},
    {15025, "Level", "Output", Unit::POT, 0, 127, -1, -1, 23},
};

// What the knobs 2, 3, 4 and 8 are is the model's to say (controlInfo()). 16016 is taken: the record's param 16 says which settings
// were set by hand, which is no value of the sound; write() keeps it.
inline constexpr Value kM24[] = {
    {16000, "Model", "Model", Unit::MODEL, 1, 63, -1, 0},
    {16001, "Knob 2", "Model", Unit::PERMILLE, 0, 1000, -1, 1},
    {16002, "Knob 3", "Model", Unit::PERMILLE, 0, 1000, -1, 2},
    {16003, "Knob 4", "Model", Unit::PERMILLE, 0, 1000, -1, 3},
    {16004, "Envelope amount", "Envelope", Unit::PERMILLE, 0, 1000, 500, 4}, // a drum model's pitch
    {16005, "Decay", "Envelope", Unit::PERMILLE, 0, 1000, -1, 5},
    {16006, "Sustain", "Envelope", Unit::PERMILLE, 0, 1000, -1, 6},
    {16007, "Second output", "Model", Unit::PERMILLE, 0, 1000, -1, 7},
    {16008, "Attack", "Envelope", Unit::POT, 0, 127, -1, -1, 0},
    {16009, "Release", "Envelope", Unit::POT, 0, 127, -1, -1, 1},
    {16010, "Darken", "Envelope", Unit::PERCENT, 0, 100, -1, -1, 2},
    {16011, "Velocity to tone", "Voices", Unit::PERCENT, 0, 100, -1, -1, 3},
    {16012, "Voices", "Voices", Unit::CHOICE, 0, 7, -1, -1, 4, names::kM24Voices},
    {16013, "Glide", "Voices", Unit::POT, 0, 127, -1, -1, 5},
    {16014, "Fine", "Voices", Unit::POT, 0, 127, 64, -1, 6},
    {16015, "Level", "Output", Unit::POT, 0, 127, -1, -1, 7},
};

/// A synth's values, by number; none for NONE.
constexpr std::span<const Value> valuesOf(Kind kind) {
	switch (kind) {
	case Kind::FM1_8P:
		return kFm18p;
	case Kind::BASS_303:
		return k303;
	case Kind::MINI:
		return kMini;
	case Kind::DRUM:
		return kDrum;
	case Kind::RXL:
		return kRxl;
	case Kind::M24:
		return kM24;
	default:
		return {};
	}
}
/// nullptr for a number no value has: a knob's, or a later DeluQ's.
constexpr const Value* find(int32_t number) {
	for (const Value& value : valuesOf(kindOf(number))) {
		if (value.number == number) {
			return &value;
		}
	}
	return nullptr;
}

/// The record's value, whatever a live control on top of it plays. `engine` is the synth the value is of.
inline int32_t read(const Engine& engine, const Value& value) {
	return value.setting >= 0 ? engine.setting(value.setting / Engine::kSettingsAPage, value.setting % Engine::kSettingsAPage)
	                          : engine.param(value.number - firstOf(kindOf(value.number)));
}
/// Sets it, clamped, as an edit by hand; the next save() has it. Under a live control that is set, it isn't heard until that is
/// let go of (Engine::releaseControl()).
inline void write(Engine& engine, const Value& value, int32_t to) {
	if (value.setting >= 0) { // not by its param: M24 notes which of its settings were set by hand
		engine.setSetting(value.setting / Engine::kSettingsAPage, value.setting % Engine::kSettingsAPage, to);
	}
	else {
		engine.setParam(value.number - firstOf(kindOf(value.number)), to);
	}
}

// ---- the eight knobs, as a host's parameters ----

constexpr int32_t numberOfKnob(int32_t control) {
	return kFirstKnob + control;
}
/// A knob's name in a host. It says nothing of the synth, since a host may keep a name for good; knobText() does.
inline constexpr const char* kKnobNames[Engine::kControls] = {"Knob 1", "Knob 2", "Knob 3", "Knob 4",
                                                              "Knob 5", "Knob 6", "Knob 7", "Knob 8"};

/// A host's value, 0 to 1, as a live control's position (Engine::setControl()): never the one that means "unset".
constexpr int32_t positionOf(float hostValue) {
	if (!(hostValue > 0.0f)) {
		return curve::down(0);
	}
	return curve::notTheMarker(hostValue >= 1.0f ? curve::down(0xFFFFFFFFu)
	                                             : curve::down(static_cast<uint64_t>(static_cast<double>(hostValue) * 4294967296.0)));
}
/// And back: the least host value at or above the position, which plays the same value of the engine.
constexpr float hostValueOf(int32_t position) {
	uint64_t x = curve::up(position);
	const int width = std::bit_width(x);
	if (width > 24) { // what a float holds, rounded up
		const uint64_t rest = (uint64_t{1} << (width - 24)) - 1;
		x = (x + rest) & ~rest;
	}
	return static_cast<float>(x) * (1.0f / 4294967296.0f);
}

/// What a host shows for a knob at a position: the synth's name for it and the value, "CUTOFF 442 Hz"; "--" for a knob the sound has
/// no use for. Longest 32 characters with the closing 0; no allocation.
inline void knobText(const Engine& engine, int32_t control, int32_t position, std::span<char> text) {
	if (text.empty()) {
		return;
	}
	const char* const itsName = engine.controlInfo(control).name;
	const bool used = itsName[0] != 0;
	const char* const name = used ? itsName : "--";
	size_t at = 0;
	while (name[at] != 0 && at + 1 < text.size()) {
		text[at] = name[at];
		at++;
	}
	text[at] = 0;
	if (used && at + 2 < text.size()) {
		text[at] = ' ';
		engine.controlText(control, position, text.subspan(at + 1));
		if (text[at + 1] == 0) {
			text[at] = 0;
		}
	}
}

/// The number a VST3 host has for one of ours. JUCE makes it from the parameter's ID, a text: with our number in digits as that
/// text it is this, and different for every number of five digits. A set written by DeluQ itself has to use it.
constexpr uint32_t vst3Id(int32_t number) {
	uint32_t hash = 0;
	for (int32_t digit = 10000; digit > 0; digit /= 10) {
		hash = hash * 31 + static_cast<uint32_t>('0' + number / digit % 10);
	}
	return hash;
}

} // namespace hosted::numbered
