// The null card: no sound card, at a sound card's pace. It takes a period from the Codec ring (codec_ring.h) when the
// period's time comes, as the EVO 4 does when it has played one and has room for the next, and plays nothing. So a
// machine with no sound card runs the engine as with one: a PC, and the voice benchmark (../bench) on the board too.
#pragma once
#include "codec_ring.h"
#include <atomic>
#include <cstdint>
#include <ctime>

namespace host_audio {

class NullCard : public Card {
public:
	/// cpu: pins the player's thread, which keeps the card's time, to this CPU each time it starts; -1 doesn't.
	explicit NullCard(int cpu = -1) : cpu_(cpu) {}

	/// Waits until the period's time, counted from the player's start so the pace never drifts, then takes it.
	long take(Period& period) override;
	/// The next start counts from its own time.
	void close() override { frames_ = 0; }

	/// From any thread: whether the player's thread is pinned, once it has taken a period.
	[[nodiscard]] bool pinned() const { return pinned_.load(std::memory_order_relaxed); }
	/// From any thread: the times the player came for a period after its time had come, since this was made. The card's
	/// own lateness (the machine's), not the engine's: the engine had less than real time to render in just then.
	[[nodiscard]] uint64_t lateWakeUps() const { return lateWakeUps_.load(std::memory_order_relaxed); }

private:
	int const cpu_;
	timespec start_{};    ///< The player's from here on, but for the atomics
	uint64_t frames_ = 0; ///< Taken since start_
	std::atomic<bool> pinned_{false};
	std::atomic<uint64_t> lateWakeUps_{0};
};

} // namespace host_audio
