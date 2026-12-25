// The Push 2's Mix page sets the tracks' volumes (Dex 8sy351of, docs/ux/push-mix-page.md section 12): track encoder n
// turns the volume of the track in strip n. The surface asks for it with a command (command.h, TurnParam), its steps as
// they came, for the strip and the Push's window it was turned in; on the firmware's thread (mix_command_engine.h) the
// steps become knob positions, here. No firmware headers.
//
// Step scaling: the Push 2's track encoders send about 210 steps a turn (Push 2 doc, Encoders), and a gold knob's
// parameter has 128 knob positions (-64 to +64, View::calculateKnobPosForModEncoderTurn()). Two knob positions every
// three steps sweep the volume from bottom to top in 192 steps, about 0.9 of a turn: one turn covers the whole range
// with a little to spare, and one step is never more than one position. No acceleration: the Push's encoders are fine
// enough without. Steps short of a position wait for the next ones; turning back drops them (Carry).
#pragma once
#include <algorithm>
#include <cstdint>

namespace mix_command {

/// The Mix page's strips: one under each track encoder.
inline constexpr int kStrips = 8;
/// The Push's window over the Session grid: 0 or kStrips columns right of the Deluge's left edge (surface_core.h).
inline constexpr int kWindows = 2;
inline constexpr int kSlots = kWindows * kStrips;

/// The scaling above, in units: a step is kUnitsPerStep of them, a knob position kUnitsPerKnobPosition.
inline constexpr int32_t kUnitsPerStep = 2;
inline constexpr int32_t kUnitsPerKnobPosition = 3;

/// The slot for a strip (0 to kStrips - 1) in the window whose first column is window (0 or kStrips), or -1.
inline int slot(int window, int strip) {
	if ((window != 0 && window != kStrips) || strip < 0 || strip >= kStrips) {
		return -1;
	}
	return window + strip;
}

/// The most knob positions one take turns: a knob's whole range, bottom to top.
inline constexpr int32_t kMaxPositions = 128;

/// The firmware's side of the scaling, one for each knob: steps taken to whole knob positions (+ up), with what is short
/// of a position kept for the next steps. Steps the other way drop what was kept (not whole positions), as the
/// surface's other encoders drop their carried steps (surface_core.cpp). A take of more steps than kMaxPositions turns
/// that many positions, the rest dropped.
struct Carry {
	int32_t units = 0; ///< Short of a position: -2 to 2

	int32_t positions(int32_t taken) {
		if (taken == 0) {
			return 0;
		}
		constexpr int32_t kMaxSteps = kMaxPositions * kUnitsPerKnobPosition / kUnitsPerStep;
		int32_t const added = std::clamp(taken, -kMaxSteps, kMaxSteps) * kUnitsPerStep;
		if ((units > 0 && added < 0) || (units < 0 && added > 0)) {
			units = 0;
		}
		units += added;
		int32_t const whole = units / kUnitsPerKnobPosition; // toward zero, either way
		units -= whole * kUnitsPerKnobPosition;
		return whole;
	}
};

/// A knob whose parameter has a center, a pan: turned onto the center it rests there for kSteps of the Push 2's steps
/// before it goes on, so it can be found without looking (Eric, 2026-12-24). Turned back it leaves at once. However the
/// steps are taken, one by one or a whole turn at once, the knob ends in the same place.
struct CenterStop {
	/// About 20 degrees of the encoder's turn (210 steps).
	static constexpr int32_t kSteps = 12;

	/// Knob positions to turn: up to the center, then on past it. Two turns, as the parameter-edit seam stops one that
	/// would cross the center.
	struct Turn {
		int32_t first = 0;
		int32_t then = 0;
		bool operator==(Turn const&) const = default;
	};

	/// The knob turned by these steps, its parameter at this position now: -64 to 64, 0 the center.
	Turn turn(int32_t steps, int32_t at) {
		int32_t const way = steps < 0 ? -1 : 1;
		if (at != 0 || way != way_) {
			left_ = 0; // Turned back, or moved by something else
		}
		way_ = way;
		Turn out;
		int32_t* part = &out.first;
		constexpr int32_t kMost = kMaxPositions * kUnitsPerKnobPosition / kUnitsPerStep + kSteps; // From end to end
		for (int32_t left = std::min(steps < 0 ? -std::max(steps, -kMost) : steps, kMost); left > 0; left--) {
			if (left_ > 0) {
				left_--;
				continue;
			}
			int32_t const moved = carry_.positions(way);
			if (moved == 0 || at + moved > 64 || at + moved < -64) {
				continue;
			}
			at += moved;
			*part += moved;
			if (at == 0) {
				left_ = kSteps;
				carry_ = {};
				part = &out.then;
			}
		}
		return out;
	}

private:
	Carry carry_;
	int32_t left_ = 0; ///< Steps the center still takes
	int32_t way_ = 0;  ///< The last turn's: 1 or -1
};

} // namespace mix_command
