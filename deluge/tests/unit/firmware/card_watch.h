// How near the sound card comes to running dry, for the status line (docs/benchmarks/card-buffer.md): how long the player
// waited between two periods the card took, and how much the card still had when the player came. The player adds to it
// once a period and never waits; one reader takes the figures, which then start again.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>

namespace host_audio {

class CardWatch {
public:
	static constexpr uint32_t kPeriodUs = 726; ///< 32 frames
	/// Waits counted: longer than two periods, and than three, which is all that waits in USB with a buffer of 96.
	static constexpr uint32_t kLongUs = 2 * kPeriodUs;
	static constexpr uint32_t kVeryLongUs = 3 * kPeriodUs;

	struct Figures {
		uint32_t longestUs = 0; ///< The longest time from one period taken to the next
		uint32_t overTwo = 0;   ///< How many were longer than kLongUs
		uint32_t overThree = 0; ///< And than kVeryLongUs
		static constexpr int32_t kUnknown = std::numeric_limits<int32_t>::max();
		int32_t leastHeld = kUnknown; ///< The fewest frames the card still had, in its buffer and on its way through USB
	};

	/// The player: this long since the card took the period before.
	void waited(uint32_t us) {
		// Only the player raises them. A take() between a load and its store can carry one figure into the next window.
		longestUs_.store(std::max(longestUs_.load(std::memory_order_relaxed), us), std::memory_order_relaxed);
		if (us > kLongUs) {
			overTwo_.fetch_add(1, std::memory_order_relaxed);
		}
		if (us > kVeryLongUs) {
			overThree_.fetch_add(1, std::memory_order_relaxed);
		}
	}
	/// The player: the card had this many frames left as it came with a period.
	void held(int32_t frames) {
		leastHeld_.store(std::min(leastHeld_.load(std::memory_order_relaxed), frames), std::memory_order_relaxed);
	}
	/// One reader, any thread.
	Figures take() {
		return {.longestUs = longestUs_.exchange(0, std::memory_order_relaxed),
		        .overTwo = overTwo_.exchange(0, std::memory_order_relaxed),
		        .overThree = overThree_.exchange(0, std::memory_order_relaxed),
		        .leastHeld = leastHeld_.exchange(Figures::kUnknown, std::memory_order_relaxed)};
	}

private:
	std::atomic<uint32_t> longestUs_{0}, overTwo_{0}, overThree_{0};
	std::atomic<int32_t> leastHeld_{Figures::kUnknown};
};

} // namespace host_audio
