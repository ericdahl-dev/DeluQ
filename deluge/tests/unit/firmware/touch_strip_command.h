// The Push 2's touch strip and the firmware (docs/push2-ux-spec.md 7.3). Two threads meet here. The surface asks for a
// pitch bend in Note view, on any thread, without blocking; the running firmware's task (touch_strip_engine.h) bends
// the instrument of the clip that is up with it, on its own thread, and publishes where the view is among its rows,
// which the surface shows on the strip's LEDs and keeps a swipe within. Row scrolling itself is the Y encoder's
// (front_panel.h): nothing here. No firmware headers.
#pragma once
#include <atomic>
#include <cstdint>
#include <optional>

namespace touch_strip_command {

/// Pitch bend as MIDI has it, 14 bits: 0 the bottom, kCenter none, 16383 the top.
inline constexpr int kCenter = 8192;
inline constexpr int kMaxBend = 16383;

/// No bend asked for since the firmware last took one.
inline constexpr int32_t kNone = -1;

/// The latest bend asked for and not yet taken, or kNone: the firmware wants only the latest, so a newer one replaces
/// it, and the center a release asks for is never lost behind an older value.
inline std::atomic<int32_t> bendAsked{kNone};

/// From the surface's thread: bends the instrument of the clip that is up to this (0-16383).
inline void askBend(int value) {
	bendAsked.store(value < 0 ? 0 : value > kMaxBend ? kMaxBend : value, std::memory_order_release);
}

/// The firmware's thread: the bend asked for since the last call, or kNone.
inline int32_t takeBend() {
	return bendAsked.exchange(kNone, std::memory_order_acq_rel);
}

/// Where the view that is up stands among its rows: how many rows it can still scroll down (below) and up (above), as
/// the Y encoder's turn would.
struct RowPlace {
	int below;
	int above;
	bool operator==(RowPlace const&) const = default;
};

/// RowPlace as bits, published by the firmware's thread, read by any: 0 for none (a view with no rows to scroll), else
/// bit 31, below in bits 16-30 and above in bits 0-15.
inline std::atomic<uint32_t> placeBits{0};

/// The firmware's thread: says where the view is, or that it has no rows (nothing).
inline void publishPlace(std::optional<RowPlace> place) {
	uint32_t bits = 0;
	if (place) {
		auto const clamp = [](int rows) { return uint32_t(rows < 0 ? 0 : rows > 0x7FFF ? 0x7FFF : rows); };
		bits = 0x80000000u | clamp(place->below) << 16 | clamp(place->above);
	}
	placeBits.store(bits, std::memory_order_release);
}

/// From any thread: where the firmware last said the view is.
inline std::optional<RowPlace> place() {
	uint32_t const bits = placeBits.load(std::memory_order_acquire);
	if (bits == 0) {
		return std::nullopt;
	}
	return RowPlace{int(bits >> 16 & 0x7FFF), int(bits & 0xFFFF)};
}

} // namespace touch_strip_command
