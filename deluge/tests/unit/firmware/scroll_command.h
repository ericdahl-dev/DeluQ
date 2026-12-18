// The scroll command (docs/push2-ux-spec.md 7.1): the view that is up scrolled by a bar at any zoom (Page Left and
// Right), or by a screen (Left and Right from the edge of the Push 2's window). No front-panel control of the Deluge
// does that, so it is a command of the host's own. Two threads meet here. Whoever plays the surface asks for scrolls,
// on any thread, without blocking; the running firmware takes them on its own thread (scroll_command_engine.h), and
// publishes which ways the view can scroll, which the surface shows on the buttons' LEDs. No firmware headers.
#pragma once
#include "front_panel.h"
#include <atomic>
#include <cstdint>

namespace scroll_command {

using front_panel::Scroll;

/// Scrolls asked for and not yet taken, by unit (Scroll), later less earlier: opposite ones cancel.
inline std::atomic<int> waiting[2]{0, 0};

/// Asks for one scroll of this unit, later (direction 1) or earlier (-1). From any thread, without blocking. Bytes
/// already queued for the firmware on the PIC link (a Shift press, say) are read before it is taken.
inline void ask(Scroll unit, int direction) {
	waiting[int(unit)].fetch_add(direction, std::memory_order_release);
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

/// From any thread: whether every scroll asked for has been taken (or dropped), and what possible() says is as it
/// stands after them. The firmware publishes before it marks a scroll taken.
inline bool settled() {
	return waiting[0].load(std::memory_order_acquire) == 0 && waiting[1].load(std::memory_order_acquire) == 0;
}

/// From any thread: which ways the view could scroll when the firmware last said.
inline Possible possible() {
	uint8_t const b = possibleBits.load(std::memory_order_acquire);
	return {bool(b & 1), bool(b & 2), bool(b & 4), bool(b & 8)};
}

} // namespace scroll_command
