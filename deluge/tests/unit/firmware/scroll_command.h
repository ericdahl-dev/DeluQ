// What the firmware says back of the scroll (command_path::ScrollBy, command.h; done in scroll_command_engine.cpp): which
// ways the view that is up can scroll, which the surface shows on the buttons' LEDs, and the screens it didn't scroll. No
// firmware headers.
#pragma once
#include "command.h"
#include <atomic>
#include <cstdint>
#include <variant>

namespace scroll_command {

using command_path::Scroll;

/// Screens asked for that weren't scrolled (the view's end, a view that doesn't scroll, Shift on, a song loaded meanwhile,
/// given up waiting), ever, earlier and later: the surface moved its window for each, and moves it back.
inline std::atomic<uint32_t> screensRefused[2]{0, 0}; ///< [0] earlier, [1] later

/// Counts a screen not scrolled; any other command is none.
inline void refused(command_path::Command const& command) {
	if (auto const* scroll = std::get_if<command_path::ScrollBy>(&command);
	    scroll != nullptr && scroll->unit == Scroll::screen) {
		screensRefused[scroll->direction > 0 ? 1 : 0].fetch_add(1, std::memory_order_release);
	}
}

/// Which ways the view that is up can scroll now, by a bar and by a screen. All false where it can't scroll at all
/// (a menu, Session's grid), and before the firmware has said.
struct Possible {
	bool earlierBar = false;
	bool laterBar = false;
	bool earlierScreen = false;
	bool laterScreen = false;
	bool operator==(Possible const&) const = default;
};

/// Possible, as bits: published by the firmware's thread, read by any.
inline std::atomic<uint8_t> possibleBits{0};

/// The firmware's thread: says which ways the view can scroll now.
inline void publish(Possible p) {
	possibleBits.store(uint8_t(p.earlierBar | p.laterBar << 1 | p.earlierScreen << 2 | p.laterScreen << 3),
	                   std::memory_order_release);
}

/// From any thread: which ways the view could scroll when the firmware last said.
inline Possible possible() {
	uint8_t const b = possibleBits.load(std::memory_order_acquire);
	return {bool(b & 1), bool(b & 2), bool(b & 4), bool(b & 8)};
}

} // namespace scroll_command
