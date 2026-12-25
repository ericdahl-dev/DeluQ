// The Push 2's Master knob, the parts that need no engine (docs/ux/push-everyday.md section 2): its steps as the Deluge's
// detents, and the turn that goes on after what it was scrolling has closed. What a turn does is decided on the
// firmware's thread as it is taken (master_command_engine.h). No firmware headers.
#pragma once
#include <cstdint>

namespace master_command {

/// The Deluge's SELECT has a detent for each 8 of the knob's steps, about 26 a turn (surface_mapping.cpp,
/// kSmoothStepsPerDetent). Turned back, the steps short of a detent are dropped.
struct Detents {
	static constexpr int kSteps = 8;
	int steps = 0; ///< Short of a detent

	int take(int turned) {
		if ((steps > 0 && turned < 0) || (steps < 0 && turned > 0)) {
			steps = 0;
		}
		steps += turned;
		int const whole = steps / kSteps; // toward zero, either way
		steps -= whole * kSteps;
		return whole;
	}
};

/// What the knob was scrolling (a menu, a browser, a preset) doesn't spill into the volume once that has closed: the same
/// hand's steps are dropped until the finger lifts or has rested.
class Spill {
public:
	static constexpr double kRest = 0.3; ///< Seconds
	/// Steps taken at this time that scrolled something, or came while a song loaded.
	void scrolled(uint32_t grip, double now) {
		scrolling_ = true;
		grip_ = grip;
		last_ = now;
	}
	/// Whether steps taken now, for the volume, are still that turn's.
	bool drops(uint32_t grip, double now) {
		scrolling_ = scrolling_ && grip == grip_ && now - last_ < kRest;
		last_ = now;
		return scrolling_;
	}

private:
	bool scrolling_ = false;
	uint32_t grip_ = 0;
	double last_ = 0;
};

} // namespace master_command
