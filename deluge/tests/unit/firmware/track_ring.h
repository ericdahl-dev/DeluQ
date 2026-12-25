// The track ring: each track's sound on its own pair of the sound card's outputs, frame for frame beside the mix. It
// has the Codec ring's places (codec_ring.h): the engine puts a track's frames at the places it has just put the same
// frames of the mix in, and the card reads both at the same place, into one write. So they can't slip against each other.
//
// The engine's thread writes, the player's reads, on another core; neither waits. The mix is in its ring a moment before
// its tracks are in this one, and a late engine writes neither: so each period says for itself whether it is whole, and
// which one it is. One that isn't is never played: the tracks are silent for that period, and it is counted.
// Header only, with no firmware in it: every host profile has it, and ThreadTests.
#pragma once
#include "ring_position.h"
#include <array>
#include <atomic>
#include <cstdint>

namespace host_audio {

class TrackRing {
public:
	static constexpr unsigned kMaxPairs = 8; ///< The mix and these are the XR18's 18 outputs
	static constexpr uint32_t kFrames = RingPosition::kRing;
	static constexpr uint32_t kPeriod = RingPosition::kPeriod;
	/// Where each pair's frames are now, left and right in turn; null: silent.
	using Sources = std::array<int32_t const*, kMaxPairs>;

	/// While nothing plays, on the thread that starts and stops the card: for a card with this many pairs besides the
	/// mix's, whose player next takes the period at this place in the ring. What was in the ring is forgotten.
	void start(unsigned pairs, uint32_t place) {
		pairs_ = pairs < kMaxPairs ? pairs : kMaxPairs;
		// On by more than a lap: nothing written before is one of the periods to come.
		uint32_t const past = next_.load(std::memory_order_relaxed) + 2 * kPeriods;
		next_.store(numbered(past, place / kPeriod), std::memory_order_relaxed);
		late_.store(0, std::memory_order_relaxed);
		begun_ = false;
	}
	/// The card's pairs besides the mix's; 0: none, and nothing to write or read here.
	[[nodiscard]] unsigned pairs() const { return pairs_; }

	/// The engine: these frames of the tracks go with those of the mix at this place in the ring, and on from there.
	void write(uint32_t place, uint32_t frames, Sources sources) {
		while (frames > 0) {
			uint32_t const period = place / kPeriod;
			uint32_t const first = place % kPeriod;
			uint32_t const n = frames < kPeriod - first ? frames : kPeriod - first;
			for (unsigned pair = 0; pair < pairs_; pair++) {
				int32_t* const to = &samples_[pair][place * 2];
				int32_t const* const from = sources[pair];
				for (uint32_t i = 0; i < n * 2; i++) {
					__atomic_store_n(&to[i], from != nullptr ? from[i] : 0, __ATOMIC_RELAXED);
				}
				if (from != nullptr) {
					sources[pair] = from + n * 2;
				}
			}
			// Played the next time the player comes to this period, as the mix's frames there are.
			uint64_t const number = numbered(next_.load(std::memory_order_acquire), period);
			uint64_t written = written_[period].load(std::memory_order_relaxed);
			if (written >> 32 != number) {
				written = number << 32;
			}
			uint32_t const mask = (n == kPeriod ? ~0u : (1u << n) - 1) << first;
			written_[period].store(written | mask, std::memory_order_release);
			place = (place + n) % kFrames;
			frames -= n;
		}
	}

	/// The player, once for each period of the mix and after it has copied that: whether the period of the tracks at this
	/// place is whole. If so sample() has it, until the player has moved on.
	bool take(uint32_t place) {
		uint32_t const period = place / kPeriod;
		uint32_t const number = numbered(next_.load(std::memory_order_relaxed), period);
		bool const whole = written_[period].load(std::memory_order_acquire) == ((uint64_t{number} << 32) | 0xFFFFFFFFu);
		next_.store(number + 1, std::memory_order_release);
		begun_ = begun_ || whole;
		if (begun_ && !whole) { // what was in the Codec ring as the card was opened has no tracks here
			late_.fetch_add(1, std::memory_order_relaxed);
		}
		return whole;
	}
	/// A pair's frames from this place in the ring on, left and right in turn: read with load().
	[[nodiscard]] int32_t const* pair(unsigned pair, uint32_t place) const { return &samples_[pair][place * 2]; }
	/// One of them. The engine may be writing it, if it is a whole lap late.
	static int32_t load(int32_t const* sample) { return __atomic_load_n(sample, __ATOMIC_RELAXED); }

	/// From any thread: the periods the tracks were silent for, not being whole in time, since the first that was.
	[[nodiscard]] uint32_t late() const { return late_.load(std::memory_order_relaxed); }

private:
	static constexpr uint32_t kPeriods = kFrames / kPeriod;
	/// The first number from this one on that is this period of the ring's: periods are numbered as they are played.
	static uint32_t numbered(uint32_t from, uint32_t period) { return from + ((period - from) & (kPeriods - 1)); }

	unsigned pairs_ = 0;
	std::array<std::array<int32_t, kFrames * 2>, kMaxPairs> samples_{};
	/// For each period of the ring: the number of the one last written there, and a bit for each frame of it that is.
	std::array<std::atomic<uint64_t>, kPeriods> written_{};
	std::atomic<uint32_t> next_{0}; ///< The number of the period the player takes next
	std::atomic<uint32_t> late_{0};
	bool begun_ = false; ///< The player's: it has taken a whole period since the start
	static_assert(std::atomic<uint64_t>::is_always_lock_free);
};

/// The process's one, as it has one Codec ring.
inline TrackRing& trackRing() {
	static constinit TrackRing the;
	return the;
}

} // namespace host_audio
