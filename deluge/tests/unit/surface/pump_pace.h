// When the surface runner does what: its whole pump (LEDs, the screens, what the firmware sent) every 5 ms, however much
// the Push 2 sends, and between two pumps the Push 2's bytes, played as they arrive, though never two reads closer than
// kReadsApart, so that held pads' stream of pressure can't keep the thread awake. No clock and no thread of its own: the
// runner asks what is next, and the tests ask in simulated time.
#pragma once
#include <algorithm>
#include <chrono>

namespace surface {

class PumpPace {
public:
	using Time = std::chrono::nanoseconds; ///< Since any one moment
	static constexpr Time kPumpEvery = std::chrono::milliseconds(5);
	/// A chord's pads that arrive together are read together; one that comes just after another waits this long at most.
	static constexpr Time kReadsApart = std::chrono::milliseconds(1);

	enum class Do {
		pump,  ///< The whole pump, now, then pumped()
		wait,  ///< Wait for bytes, at most this long; if they come, play them, then read()
		sleep, ///< Sleep this long, whatever comes
	};
	struct Next {
		Do what;
		Time atMost;
	};
	[[nodiscard]] Next next(Time now) const {
		if (now >= pumpAt_) {
			return {Do::pump, Time(0)};
		}
		if (now < readAt_) {
			return {Do::sleep, std::min(readAt_, pumpAt_) - now};
		}
		return {Do::wait, pumpAt_ - now};
	}
	/// The pump has ended, now: the next is kPumpEvery from here, so a slow one never leaves the thread with no rest.
	void pumped(Time now) { pumpAt_ = now + kPumpEvery; }
	/// Bytes that came between two pumps have been played, now.
	void read(Time now) { readAt_ = now + kReadsApart; }

private:
	Time pumpAt_{0};
	Time readAt_{0};
};

} // namespace surface
