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

PushScreen::PushScreen(DisplaySink& sink, double repeatSeconds)
    : writer_(sink, repeatSeconds), waitingPicture_(size_t(kDisplayWidth) * kDisplayHeight),
      thread_([this] { run(); }) {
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
		std::ranges::copy(oledImage, waitingImage_.begin());
		if (waiting_ != Waiting::none) {
			replaced_++;
		}
		waiting_ = Waiting::image;
	}
	wake_.notify_one();
}

void PushScreen::show(Picture picture) {
	{
		std::lock_guard lock(mutex_);
		if (stopping_) {
			return;
		}
		std::ranges::copy(picture, waitingPicture_.begin());
		if (waiting_ != Waiting::none) {
			replaced_++;
		}
		waiting_ = Waiting::picture;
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
#ifdef __linux__
	setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10); // this thread's alone, on Linux
#endif
	std::array<uint8_t, 768> image;
	std::vector<uint16_t> picture(waitingPicture_.size());
	std::unique_lock lock(mutex_);
	while (true) {
		auto const woken = [this] { return stopping_ || waiting_ != Waiting::none; };
		if (auto const due = writer_.nextDue()) {
			wake_.wait_until(lock, atSeconds(*due), woken);
		}
		else {
			wake_.wait(lock, woken);
		}
		if (stopping_) {
			return;
		}
		Waiting const showing = std::exchange(waiting_, Waiting::none);
		if (showing == Waiting::image) {
			image = waitingImage_;
		}
		else if (showing == Waiting::picture) {
			picture.swap(waitingPicture_); // the slot gets the last one's buffer: no allocation
		}
		lock.unlock();
		if (showing == Waiting::image) {
			writer_.show(image, nowSeconds());
		}
		else if (showing == Waiting::picture) {
			writer_.show(Picture(picture.data(), picture.size()), nowSeconds());
		}
		else {
			writer_.tick(nowSeconds());
		}
		lock.lock();
	}
}

} // namespace surface
