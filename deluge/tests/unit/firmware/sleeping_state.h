// A state two threads hand over what they share by, with no lock: each touches the rest only in the states that make it its
// own (own_transfers.h, card_reader.h). A thread can sleep until the state changes.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <linux/futex.h>
#include <linux/time_types.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace host_card {
// The futex itself. std::counting_semaphore's try_acquire_for() isn't woken on armhf with this libstdc++ (14): it hands the
// kernel a time of 64 bits where it reads 32, which is over at once, and then polls with sleeps. And ThreadSanitizer doesn't
// know sem_clockwait().
template <typename State>
class SleepingState {
	static_assert(sizeof(State) == sizeof(uint32_t) && std::atomic<State>::is_always_lock_free
	              && sizeof(std::atomic<State>) == sizeof(uint32_t));

public:
	explicit SleepingState(State state) : state_(state) {}
	/// What the other thread wrote before it set this state is there to read.
	[[nodiscard]] State get() const { return state_.load(std::memory_order_acquire); }
	void set(State state) { state_.store(state, std::memory_order_release); }
	/// Only if it is still `from`.
	void change(State from, State to) {
		state_.compare_exchange_strong(from, to, std::memory_order_release, std::memory_order_relaxed);
	}
	/// Sleeps while it is `state`, for `limit` at most if there is one. May return sooner. The kernel looks at the state again
	/// before it puts the thread to sleep, so no wake() is lost.
	void sleepWhile(State state, std::chrono::nanoseconds const* limit = nullptr) {
		__kernel_old_timespec time{}; // what SYS_futex reads, on 32 bits and on 64; a length, by the monotonic clock
		if (limit != nullptr) {
			time.tv_sec = static_cast<decltype(time.tv_sec)>(limit->count() / 1'000'000'000);
			time.tv_nsec = static_cast<decltype(time.tv_nsec)>(limit->count() % 1'000'000'000);
		}
		syscall(SYS_futex, &state_, FUTEX_WAIT_PRIVATE, static_cast<uint32_t>(state), limit != nullptr ? &time : nullptr, nullptr, 0);
	}
	/// The other thread, if it sleeps. Waits for nothing.
	void wake() { syscall(SYS_futex, &state_, FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0); }

private:
	std::atomic<State> state_;
};
} // namespace host_card
