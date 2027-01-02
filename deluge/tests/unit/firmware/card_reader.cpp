// The card reader (card_reader.h).
#include "card_reader.h"

namespace host_card {

CardReader::CardReader(ReadSectors read, std::function<void()> onStart)
    : read_(std::move(read)), onStart_(std::move(onStart)) {
}

CardReader::~CardReader() {
	handOver_.set(HandOver::kStopping);
	handOver_.wake();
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
	lookedBefore_ = false;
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

bool CardReader::checkTimeout() {
	// The read under way, unless poll() finds it done: the one it then starts hasn't been looked for yet.
	bool const sameRead = state_ == State::kReading && handOver_.get() != HandOver::kDone;
	if (!sameRead) {
		lookedBefore_ = false;
		poll();
		return false;
	}
	bool const waitedFor = lookedBefore_ && !saidWaitedFor_;
	lookedBefore_ = true;
	saidWaitedFor_ = saidWaitedFor_ || waitedFor;
	return waitedFor;
}

void CardReader::recover() {
	if (state_ == State::kFailed) {
		state_ = State::kIdle;
	}
}

void CardReader::poll() {
	if (state_ != State::kReading || handOver_.get() != HandOver::kDone) {
		return;
	}
	handOver_.set(HandOver::kNone);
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
	saidWaitedFor_ = false;
	handOver_.set(HandOver::kAsked);
	handOver_.wake();
}

void CardReader::run() {
	if (onStart_) {
		onStart_();
	}
	while (true) {
		HandOver const now = handOver_.get();
		if (now == HandOver::kStopping) {
			return; // A read handed over but not started stays unread: the firmware is going
		}
		if (now != HandOver::kAsked) {
			if (auto* const call = asItGoesToSleep_.load(); call != nullptr) {
				call();
			}
			handOver_.sleepWhile(now);
			continue;
		}
		result_ = read_(current_.buff, current_.sector, current_.count);
		handOver_.change(HandOver::kAsked, HandOver::kDone); // but not if it is stopping
	}
}

} // namespace host_card
