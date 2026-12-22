// The share sync asked for from the Push 2 (Dex xdxkitf0: Setup held, then Browse): whoever plays the surface asks, on
// any thread, without blocking; the engine takes it on the firmware's thread between two slices of the main loop
// (share_sync_engine.h), which decides whether it can sync now. Setup tapped alone asks for the combo's hint the same
// way. No firmware headers.
#pragma once
#include <atomic>

namespace share_sync_request {

/// A sync asked for and not yet taken. Asking again before it is taken is the same one ask.
inline std::atomic<bool> asked{false};
/// Syncs asked for, ever (for the surface's tests).
inline std::atomic<unsigned> asks{0};

/// From any thread.
inline void ask() {
	asks.fetch_add(1, std::memory_order_relaxed);
	asked.store(true, std::memory_order_release);
}

/// The firmware's thread: whether a sync was asked for since the last take.
inline bool take() {
	return asked.exchange(false, std::memory_order_acq_rel);
}

/// The combo's hint asked for (Setup tapped alone): the engine shows it as a popup.
inline std::atomic<bool> hintAsked{false};
inline std::atomic<unsigned> hints{0};
inline void hint() {
	hints.fetch_add(1, std::memory_order_relaxed);
	hintAsked.store(true, std::memory_order_release);
}
inline bool takeHint() {
	return hintAsked.exchange(false, std::memory_order_acq_rel);
}

} // namespace share_sync_request
