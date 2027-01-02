// The firmware's own reads and writes of the card on a thread of their own (own_transfers.h).
#include "own_transfers.h"
#include <utility>

namespace host_card {

OwnTransfers::OwnTransfers(std::function<bool(Transfer const&)> run, std::function<void()> onStart)
    : run_(std::move(run)), onStart_(std::move(onStart)), thread_([this] { work(); }) {
}

OwnTransfers::~OwnTransfers() {
	state_.set(State::kStopping);
	state_.wake();
	thread_.join();
}

void OwnTransfers::start(Transfer const& transfer) {
	transfer_ = transfer;
	state_.set(State::kAsked);
	state_.wake();
}

bool OwnTransfers::ended() {
	if (state_.get() == State::kEnded) {
		return true;
	}
	constexpr std::chrono::nanoseconds limit = kBetweenAudio;
	state_.sleepWhile(State::kAsked, &limit);
	return state_.get() == State::kEnded;
}

bool OwnTransfers::ok() {
	return ok_;
}

void OwnTransfers::setWatch(std::function<void(Step)> watch) {
	watch_ = std::move(watch);
}

bool OwnTransfers::watched() {
	return watch_ != nullptr;
}

void OwnTransfers::work() {
	if (onStart_) {
		onStart_();
	}
	while (true) {
		State const state = state_.get();
		if (state == State::kStopping) {
			return;
		}
		if (state != State::kAsked) {
			state_.sleepWhile(state);
			continue;
		}
		auto const watch = watch_; // its own: once it has said that the transfer has ended, watch_ may change
		if (watch) {
			watch(Step::taken);
		}
		ok_ = run_(transfer_);
		if (watch) {
			watch(Step::done);
		}
		state_.change(State::kAsked, State::kEnded); // but not if it is stopping
		if (watch) {
			watch(Step::told);
		}
		state_.wake();
	}
}

} // namespace host_card
