#include "push_screen.h"
#include <algorithm>
#include <chrono>
#include <utility>
#ifdef __linux__
#include <sys/resource.h>
#include <unistd.h>
#endif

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

PushScreen::PushScreen(DisplaySink& sink, double repeatSeconds, double stopWaitSeconds)
    : display_(*this, sink), writer_(display_, repeatSeconds), picture_(kPicturePixels), stopWait_(stopWaitSeconds),
      thread_([this] { run(); }) {
}

PushScreen::~PushScreen() {
	stop();
}

void PushScreen::show(Picture picture) {
	{
		std::lock_guard lock(mutex_);
		if (stopping_) {
			return;
		}
		std::ranges::copy(picture, picture_.begin());
		replaced_ += waiting_ ? 1 : 0;
		waiting_ = true;
	}
	wake_.notify_one();
}

void PushScreen::requestStop() {
	{
		std::lock_guard lock(mutex_);
		if (!stopping_) {
			stopping_ = true;
			stopAskedAt_ = Clock::now();
		}
	}
	wake_.notify_one();
}

bool PushScreen::maySend() {
	std::lock_guard lock(mutex_);
	if (stopping_ && Clock::now() - stopAskedAt_ >= stopWait_) {
		cutShort_ = true;
		return false;
	}
	return true;
}

PushScreen::Counts PushScreen::stop() {
	requestStop();
	if (thread_.joinable()) {
		thread_.join();
	}
	auto const [sent, failed] = writer_.counts();
	std::lock_guard lock(mutex_);
	return {sent, failed, replaced_, cutShort_};
}

void PushScreen::run() {
#ifdef __linux__
	setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10); // this thread's alone, on Linux
#endif
	std::vector<uint16_t> picture(kPicturePixels);
	std::unique_lock lock(mutex_);
	while (true) {
		auto const woken = [this] { return stopping_ || waiting_; };
		if (auto const due = writer_.nextDue()) {
			wake_.wait_until(lock, atSeconds(*due), woken);
		}
		else {
			wake_.wait(lock, woken);
		}
		if (stopping_) {
			return;
		}
		bool const showing = std::exchange(waiting_, false);
		if (showing) {
			picture.swap(picture_); // the slot gets the last one's buffer: no allocation
		}
		lock.unlock();
		if (showing) {
			writer_.show(Picture(picture.data(), kPicturePixels), nowSeconds());
		}
		else {
			writer_.tick(nowSeconds());
		}
		lock.lock();
	}
}

} // namespace surface
