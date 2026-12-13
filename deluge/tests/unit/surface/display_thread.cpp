#include "display_thread.h"

namespace surface {

DisplayThread::DisplayThread(DisplayOut& display) : display_(display), thread_([this] { run(); }) {
}

DisplayThread::~DisplayThread() {
	{
		std::lock_guard lock(mutex_);
		stopping_ = true;
	}
	wake_.notify_one();
	thread_.join();
}

void DisplayThread::show(std::span<uint8_t const> frame, double now) {
	incoming_.assign(frame.begin(), frame.end());
	{
		std::lock_guard lock(mutex_);
		waiting_.swap(incoming_);
		if (frameWaiting_) {
			replaced_++;
		}
		frameWaiting_ = true;
		frameAt_ = now;
	}
	wake_.notify_one();
}

void DisplayThread::tick(double now) {
	{
		std::lock_guard lock(mutex_);
		tickWaiting_ = true;
		tickAt_ = now;
	}
	wake_.notify_one();
}

uint64_t DisplayThread::framesReplaced() const {
	std::lock_guard lock(mutex_);
	return replaced_;
}

void DisplayThread::run() {
	std::vector<uint8_t> frame;
	std::unique_lock lock(mutex_);
	while (true) {
		wake_.wait(lock, [this] { return stopping_ || frameWaiting_ || tickWaiting_; });
		if (stopping_) {
			return;
		}
		bool const showing = frameWaiting_;
		if (showing) {
			frame.swap(waiting_); // the slot gets the old frame's buffer, which the next show() swaps out again
			frameWaiting_ = false;
		}
		double const frameAt = frameAt_;
		bool const ticking = tickWaiting_;
		tickWaiting_ = false;
		double const tickAt = tickAt_;
		lock.unlock();
		if (showing) {
			display_.show(frame, frameAt);
		}
		if (ticking) {
			display_.tick(tickAt);
		}
		lock.lock();
	}
}

} // namespace surface
