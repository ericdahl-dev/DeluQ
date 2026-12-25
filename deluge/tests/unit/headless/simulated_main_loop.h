// The engine's whole main loop in simulated time (simulated_time.h), for tests of what its card tasks do as a song plays.
#pragma once
#include "card_by_hand.h"
#include "sampled_song.h"
#include "simulated_time.h"
#include <vector>

namespace sampled_song {
/// The main loop, playing to a card the test takes the periods of; every read asked for is done by the next period.
class MainLoop {
public:
	void run(double seconds) { time_.run(seconds); }
	/// What the card is played for this long.
	Heard hear(double seconds) {
		frames_.clear();
		run(seconds);
		Heard heard;
		for (size_t i = 0; i + 1 < frames_.size(); i += 2) {
			heard.left.push_back(frames_[i] / 2147483648.0);
			heard.right.push_back(frames_[i + 1] / 2147483648.0);
		}
		return heard;
	}

private:
	CardByHand card_;
	std::vector<int32_t> frames_;
	SimulatedTime time_{[this] {
		offline_render::readWhatWasAskedFor();
		card_.takePeriod(&frames_);
	}};
};
} // namespace sampled_song
