// The Push 2's Mix page sets the tracks' volumes (Dex 8sy351of, docs/ux/push-mix-page.md section 12): track encoder n
// turns the volume of the track in strip n. Two threads meet here. The surface adds the encoder's steps, on any thread,
// without blocking, for the strip and the Push's window it was turned in; the running firmware's task
// (mix_command_engine.h) takes them on its own thread, finds the track in that strip from the song as it is then, and
// turns that track's volume as the Deluge's volume gold knob turns it. No firmware headers.
//
// Step scaling: the Push 2's track encoders send about 210 steps a turn (Push 2 doc, Encoders), and a gold knob's
// parameter has 128 knob positions (-64 to +64, View::calculateKnobPosForModEncoderTurn()). Two knob positions every
// three steps sweep the volume from bottom to top in 192 steps, about 0.9 of a turn: one turn covers the whole range
// with a little to spare, and one step is never more than one position. No acceleration: the Push's encoders are fine
// enough without. Steps short of a position wait for the next ones; turning back drops them.
#pragma once
#include <atomic>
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

/// Whether the firmware's task takes turns (mix_command_engine.h, install()): with none, askTurn() takes nothing.
inline std::atomic<bool> installed{false};

/// The units turned and not yet taken, for each window's strip (slot()): the window is part of the slot, so a turn in
/// one window never lands on the track of the other, whenever the firmware takes it.
inline std::atomic<int32_t> units[kSlots]{};

/// The slot for a strip (0 to kStrips - 1) in the window whose first column is window (0 or kStrips), or -1.
inline int slot(int window, int strip) {
	if ((window != 0 && window != kStrips) || strip < 0 || strip >= kStrips) {
		return -1;
	}
	return window + strip;
}

/// From the surface's thread: the encoder of strip turned by steps (Push 2 steps, + clockwise), in that window. False
/// if nothing took it: no task installed, or no such strip.
inline bool askTurn(int window, int strip, int steps) {
	int const at = slot(window, strip);
	if (at < 0 || !installed.load(std::memory_order_acquire)) {
		return false;
	}
	int32_t const added = steps * kUnitsPerStep;
	int32_t was = units[at].load(std::memory_order_relaxed);
	int32_t now;
	do {
		// A reversal drops what was carried the other way, as the surface's other encoders do (surface_core.cpp)
		now = (was > 0 && added < 0) || (was < 0 && added > 0) ? added : was + added;
	} while (!units[at].compare_exchange_weak(was, now, std::memory_order_acq_rel, std::memory_order_relaxed));
	return true;
}

/// The firmware's thread: the whole knob positions turned in a slot since it last took them (+ up), leaving what is
/// short of a position for later.
inline int32_t takeKnobPositions(int at) {
	int32_t was = units[at].load(std::memory_order_relaxed);
	int32_t positions;
	do {
		positions = was / kUnitsPerKnobPosition; // toward zero, either way
		if (positions == 0) {
			return 0;
		}
	} while (!units[at].compare_exchange_weak(was, was - positions * kUnitsPerKnobPosition, std::memory_order_acq_rel,
	                                          std::memory_order_relaxed));
	return positions;
}

/// Every turn waiting dropped.
inline void clear() {
	for (auto& u : units) {
		u.store(0, std::memory_order_release);
	}
}

} // namespace mix_command
