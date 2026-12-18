// The sound card's levels as another thread reads them while the codec's player thread (host_audio_alsa.cpp) plays: the
// underruns so far and the loudest sample since the last read. The player only adds to them, once a period, with
// relaxed atomics that never wait; a reader (the HDMI mirror's publisher, on the surface runner's thread) takes them.
#pragma once
#include <atomic>
#include <cstdint>

namespace host_audio {

struct Levels {
	uint64_t underruns; ///< Since the meter was reset
	int32_t peak;       ///< The loudest sample since the last take(), as a magnitude (full scale 2^31 - 1)
};

class LevelMeter {
public:
	/// From the player, once a period: that period's loudest sample, as a magnitude.
	void period(int32_t peak) {
		// Only the player raises it. A take() between the load and the store can drop this period's peak from the next
		// window, which a meter can bear; a compare-exchange loop here could spin on the real-time thread.
		if (peak > peak_.load(std::memory_order_relaxed)) {
			peak_.store(peak, std::memory_order_relaxed);
		}
	}
	/// From the player: the card ran dry.
	void underran() { underruns_.fetch_add(1, std::memory_order_relaxed); }
	/// From any thread: the levels, the peak then starting again from silence.
	Levels take() {
		return {.underruns = underruns_.load(std::memory_order_relaxed),
		        .peak = peak_.exchange(0, std::memory_order_relaxed)};
	}
	/// From any thread: the underruns since the meter was reset, the peak left as it is (a second reader's: the
	/// engine's status line, Dex drxaap06).
	uint64_t underruns() const { return underruns_.load(std::memory_order_relaxed); }
	/// Before playing starts.
	void reset() {
		underruns_.store(0, std::memory_order_relaxed);
		peak_.store(0, std::memory_order_relaxed);
	}

private:
	std::atomic<uint32_t> underruns_{0};
	std::atomic<int32_t> peak_{0};
};

} // namespace host_audio
