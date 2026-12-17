#include "push_screen.h"
#include <algorithm>
#include <chrono>

namespace surface {
namespace {
using Clock = std::chrono::steady_clock;
using Seconds = std::chrono::duration<double>;

double nowSeconds() {
	return Seconds(Clock::now().time_since_epoch()).count();
}
/// The first clock reading at or after this time in seconds.
Clock::time_point atSeconds(double seconds) {
	return Clock::time_point(std::chrono::ceil<Clock::duration>(Seconds(seconds)));
}
} // namespace

PushScreen::PushScreen(DisplaySink& sink, double repeatSeconds)
    : writer_(sink, repeatSeconds), thread_([this] { run(); }) {
}

PushScreen::~PushScreen() {
	stop();
}

void PushScreen::show(OledImage oledImage) {
	{
		std::lock_guard lock(mutex_);
		if (stopping_) {
			return;
		}
		std::ranges::copy(oledImage, waiting_.begin());
		if (imageWaiting_) {
			replaced_++;
		}
		imageWaiting_ = true;
	}
	wake_.notify_one();
}

void PushScreen::requestStop() {
	{
		std::lock_guard lock(mutex_);
		stopping_ = true;
	}
	wake_.notify_one();
}

PushScreen::Counts PushScreen::stop() {
	requestStop();
	if (thread_.joinable()) {
		thread_.join();
	}
	auto const [sent, failed] = writer_.counts();
	std::lock_guard lock(mutex_);
	return {sent, failed, replaced_};
}

void PushScreen::run() {
	std::array<uint8_t, 768> image;
	std::unique_lock lock(mutex_);
	while (true) {
		auto const woken = [this] { return stopping_ || imageWaiting_; };
		if (auto const due = writer_.nextDue()) {
			wake_.wait_until(lock, atSeconds(*due), woken);
		}
		else {
			wake_.wait(lock, woken);
		}
		if (stopping_) {
			return;
		}
		bool const showing = imageWaiting_;
		if (showing) {
			image = waiting_;
			imageWaiting_ = false;
		}
		lock.unlock();
		if (showing) {
			writer_.show(image, nowSeconds());
		}
		else {
			writer_.tick(nowSeconds());
		}
		lock.lock();
	}
}

} // namespace surface
