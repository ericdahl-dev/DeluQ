// The card reader (card_reader.h).
#include "card_reader.h"

namespace host_card {

CardReader::CardReader(ReadSectors read, std::function<void()> onStart)
    : read_(std::move(read)), onStart_(std::move(onStart)) {
}

CardReader::~CardReader() {
	{
		std::lock_guard lock(mutex_);
		stopping_ = true;
	}
	wake_.notify_one();
	if (thread_.joinable()) {
		thread_.join();
	}
}

void CardReader::init(SdAsyncNextFn next, SdAsyncDoneFn done) {
	next_ = next;
	done_ = done;
	if (!thread_.joinable()) {
		thread_ = std::thread(&CardReader::run, this);
	}
}

void CardReader::kick() {
	poll();
	if (state_ == State::kIdle) {
		startNext();
	}
}

bool CardReader::busy() {
	poll();
	return state_ == State::kReading;
}

void CardReader::pause() {
	pauseCount_++;
}

void CardReader::resume() {
	if (pauseCount_ > 0) {
		pauseCount_--;
	}
}

void CardReader::checkTimeout() {
	poll();
}

void CardReader::recover() {
	if (state_ == State::kFailed) {
		state_ = State::kIdle;
	}
}

void CardReader::poll() {
	if (state_ != State::kReading || !finished_.load(std::memory_order_acquire)) {
		return;
	}
	finished_.store(false, std::memory_order_relaxed);
	if (result_ != 0) {
		state_ = State::kFailed;
		done_(current_.user, result_);
		return;
	}
	// As the interrupt does: done while still reading, then straight on to the next.
	done_(current_.user, 0);
	startNext();
}

void CardReader::startNext() {
	if (next_ == nullptr || pauseCount_ != 0 || !next_(&current_)) {
		state_ = State::kIdle;
		return;
	}
	state_ = State::kReading;
	{
		std::lock_guard lock(mutex_);
		request_ = current_;
		requested_ = true;
	}
	wake_.notify_one();
}

void CardReader::run() {
	if (onStart_) {
		onStart_();
	}
	while (true) {
		SdAsyncRead read{};
		{
			std::unique_lock lock(mutex_);
			if (auto* const call = asItGoesToSleep_.load(); call != nullptr && !requested_ && !stopping_) {
				call();
			}
			wake_.wait(lock, [this] { return requested_ || stopping_; });
			if (stopping_) {
				return; // A read handed over but not started stays unread: the firmware is going
			}
			requested_ = false;
			read = request_;
		}
		result_ = read_(read.buff, read.sector, read.count);
		finished_.store(true, std::memory_order_release);
	}
}

} // namespace host_card
