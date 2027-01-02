// The firmware's own reads and writes of the card on a thread of their own (own_transfers.h).
#include "own_transfers.h"
#include <linux/futex.h>
#include <linux/time_types.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <utility>

namespace host_card {
static_assert(std::atomic<uint32_t>::is_always_lock_free && sizeof(std::atomic<uint32_t>) == sizeof(uint32_t));

OwnTransfers::OwnTransfers(std::function<bool(Transfer const&)> run, std::function<void()> onStart)
    : run_(std::move(run)), onStart_(std::move(onStart)), thread_([this] { work(); }) {
}

OwnTransfers::~OwnTransfers() {
	state_.store(kStopping, std::memory_order_release);
	wake();
	thread_.join();
}

// The futex itself. std::counting_semaphore's try_acquire_for() isn't woken on armhf with this libstdc++ (14): it hands the
// kernel a time of 64 bits where it reads 32, which is over at once, and then polls with sleeps. And ThreadSanitizer doesn't
// know sem_clockwait(). The kernel looks at the state again before it puts the thread to sleep, so no wake-up is lost.
void OwnTransfers::sleepWhile(State state, std::chrono::nanoseconds const* limit) {
	__kernel_old_timespec time{}; // what SYS_futex reads, on 32 bits and on 64; a length, by the monotonic clock
	if (limit != nullptr) {
		time.tv_sec = static_cast<decltype(time.tv_sec)>(limit->count() / 1'000'000'000);
		time.tv_nsec = static_cast<decltype(time.tv_nsec)>(limit->count() % 1'000'000'000);
	}
	syscall(SYS_futex, &state_, FUTEX_WAIT_PRIVATE, static_cast<uint32_t>(state), limit != nullptr ? &time : nullptr, nullptr, 0);
}

void OwnTransfers::wake() {
	syscall(SYS_futex, &state_, FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0);
}

void OwnTransfers::start(Transfer const& transfer) {
	transfer_ = transfer;
	state_.store(kAsked, std::memory_order_release);
	wake();
}

bool OwnTransfers::ended() {
	if (state_.load(std::memory_order_acquire) == kEnded) {
		return true;
	}
	constexpr std::chrono::nanoseconds limit = kBetweenAudio;
	sleepWhile(kAsked, &limit);
	return state_.load(std::memory_order_acquire) == kEnded;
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
		uint32_t const state = state_.load(std::memory_order_acquire);
		if (state == kStopping) {
			return;
		}
		if (state != kAsked) {
			sleepWhile(static_cast<State>(state));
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
		uint32_t asked = kAsked; // or stopping, which stays
		state_.compare_exchange_strong(asked, kEnded, std::memory_order_release, std::memory_order_relaxed);
		if (watch) {
			watch(Step::told);
		}
		wake();
	}
}

} // namespace host_card
