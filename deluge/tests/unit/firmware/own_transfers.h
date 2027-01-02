// The firmware's own reads and writes of the card on a thread of their own (host_card.cpp): the firmware's thread asks for one,
// and runs the audio routine until it has ended, as it does on the Deluge while the SDHI's DMA moves the data.
//
// No lock: the thread, put off its core while it held one, would keep the firmware's thread waiting with no limit, and a voice
// is cut. One atomic state says whose the rest is: the firmware's thread's, but for asked, when it is the thread's.
#pragma once
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <sys/types.h>
#include <thread>

namespace host_card {
/// One read or write of the firmware's own, in its own buffer, or a flush of what it wrote.
struct Transfer {
	enum class Kind { read, write, flush } kind;
	off_t at;
	unsigned char* bytes;
	size_t size;
};

/// One transfer at a time: start(), ended() until it says so, then ok(). Each is for the firmware's thread only.
class OwnTransfers {
public:
	/// How long ended() waits at most: as long as the firmware's thread sleeps when it idles (host_main.cpp), so the
	/// codec's ring stays full.
	static constexpr std::chrono::microseconds kBetweenAudio{180};

	/// `run` does a transfer and says whether it was fine; `onStart` runs first. Both on the thread, which starts here.
	OwnTransfers(std::function<bool(Transfer const&)> run, std::function<void()> onStart);
	/// Waits for a transfer under way, then ends the thread.
	~OwnTransfers();
	OwnTransfers(OwnTransfers const&) = delete;
	OwnTransfers& operator=(OwnTransfers const&) = delete;

	void start(Transfer const& transfer);
	/// Waits for the transfer to end, for kBetweenAudio at most (or less: a signal ends the wait). Whether it has.
	bool ended();
	/// Once it has ended: whether it was fine.
	bool ok();

	/// Where the thread is with a transfer.
	enum class Step {
		taken, ///< It has it, and hasn't begun
		done,  ///< It has done it, and hasn't said so
		told,  ///< It has said so, and hasn't yet woken the firmware's thread
	};
	/// For tests, between two transfers: called on the thread at each step, which goes on when it returns. Null: none.
	void setWatch(std::function<void(Step)> watch);
	bool watched();

private:
	enum State : uint32_t { kIdle, kAsked, kEnded, kStopping };
	void work();
	/// Sleeps until the state is another than this one, for `limit` at most if there is one. May return sooner.
	void sleepWhile(State state, std::chrono::nanoseconds const* limit = nullptr);
	void wake();
	std::function<bool(Transfer const&)> const run_;
	std::function<void()> const onStart_;
	std::atomic<uint32_t> state_{kIdle}; ///< A State; the kernel's futex sleeps on it
	Transfer transfer_{};
	bool ok_ = false;
	std::function<void(Step)> watch_;
	std::thread thread_;
};
} // namespace host_card
