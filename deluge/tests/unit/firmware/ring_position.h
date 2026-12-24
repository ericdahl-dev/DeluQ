// The codec's place in the TX ring, as the player moves it and as the engine sees it (host_audio_alsa.cpp).
//
// On the Deluge the DMA takes the ring a sample at a time, so the room the engine finds grows smoothly. Here the player
// takes 32 frames as the sound card asks for them. On the UNO Q the card's periods now and then stop for 2.1 to 2.8 ms
// (about every 306 s), then three or four come within some 15 us. The card's own buffer covers that, and is full again
// at once; but the engine saw 96 of the ring's 128 frames go in no time, took it for overload, and cut a voice
// (Dex ea1nswib). So periods that come closer together than kLeastApart are shown to the engine that far apart: twice
// the card's pace, so it catches up in about a period, from room it can see grow as it would on the Deluge.
//
// The place shown is never past the player's own: the engine can't render over frames the player hasn't taken.
// Periods at the card's usual pace, and a late engine's, are seen the moment they are taken.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace host_audio {

class RingPosition {
public:
	static constexpr uint32_t kPeriod = 32; ///< Frames the player takes at a time
	static constexpr uint32_t kRing = 128;  ///< SSI_TX_BUFFER_NUM_SAMPLES
	/// Half a period (32 / 44100 / 2 s), in the host clock's ticks (33.33 MHz).
	static constexpr uint64_t kLeastApart = 33330000ull * kPeriod / 44100 / 2;

	/// The player: it has taken the period before frame (a multiple of kPeriod, below kRing), at the host clock's now.
	void moved(uint32_t frame, uint64_t now) {
		uint64_t const lastSeenAt = state_.load(std::memory_order_relaxed) / kPeriods;
		// At most a ring less a period held back: a whole ring would look like nothing at all.
		uint64_t const seenAt = std::clamp(lastSeenAt + kLeastApart, now, now + (kPeriods - 1) * kLeastApart);
		state_.store(seenAt * kPeriods + frame / kPeriod, std::memory_order_release);
	}
	/// Once the player has stopped: the engine sees its place as it is.
	void settle() { state_.store(taken() / kPeriod, std::memory_order_release); }
	/// The player's own place: the next frame it takes.
	[[nodiscard]] uint32_t taken() const {
		return (uint32_t)(state_.load(std::memory_order_relaxed) % kPeriods) * kPeriod;
	}
	/// The engine: how far the ring is free to render into, at the host clock's now.
	[[nodiscard]] uint32_t shown(uint64_t now) const {
		uint64_t const state = state_.load(std::memory_order_acquire);
		uint64_t const seenAt = state / kPeriods;
		// The periods held back are kLeastApart apart, the last seen at seenAt.
		uint64_t const heldBack = now >= seenAt ? 0 : (seenAt - now + kLeastApart - 1) / kLeastApart;
		return (uint32_t)((state + kPeriods - std::min(heldBack, kPeriods - 1)) % kPeriods) * kPeriod;
	}

private:
	static constexpr uint64_t kPeriods = kRing / kPeriod;
	/// When the engine sees the last move, and the place after it, in one word: read together, without a lock.
	std::atomic<uint64_t> state_{0};
	static_assert(std::atomic<uint64_t>::is_always_lock_free);
};

} // namespace host_audio
