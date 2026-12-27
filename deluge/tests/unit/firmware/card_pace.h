// Whether the sound card takes its frames at the rate it was opened at: told by the periods played in a time, by the host's
// clock. Two ways it doesn't, and neither shows as an underrun or a late period:
//
//   at another of an interface's rates: a mixer that keeps a clock of its own, set to 48 kHz. Told in a second, since
//   48 kHz is 88,000 ppm off and nothing else comes near; in two if the other rate is the slower, which a stall looks like;
//   off its own rate: the card itself is right, but some of its USB packets go out empty (docs/benchmarks/card-buffer.md:
//   39,757 frames a second with a buffer of 96). The song drags and the sound has holes in it.
//
// The second never comes from a card that is well. Off by kOffPpm is past any clock that may be on USB: a high-speed one
// is within 500 ppm, a full-speed one within 2500 (USB 2.0, 7.1.11). What isn't the clock's is small in kSlow's 10 s: the
// card's buffer and its USB transfers filling, 256 frames, is 580 ppm. And one stretch proves nothing: a card that stood
// still for a moment, or a board that did, is off in one. So it takes two on end, and one that is right ends it. A stretch
// with an underrun in it counts for neither, and the two begin again.
//
// Pure: the counts and the time are given to it, on one thread. The player does nothing for it.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace host_audio {

class CardPace {
public:
	static constexpr int64_t kQuickNs = 1'000'000'000; ///< The stretch another rate is told by
	static constexpr int64_t kSlowNs = 10 * kQuickNs;  ///< And one the card's own is
	static constexpr double kOffPpm = 3000;
	static constexpr int kStretches = 2; ///< On end

	/// A card just opened at this rate, that takes this many frames for each of the ring's periods: more than 32 if it is
	/// converted for (rate_converter.h).
	void start(unsigned rate, double periodFrames) {
		*this = {};
		rate_ = rate;
		periodFrames_ = periodFrames;
	}

	/// The card has taken this many periods and run dry this many times by now. As often as you like.
	void read(int64_t now, uint64_t periods, uint64_t underruns) {
		if (periods == 0) {
			return; // it hasn't begun: its first periods are taken at once
		}
		if (double const rate = over(quick_, kQuickNs, now, periods, underruns); rate > 0) {
			unsigned found = 0;
			for (unsigned const known : {44100u, 48000u, 88200u, 96000u}) {
				if (known != rate_ && rate > known * 0.98 && rate < known * 1.02) {
					found = known;
				}
			}
			// A faster one is told at once: nothing makes a card take more than it plays. A slower one only when the stretch
			// before said the same: a card at 48 kHz that stands still for 80 ms has taken 44,160 frames in that second.
			otherRate_ = found > rate_ || found == lastFound_ ? found : 0;
			lastFound_ = found;
		}
		else if (rate < 0) {
			lastFound_ = 0;
		}
		double const rate = over(slow_, kSlowNs, now, periods, underruns);
		if (rate < 0) {
			offInARow_ = 0; // and what was told before stays
		}
		else if (rate > 0) {
			double const ppm = (rate / rate_ - 1) * 1e6;
			if (std::abs(ppm) <= kOffPpm) {
				offInARow_ = 0;
				offPpm_ = 0;
			}
			else if (++offInARow_ >= kStretches || offPpm_ != 0) {
				offPpm_ = ppm;
			}
		}
	}

	/// The rate the card runs at, if it is one an interface has and not the one it was opened at; else 0.
	[[nodiscard]] unsigned otherRate() const { return otherRate_; }
	/// How far off its own rate the card is, in parts per million, if that is more than any clock is; else 0.
	[[nodiscard]] double offPpm() const { return otherRate_ != 0 ? 0 : offPpm_; }

private:
	struct Stretch {
		bool begun = false;
		int64_t since = 0;
		uint64_t periods = 0;
		uint64_t underruns = 0;
	};
	/// The rate over this stretch, if it is over, and the next begins: -1 with an underrun in it; 0 while it isn't over.
	double over(Stretch& stretch, int64_t length, int64_t now, uint64_t periods, uint64_t underruns) const {
		double rate = 0;
		if (stretch.begun) {
			if (now - stretch.since < length) {
				return 0;
			}
			rate = stretch.underruns != underruns
			           ? -1
			           : std::max(double(periods - stretch.periods) * periodFrames_ * 1e9 / double(now - stretch.since), 1e-9);
		}
		stretch = {.begun = true, .since = now, .periods = periods, .underruns = underruns};
		return rate;
	}

	unsigned rate_ = 44100;
	double periodFrames_ = 32;
	Stretch quick_;
	Stretch slow_;
	unsigned otherRate_ = 0;
	unsigned lastFound_ = 0; ///< What the last quick stretch looked like, or 0
	int offInARow_ = 0;
	double offPpm_ = 0;
};

} // namespace host_audio
