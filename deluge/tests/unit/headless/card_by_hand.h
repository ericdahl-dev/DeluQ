// A sound card a test takes the periods of itself, for the engine's main loop in simulated time (simulated_time.h).
#pragma once
#include "CppUTest/TestHarness.h"
#include "host_audio.h"
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <span>
#include <vector>

/// A sound card for simulated time: the codec's player hands it a period, and it takes that only when takePeriod() says
/// so. takePeriod() returns once the player has the next period ready, so the engine finds the ring as the period left
/// it, however late the machine runs the player.
class CardByHand : public host_audio::Output {
public:
	CardByHand() { CHECK(host_audio::startOn(*this)); }
	~CardByHand() override {
		{
			std::lock_guard const lock(mutex_);
			gone_ = true;
		}
		changed_.notify_all();
		host_audio::stop();
	}
	long write(int32_t const* frames, unsigned long count) override {
		std::unique_lock lock(mutex_);
		frames_ = {frames, count * 4};
		offered_ = true;
		changed_.notify_all();
		changed_.wait(lock, [this] { return wanted_ || gone_; });
		if (!wanted_) {
			return -ENODEV; // the player ends, and the ring stays as it is
		}
		wanted_ = false;
		offered_ = false;
		return (long)count;
	}
	/// The period taken is added to heard, if given: its frames, left then right.
	void takePeriod(std::vector<int32_t>* heard = nullptr) {
		std::unique_lock lock(mutex_);
		changed_.wait(lock, [this] { return offered_; });
		if (heard != nullptr) {
			for (size_t i = 0; i < frames_.size(); i += 4) { // the card's 4 channels: the engine's are the first 2
				heard->push_back(frames_[i]);
				heard->push_back(frames_[i + 1]);
			}
		}
		wanted_ = true;
		changed_.notify_all();
		changed_.wait(lock, [this] { return offered_ && !wanted_; });
	}

private:
	std::mutex mutex_;
	std::condition_variable changed_;
	std::span<int32_t const> frames_; ///< The period offered
	bool offered_ = false; ///< The player waits in write() with a period
	bool wanted_ = false;  ///< takePeriod()'s
	bool gone_ = false;
};
