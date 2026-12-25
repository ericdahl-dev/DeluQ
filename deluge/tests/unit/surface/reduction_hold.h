// The most a compressor has taken off in the last while, for the number that has to be read (docs/ux/push-song-compressor.md
// section 5): the Push's Device page and the HDMI screen's small cell. Pure; the time is whoever's asks, in seconds.
#pragma once
#include <deque>

namespace surface {

class ReductionHold {
public:
	static constexpr double kSeconds = 1.5;
	/// What is taken off now, tenths of a dB; the most of it since kSeconds ago.
	int update(int tenths, double now) {
		// Only a reading more than all after it can still be the most: they fall from the front to the back
		while (!readings_.empty() && readings_.back().tenths <= tenths) {
			readings_.pop_back();
		}
		readings_.push_back({tenths, now});
		while (now - readings_.front().at > kSeconds) {
			readings_.pop_front();
		}
		return readings_.front().tenths;
	}
	void clear() { readings_.clear(); }
	/// As said: whole dB, halves up.
	static int decibels(int tenths) { return (tenths + 5) / 10; }

private:
	struct Reading {
		int tenths;
		double at;
	};
	std::deque<Reading> readings_;
};

} // namespace surface
