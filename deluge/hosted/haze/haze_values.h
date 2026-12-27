/* SPDX-License-Identifier: GPL-3.0-or-later */
// HAZE's settings as a song keeps them, what each may be, and what a setting sounds as: milliseconds, decibels, hertz, note
// values. One place for the engine, the commands and the screens to ask. Plain C++, no firmware, allocates nothing.
//
// The formulas are the design's (section 10), with the memory that this build really has.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace hosted::haze {

/// In the order of the keys on the Push. A song keeps the number: add to the end, never between. STRETCH is to be 2.
enum class Mode : uint8_t { granular, delay };
inline constexpr int32_t kModes = 2;

/// The eight controls of a mode, in the order of the Push's encoders. What some of them are differs with the mode:
enum class Control : uint8_t {
	position, ///< GRANULAR: how far back, 0 to 100 % of the room there is. DELAY: TIME, one of kTimes
	size,     ///< GRANULAR: how long a grain is, 0 to 100 %. DELAY: LOOP, one of kTimes
	pitch,    ///< Semitones, -24 to 24
	density,  ///< GRANULAR: 0 to 100 %. DELAY: BLUR, 0 to 100 %
	smooth,   ///< GRANULAR: 0 to 100 %. DELAY: TONE, 0 (dark) over 50 (open) to 100 (thin)
	feedback, ///< 0 to 100 %
	reverb,   ///< 0 to 100 %
	level,    ///< RETURN: 0 is off, 1 to 55 are -48 to +6 dB
};
inline constexpr int32_t kControls = 8;

/// TIME's and LOOP's values, a sixteenth being 1. T is a triplet, the point dotted.
struct NoteValue {
	char const* name;
	double sixteenths;
};
inline constexpr std::array<NoteValue, 12> kTimes{{
    {"1/32", 0.5},
    {"1/16T", 2.0 / 3},
    {"1/16", 1},
    {"1/8T", 4.0 / 3},
    {"1/16.", 1.5},
    {"1/8", 2},
    {"1/4T", 8.0 / 3},
    {"1/8.", 3},
    {"1/4", 4},
    {"1/2T", 16.0 / 3},
    {"1/4.", 6},
    {"1/2", 8},
}};

using Values = std::array<int8_t, kControls>;

/// The least and the most a control takes.
struct Range {
	int8_t least;
	int8_t most;
};
constexpr Range rangeOf(Mode mode, Control control) {
	switch (control) {
	case Control::position:
	case Control::size:
		return mode == Mode::delay ? Range{0, kTimes.size() - 1} : Range{0, 100};
	case Control::pitch:
		return {-24, 24};
	case Control::level:
		return {0, 55};
	default:
		return {0, 100};
	}
}
constexpr int8_t inRange(Mode mode, Control control, int32_t value) {
	Range const range = rangeOf(mode, control);
	return static_cast<int8_t>(std::clamp<int32_t>(value, range.least, range.most));
}

/// What a new song has. GRANULAR's are those of the clip Eric heard as a send (2026-12-26).
inline constexpr std::array<Values, kModes> kNewSong{{
    {15, 71, 0, 50, 70, 25, 35, 49},
    {7, 8, 0, 0, 50, 35, 10, 49},
}};
inline constexpr int8_t kNewSongSpread = 90;

struct Settings {
	Mode mode = Mode::granular;
	std::array<Values, kModes> values = kNewSong; ///< Each mode has its own eight
	int8_t spread = kNewSongSpread;               ///< GRANULAR's, 0 to 100 %. No knob for it yet
	[[nodiscard]] int8_t get(Mode of, Control control) const { return values[size_t(of)][size_t(control)]; }
	[[nodiscard]] int8_t get(Control control) const { return get(mode, control); }
	void set(Mode of, Control control, int32_t value) {
		values[size_t(of)][size_t(control)] = inRange(of, control, value);
	}
	/// RETURN is at OFF: nothing is heard and nothing is run.
	[[nodiscard]] bool off() const { return get(Control::level) == 0; }
	bool operator==(Settings const&) const = default;
};

/// How much a track sends: the positions of a volume's knob, numbered 0 to 50 as volumes are.
inline constexpr int32_t kMostSend = 128;
/// How much of a kit's send one of its drums gets, percent. A new drum's.
inline constexpr int32_t kFullShare = 100;
/// The send's gain: as a volume's, a square, 1 at the top.
constexpr float sendGain(int32_t send) {
	float const x = static_cast<float>(send) / static_cast<float>(kMostSend);
	return x * x;
}

inline constexpr double kSampleRate = 44100;
/// What the memory holds, in samples: 1.022 s. Every length below is in samples of 44.1 kHz.
inline constexpr int32_t kMemory = 45059;

/// 2 to the power of semitones / 12, the same on every machine.
float ratioOf(float semitones);

/// GRANULAR's grain with these settings: what sounds, so a high pitch makes it shorter.
float grainSize(Settings const& settings);
/// How far back GRANULAR's grains are taken.
float grainPosition(Settings const& settings);

/// RETURN as whole decibels; nothing for 0, which is off.
constexpr int32_t returnDecibels(int32_t level) {
	return level - 49;
}
/// TONE's two filters in Hz: 16000 and 15.6, each out of the way, at 50.
float toneLowpass(int32_t tone);
float toneHighpass(int32_t tone);

/// The longest note value there may be: a little is left for the crossfade of a loop.
inline constexpr double kLongestTime = kMemory - 0.006 * kSampleRate;

/// The entries of kTimes offered for TIME or LOOP. Empty if least > most.
Range playableTimes(double sixteenth, Control control);
inline int32_t timesThatFit(double sixteenth, Control control = Control::position) {
	Range const range = playableTimes(sixteenth, control);
	return range.most - range.least + 1;
}
/// Too short: the next long enough. Too long: halve until it fits, rounding down to a note in the list.
/// If no note fits, play the longest time the memory holds or the shortest the echo or loop can play.
inline constexpr int32_t kAll = -1;
inline constexpr int32_t kMinTime = -2;
inline constexpr int32_t kMinLoop = -3;
int32_t timeThatPlays(int32_t chosen, double sixteenth, Control control = Control::position);
/// The length of what timeThatPlays() says.
double timeInSamples(int32_t plays, double sixteenth);
/// A frozen DELAY's POSITION: how many sixteenths back there is room for, this value of LOOP being chosen.
int32_t mostStepsBack(int32_t loop, double sixteenth);

} // namespace hosted::haze
