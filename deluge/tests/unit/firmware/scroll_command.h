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

/// Whether the firmware's task takes scrolls (scroll_command_engine.h, install()): with none, ask() takes nothing.
inline std::atomic<bool> installed{false};

/// The one scroll asked for and not yet taken: 0 for none, else 1 + unit * 2 + (direction > 0), with kTaking added
/// once the firmware has claimed it. One at a time: the front panel sends nothing after a scroll until it is taken
/// (front_panel.h), so no scroll waits behind another, and nothing asked for after it is read before it.
inline std::atomic<uint8_t> asked{0};
inline constexpr uint8_t kTaking = 0x80;

/// Scrolls asked for, ever: the surface times each from its own ask (surface_link.cpp), not from the first of a run of
/// them asked one after another.
inline std::atomic<uint32_t> asks{0};

/// Screens asked for that weren't scrolled (the view's end, a view that doesn't scroll, Shift on, given up waiting),
/// ever, earlier and later: the surface moved its window for each, and moves it back.
inline std::atomic<uint32_t> screensRefused[2]{0, 0}; ///< [0] earlier, [1] later

/// From any thread: whether a scroll asked for waits to be taken.
inline bool pending() {
	return asked.load(std::memory_order_acquire) != 0;
}

/// A scroll asked for, as its unit and direction.
struct Asked {
	Scroll unit;
	int direction;
};
inline Asked decode(uint8_t what) {
	what &= uint8_t(~kTaking);
	return {Scroll((what - 1) / 2), (what - 1) % 2 != 0 ? 1 : -1};
}

/// Counts a screen not scrolled, for the surface to move its window back.
inline void refused(uint8_t what) {
	Asked const a = decode(what);
	if (a.unit == Scroll::screen) {
		screensRefused[a.direction > 0 ? 1 : 0].fetch_add(1, std::memory_order_release);
	}
}

/// The code asked holds for a scroll.
inline uint8_t encode(Scroll unit, int direction) {
	return uint8_t(1 + int(unit) * 2 + (direction > 0 ? 1 : 0));
}

/// Asks for one scroll of this unit, later (direction 1) or earlier (-1). From the front panel's thread, after the
/// PIC bytes asked for before it are queued: the firmware, which reads asked before the PIC link, then sees them. False,
/// asking nothing, if nothing takes scrolls (the firmware's task not installed) or one still waits: a screen is then
/// counted refused, for the surface's window to go back.
inline bool ask(Scroll unit, int direction) {
	uint8_t const what = encode(unit, direction);
	uint8_t expected = 0;
	if (!installed.load(std::memory_order_acquire)
	    || !asked.compare_exchange_strong(expected, what, std::memory_order_acq_rel)) {
		refused(what);
		return false;
	}
	asks.fetch_add(1, std::memory_order_release);
	return true;
}

/// The firmware's thread: the scroll asked for and not yet claimed, or 0. Read before the PIC link: the bytes asked
/// for before it are then there to read.
inline uint8_t waitingAsk() {
	uint8_t const what = asked.load(std::memory_order_acquire);
	return (what & kTaking) != 0 ? 0 : what;
}

/// The firmware's thread: the scroll asked for, if the firmware can take it now as far as the PIC link goes, or 0. What
/// was asked is read first, then the link: the bytes asked for before it were queued before it was asked, so they show
/// in bytesWaiting() (serial_ports::picBytesWaiting()), and nothing after it is queued until it is taken
/// (front_panel.h). Taken once they're all read.
template <typename BytesWaiting>
uint8_t takeable(BytesWaiting bytesWaiting) {
	uint8_t const what = waitingAsk();
	if (what == 0 || bytesWaiting() > 0) {
		return 0;
	}
	return what;
}

/// The firmware's thread: claims the scroll waitingAsk() gave, so the surface no longer gives up on it (cancel()).
/// False if the surface gave up on it first.
inline bool claim(uint8_t what) {
	return asked.compare_exchange_strong(what, uint8_t(what | kTaking), std::memory_order_acq_rel);
}

/// The firmware's thread: the scroll claimed is done, scrolled or not. Publish possible() first: settled() then
/// means it is up to date.
inline void finish(bool scrolled) {
	uint8_t const what = asked.load(std::memory_order_acquire);
	if (!scrolled) {
		refused(what);
	}
	asked.store(0, std::memory_order_release);
}

/// The surface's thread: gives up on a scroll the firmware hasn't claimed (it can't take scrolls now: a song loading,
/// no view up), so what waits behind it on the front panel goes on. Counted as refused. False if claimed, or none.
inline bool cancel() {
	uint8_t what = waitingAsk();
	if (what == 0 || !asked.compare_exchange_strong(what, 0, std::memory_order_acq_rel)) {
		return false;
	}
	refused(what);
	return true;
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
