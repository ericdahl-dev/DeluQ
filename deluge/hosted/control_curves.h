/* SPDX-License-Identifier: GPL-3.0-or-later */
// The curves between a control's position and an engine's value (hosted_engine.h, "live controls"), for any hosted
// engine. A position is a Deluge param value: the whole signed 32-bit range, where a knob's 129 steps are 2^25 apart
// and the top step is the largest value. Whole-number maths only, so a PC and the board agree to the bit. Each curve
// comes with its inverse, and every whole value of a range has a position that gives exactly that value back, so a
// preset's own values can be shown and played as positions (control_curves_tests.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace hosted::curve {

/// A position as 0 .. 2^32-1, bottom to top.
constexpr uint32_t up(int32_t position) {
	return static_cast<uint32_t>(position) ^ 0x80000000u;
}
constexpr int32_t down(uint64_t x) {
	return static_cast<int32_t>(static_cast<uint32_t>(x > 0xFFFFFFFFu ? 0xFFFFFFFFu : x) ^ 0x80000000u);
}

/// Equal amounts for equal steps, min at the bottom and max at the top. For ranges under 2^31.
constexpr int32_t linear(int32_t position, int32_t min, int32_t max) {
	const uint64_t range = static_cast<uint64_t>(static_cast<int64_t>(max) - min);
	return static_cast<int32_t>(min + static_cast<int64_t>((up(position) * range + 0x7FFFFFFFu) / 0xFFFFFFFFu));
}
constexpr int32_t linearPosition(int32_t value, int32_t min, int32_t max) {
	value = value < min ? min : (value > max ? max : value);
	const uint64_t range = static_cast<uint64_t>(static_cast<int64_t>(max) - min);
	const uint64_t offset = static_cast<uint64_t>(static_cast<int64_t>(value) - min);
	return range == 0 ? down(0) : down((offset * 0xFFFFFFFFu + range / 2) / range);
}

/// `choices` equal zones, 0 at the bottom; the inverse gives a zone's middle.
constexpr int32_t choice(int32_t position, int32_t choices) {
	return static_cast<int32_t>((static_cast<uint64_t>(up(position)) * static_cast<uint32_t>(choices)) >> 32);
}
constexpr int32_t choicePosition(int32_t value, int32_t choices) {
	value = value < 0 ? 0 : (value >= choices ? choices - 1 : value);
	return down(((2 * static_cast<uint64_t>(value) + 1) << 32) / (2 * static_cast<uint32_t>(choices)));
}

/// A table of 129 rising values, one a knob step, with straight lines between them.
using Table = std::span<const int32_t, 129>;
constexpr int32_t table(int32_t position, Table points) {
	const uint32_t x = up(position);
	const uint32_t step = x >> 25;
	const int64_t part = x & 0x1FFFFFFu;
	const int64_t rise = static_cast<int64_t>(points[step + 1]) - points[step];
	return static_cast<int32_t>(points[step] + ((rise * part + (1 << 24)) >> 25));
}
constexpr int32_t tablePosition(int32_t value, Table points) {
	if (value <= points[0]) {
		return down(0);
	}
	if (value >= points[128]) {
		return down(0xFFFFFFFFu);
	}
	uint32_t step = 0;
	while (points[step + 1] <= value) {
		step++;
	}
	const int64_t rise = static_cast<int64_t>(points[step + 1]) - points[step];
	const int64_t part = ((static_cast<int64_t>(value) - points[step]) << 25) / rise;
	// the first position of the step's part that rounds to the value, or the one after
	uint64_t x = (static_cast<uint64_t>(step) << 25) + static_cast<uint64_t>(part);
	while (table(down(x), points) < value) {
		x++;
	}
	return down(x);
}

/// Envelope times in ms for a knob's steps: from step 16 up, the conversion fm1-8p uses for the JX-8P's own time
/// knobs (its tools/jx8p.py: decay and release 9.884 (2.6717^(k/16) - 0.1327), attack 14.1821 (2.6607^(k/16) -
/// 0.4954)); steps 0 to 15 rise evenly from 0 to step 16's time; step 128 is the engine's longest. Made once from
/// those formulas and written out, so no build computes a power.
inline constexpr int32_t kAttackMs[129] = {
    0, 2, 4, 6, 8, 10, 12, 13, 15, 17, 19, 21,
    23, 25, 27, 29, 31, 33, 36, 38, 41, 44, 47, 51,
    55, 58, 63, 67, 72, 77, 82, 87, 93, 100, 106, 114,
    121, 129, 138, 147, 157, 167, 178, 190, 202, 215, 229, 244,
    260, 277, 295, 314, 334, 356, 379, 403, 429, 456, 485, 516,
    549, 585, 622, 662, 704, 749, 796, 847, 901, 958, 1019, 1084,
    1152, 1225, 1303, 1386, 1474, 1567, 1666, 1772, 1884, 2003, 2130, 2265,
    2408, 2561, 2723, 2895, 3078, 3272, 3479, 3699, 3933, 4181, 4445, 4726,
    5025, 5342, 5679, 6038, 6419, 6825, 7256, 7714, 8201, 8718, 9268, 9854,
    10475, 11137, 11839, 12587, 13381, 14225, 15123, 16077, 17092, 18170, 19316, 20535,
    21831, 23208, 24672, 26229, 27884, 29643, 31513, 33501, 40000
};
inline constexpr int32_t kDecayMs[129] = {
    0, 2, 3, 5, 6, 8, 9, 11, 13, 14, 16, 17,
    19, 20, 22, 24, 25, 27, 29, 30, 32, 35, 37, 39,
    42, 45, 47, 51, 54, 57, 61, 65, 69, 74, 78, 84,
    89, 95, 101, 107, 114, 121, 129, 137, 146, 155, 165, 176,
    187, 199, 212, 225, 240, 255, 271, 288, 307, 326, 347, 369,
    393, 418, 444, 472, 502, 534, 568, 604, 643, 683, 727, 773,
    822, 874, 929, 988, 1051, 1118, 1189, 1264, 1344, 1429, 1520, 1616,
    1719, 1828, 1944, 2067, 2198, 2337, 2485, 2643, 2810, 2988, 3178, 3379,
    3593, 3821, 4063, 4321, 4594, 4886, 5195, 5524, 5874, 6246, 6642, 7063,
    7511, 7986, 8492, 9030, 9603, 10211, 10858, 11546, 12277, 13055, 13882, 14761,
    15697, 16691, 17748, 18873, 20068, 21340, 22691, 24129, 32000
};

/// A balance between two levels whose louder one is `loud`: at the bottom the first alone, at the top the second
/// alone, at the center both at `loud`.
struct Pair {
	int32_t first;
	int32_t second;
};
constexpr Pair balance(int32_t position, int32_t loud) {
	const uint64_t x = up(position);
	const uint64_t half = 0x80000000u;
	if (x <= half) {
		return {loud, static_cast<int32_t>((static_cast<uint64_t>(loud) * x + half / 2) / half)};
	}
	return {static_cast<int32_t>((static_cast<uint64_t>(loud) * (0x100000000u - x) + half / 2) / half), loud};
}
/// The position that gives exactly these two levels, when the louder one is `loud` (as any pair's louder one is).
constexpr int32_t balancePosition(Pair levels) {
	const uint64_t half = 0x80000000u;
	const int32_t loud = levels.first > levels.second ? levels.first : levels.second;
	if (loud <= 0 || levels.first == levels.second) {
		return down(half);
	}
	if (levels.first == loud) {
		return down((static_cast<uint64_t>(levels.second) * half + static_cast<uint32_t>(loud) / 2) / static_cast<uint32_t>(loud));
	}
	return down(0x100000000u - (static_cast<uint64_t>(levels.first) * half + static_cast<uint32_t>(loud) / 2) / static_cast<uint32_t>(loud));
}

/// An engine's patchPosition() never gives the value a Slot keeps for "unset" (hosted_slot.h, Slot::kUnset): the next
/// position plays the same value.
inline constexpr int32_t kUnsetMarker = 1;
constexpr int32_t notTheMarker(int32_t position) {
	return position == kUnsetMarker ? kUnsetMarker + 1 : position;
}

/// Cents above MIDI note 0 (8.176 Hz) as thousandths of a Hz, to within 0.02 %.
constexpr uint64_t milliHzOfCents(int32_t cents) {
	constexpr int32_t kSemitone[13] = {8176, 8662, 9177, 9723, 10301, 10913, 11562, 12250, 12978, 13750, 14568, 15434, 16352};
	cents = cents < 0 ? 0 : cents;
	const int32_t octave = cents / 1200;
	const int32_t semitone = (cents % 1200) / 100;
	const int32_t part = cents % 100;
	const int64_t within = kSemitone[semitone] + (static_cast<int64_t>(kSemitone[semitone + 1] - kSemitone[semitone]) * part) / 100;
	return static_cast<uint64_t>(within) << octave;
}

} // namespace hosted::curve
