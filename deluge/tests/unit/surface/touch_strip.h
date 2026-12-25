// The Push 2's touch strip (docs/push2-ux-spec.md 7.3), pure: what the strip says (touched, released, where the finger
// is) and what the firmware says (Note view or not, where the view is among its rows) in; rows to scroll, a pitch bend
// and the strip's sysex (its mode, its LEDs) out. Push 2 doc, "2.10 Touch Strip": the strip sends note 12, velocity 127
// on touch and 0 on release, and its position as 14-bit pitch bend, 0 at the bottom to 16320 at the top.
//
// Outside Note view a swipe scrolls the rows, relative to where the finger first lands: one row for each eighth of the
// strip moved, up for up, as the Y encoder's detents (the knob stays for single steps). The LEDs show where the view is
// among its rows, as one lit point. In Note view the strip is a pitch bend, centered when the finger lifts, and the
// Push 2 lights its LEDs itself, as its default bend display.
#pragma once
#include "command.h"
#include "touch_strip_command.h"
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace surface {

class TouchStrip {
public:
	using RowPlace = touch_strip_command::RowPlace;

	/// The strip's touch: note on, note 12, velocity 127 touched, 0 released (Push 2 doc, "2.10 Touch Strip").
	static constexpr uint8_t kTouchNote = 12;
	/// An eighth of the strip, in pitch bend's 14 bits: a row.
	static constexpr int kEighth = 2048;
	static constexpr int kLeds = 31; ///< LED 0 at the bottom, 30 at the top
	/// The touch strip configuration flags (Push 2 doc, "Touch Strip Configuration"). Note view: the default, the Push 2
	/// lighting its LEDs as a point, returning to the center, sending pitch bend. Elsewhere: the host lighting the LEDs
	/// by sysex, pitch bend sent, no return (the doc's example 0x03).
	static constexpr uint8_t kBendConfig = 0x68;
	static constexpr uint8_t kScrollConfig = 0x03;

	/// What the strip asks for.
	struct Effect {
		int rows = 0;                         ///< Rows to scroll: positive up, as the Y encoder's detents clockwise
		std::optional<int> bend;              ///< A pitch bend for the instrument, 14 bits, kCenter none
		std::vector<std::vector<uint8_t>> sysex; ///< Whole sysex messages for the Push 2, F0 to F7, in order
	};

	/// When the Push 2 is (re)initialized: its mode for this view, and in other views its LEDs.
	Effect start(bool noteView);
	/// At a clean exit: the strip's default mode back, and the bend centered if one is held.
	Effect stop();
	/// The finger down (true) or lifted. A swipe starts where the finger first lands, so a new touch never jumps.
	Effect touched(bool on);
	/// Where the finger is, 14 bits. Nothing while the strip isn't touched.
	Effect moved(int position);
	/// The firmware in or out of Note view. A swipe or bend under way ends: the finger counts again once lifted and put
	/// down, in the new view's way.
	Effect view(bool noteView);
	/// Where the firmware says the view is among its rows, or nothing (no rows to scroll).
	Effect place(std::optional<RowPlace> place);

	/// Whether a finger on the strip counts: touched, in this view.
	bool touched() const { return touched_; }

	/// Set Touch Strip LEDs (Push 2 doc, ID 0x19) for these 31 LEDs, color indices 0-7, LED 0 the bottom.
	static std::vector<uint8_t> ledsSysex(std::array<uint8_t, kLeds> const& leds);

private:
	/// The bend back to the center, if one is held.
	void center(Effect& out);
	/// The strip's mode for the view, and outside Note view its LEDs, sent afresh.
	void mode(Effect& out);
	/// Outside Note view: the LED for where the view is among its rows, if it changed (none lit with no place).
	void showPlace(Effect& out);

	static constexpr int kNotSent = -2;
	int pointSent_ = kNotSent; ///< The LED last lit outside Note view, -1 for none, or kNotSent
	bool noteView_ = false;
	bool touched_ = false;          ///< The finger down, and counted: touched in this view
	bool bending_ = false;          ///< A bend other than the center asked for, and not centered since
	std::optional<int> anchor_;     ///< Where the swipe stands: rows are counted from here
	/// Where the view is among its rows: as the firmware last said, moved by the rows asked for since
	std::optional<RowPlace> place_;
};

} // namespace surface
