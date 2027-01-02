// The firmware's own reads and writes of the card on a thread of their own (own_transfers.h).
#include "own_transfers.h"
#include <utility>

namespace host_card {

OwnTransfers::OwnTransfers(std::function<bool(Transfer const&)> run, std::function<void()> onStart)
    : run_(std::move(run)), onStart_(std::move(onStart)), thread_([this] { work(); }) {
}

OwnTransfers::~OwnTransfers() {
	{
		std::lock_guard const lock(mutex_);
		state_ = State::stopping;
	}
	changed_.notify_all();
	thread_.join();
}

void OwnTransfers::start(Transfer const& transfer) {
	{
		std::lock_guard const lock(mutex_);
		transfer_ = transfer;
		state_ = State::asked;
	}
	changed_.notify_all();
}

bool OwnTransfers::ended() {
	std::unique_lock lock(mutex_);
	return changed_.wait_for(lock, kBetweenAudio, [this] { return state_ == State::ended; });
}

bool OwnTransfers::ok() {
	std::lock_guard const lock(mutex_);
	return ok_;
}

void OwnTransfers::setWatch(std::function<void(Step)> watch) {
	std::lock_guard const lock(mutex_);
	watch_ = std::move(watch);
}

bool OwnTransfers::watched() {
	std::lock_guard const lock(mutex_);
	return watch_ != nullptr;
}

void OwnTransfers::work() {
	if (onStart_) {
		onStart_();
	}
	std::unique_lock lock(mutex_);
	while (true) {
		changed_.wait(lock, [this] { return state_ == State::asked || state_ == State::stopping; });
		if (state_ == State::stopping) {
			return;
		}
		state_ = State::idle;
		Transfer const transfer = transfer_;
		auto const watch = watch_;
		lock.unlock();
		if (watch) {
			watch(Step::taken);
		}
		bool const ok = run_(transfer);
		lock.lock();
		ok_ = ok;
		if (watch) {
			watch(Step::done);
		}
		if (state_ != State::stopping) {
			state_ = State::ended;
		}
		if (watch) {
			watch(Step::told);
		}
		changed_.notify_all();
	}
}

} // namespace host_card
