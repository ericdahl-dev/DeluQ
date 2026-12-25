// A sound card a test takes the periods of itself, for the engine's main loop in simulated time (simulated_time.h).
#pragma once
#include "CppUTest/TestHarness.h"
#include "codec_ring.h"
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

/// A sound card for simulated time: the codec's player hands it a period, and it takes that only when takePeriod() says
/// so. takePeriod() returns once the player has the next period ready, so the engine finds the ring as the period left
/// it, however late the machine runs the player.
class CardByHand : public host_audio::Card {
public:
	/// offered: called with each period once, as it is offered, on the player's thread; takePeriod() returns after it.
	explicit CardByHand(std::function<void(host_audio::Period&)> offered = {}) : onOffer_(std::move(offered)) {
		CHECK(host_audio::startOn(*this));
	}
	~CardByHand() override {
		{
			std::lock_guard const lock(mutex_);
			gone_ = true;
		}
		changed_.notify_all();
		host_audio::stop();
	}
	long take(host_audio::Period& period) override {
		// Copied as it is offered, not as it is taken: takePeriod() returns with the next one ready.
		int32_t const* const frames = period.frames();
		if (onOffer_) {
			onOffer_(period);
		}
		std::unique_lock lock(mutex_);
		frames_ = {frames, kPeriodSamples};
		offered_ = true;
		changed_.notify_all();
		changed_.wait(lock, [this] { return wanted_ || gone_; });
		if (!wanted_) {
			return -ENODEV; // the player ends, and the ring stays as it is
		}
		wanted_ = false;
		offered_ = false;
		return host_audio::Period::kFrames;
	}
	/// The period taken is added to heard, if given: its frames, left then right.
	void takePeriod(std::vector<int32_t>* heard = nullptr) {
		std::unique_lock lock(mutex_);
		changed_.wait(lock, [this] { return offered_; });
		if (heard != nullptr) {
			for (size_t i = 0; i < frames_.size(); i += host_audio::Period::kChannels) { // the engine's: the first 2
				heard->push_back(frames_[i]);
				heard->push_back(frames_[i + 1]);
			}
		}
		wanted_ = true;
		changed_.notify_all();
		changed_.wait(lock, [this] { return offered_ && !wanted_; });
	}

private:
	static constexpr size_t kPeriodSamples = host_audio::Period::kFrames * host_audio::Period::kChannels;
	std::function<void(host_audio::Period&)> const onOffer_;
	std::mutex mutex_;
	std::condition_variable changed_;
	std::span<int32_t const> frames_; ///< The period offered
	bool offered_ = false; ///< The player waits in take() with a period
	bool wanted_ = false;  ///< takePeriod()'s
	bool gone_ = false;
};
