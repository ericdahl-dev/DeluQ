// How long the card took over each read of a sample cluster, for the status line (DELUQ_CARD_READS=1): how many there were,
// their mean, the longest, how they spread, and how many the engine stood waiting for. The card reader's thread adds the
// times and the firmware's thread the waits, neither of which ever waits here; one reader takes the figures, which then
// start again. Off, nothing is timed or counted.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace host_card {

class ReadTimes {
public:
	/// The spread: how many took up to each of these, and then how many took longer than the last.
	static constexpr std::array<uint32_t, 8> kUpToUs{100, 250, 500, 1000, 2000, 5000, 10000, 50000};

	struct Figures {
		uint32_t count = 0;
		uint32_t totalUs = 0; ///< One read at a time, so it takes 71 minutes of reading to overflow
		uint32_t longestUs = 0;
		uint32_t waitedFor = 0; ///< Reads whose end the engine stood waiting for (CardReader::checkTimeout())
		std::array<uint32_t, kUpToUs.size() + 1> spread{};
	};

	/// Any thread. What was counted before is forgotten.
	void setOn(bool on) {
		on_.store(on, std::memory_order_relaxed);
		takeAll();
	}
	[[nodiscard]] bool on() const { return on_.load(std::memory_order_relaxed); }

	/// The card reader's thread: a read took this long.
	void took(uint32_t us) {
		count_.fetch_add(1, std::memory_order_relaxed);
		totalUs_.fetch_add(us, std::memory_order_relaxed);
		// Only this thread raises it. A take() between the load and the store can carry it into the next figures.
		longestUs_.store(std::max(longestUs_.load(std::memory_order_relaxed), us), std::memory_order_relaxed);
		size_t const place = std::lower_bound(kUpToUs.begin(), kUpToUs.end(), us) - kUpToUs.begin();
		spread_[place].fetch_add(1, std::memory_order_relaxed);
	}
	/// The firmware's thread: it waits for the read under way.
	void waitedFor() { waitedFor_.fetch_add(1, std::memory_order_relaxed); }

	/// One reader, any thread: the figures since the last time, or none if the reads aren't timed. A read that ends meanwhile
	/// can be in one figure and not yet in another.
	std::optional<Figures> take() { return on() ? std::optional(takeAll()) : std::nullopt; }

private:
	Figures takeAll() {
		Figures figures{.count = count_.exchange(0, std::memory_order_relaxed),
		                .totalUs = totalUs_.exchange(0, std::memory_order_relaxed),
		                .longestUs = longestUs_.exchange(0, std::memory_order_relaxed),
		                .waitedFor = waitedFor_.exchange(0, std::memory_order_relaxed)};
		for (size_t i = 0; i < spread_.size(); i++) {
			figures.spread[i] = spread_[i].exchange(0, std::memory_order_relaxed);
		}
		return figures;
	}

	std::atomic<bool> on_{false};
	std::atomic<uint32_t> count_{0}, totalUs_{0}, longestUs_{0}, waitedFor_{0};
	std::array<std::atomic<uint32_t>, kUpToUs.size() + 1> spread_{};
};

} // namespace host_card
