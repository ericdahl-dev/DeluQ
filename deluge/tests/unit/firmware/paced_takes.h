// A sound card whose own periods are longer than the Codec ring's 32 frames (a full-speed USB dongle's are a millisecond at
// least): when the player takes each of the ring's periods for it, and how much it is given to hold.
//
// Such a card has room for several of the ring's periods at once, and then for none until its next interrupt. Taken so, they
// would leave the engine half the ring to render in, or nothing. So they are taken one after another instead, each a sixteenth
// sooner after the last than it plays. The card's room is then filled again just before its next period, whatever that is, and
// the engine has 15/16 of the time it has on a card with 32-frame periods. The card's buffer pays for it: a period more.
//
// Pure: the time is given to it, on the player's thread.
#pragma once
#include "ring_position.h"
#include <algorithm>
#include <cstdint>

namespace host_audio {

class PacedTakes {
public:
	static constexpr int64_t kApartNs = 1'000'000'000ll * RingPosition::kPeriod / 44100 * 15 / 16;

	/// The time before which the next period isn't taken.
	[[nodiscard]] int64_t due() const { return due_; }
	/// One is being taken now: it was due, and the card has room.
	void taking(int64_t now) {
		// Late by a little, the one after comes that much sooner. By more, it is let go: they would bunch.
		due_ = std::max(due_, now - kApartNs / 4) + kApartNs;
	}

private:
	int64_t due_ = INT64_MIN;
};

/// The buffer asked of a card at this rate and with this period, in its frames. Less a period, it is what is under way as the
/// driver makes the next USB transfer: 96 frames of 44.1 kHz at least, or the card doesn't keep its rate
/// (docs/benchmarks/card-buffer.md). Three periods at least, if they are paced: one plays, one waits, and one is being filled.
constexpr unsigned cardBuffer(unsigned rate, unsigned period) {
	unsigned const underWay = (3 * RingPosition::kPeriod * rate + 44099) / 44100;
	return period * std::max(period > RingPosition::kPeriod ? 3u : 0u, 1 + (underWay + period - 1) / period);
}
static_assert(cardBuffer(44100, 32) == 128);

} // namespace host_audio
