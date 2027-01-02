// The card reader: the host's stand-in for the SDHI's interrupt-driven reads of sample clusters (RZA1/sdhi's
// sd_async.h, which the headless profile's sd_async_* functions forward to, host_card.cpp).
//
// On the Deluge the firmware hands over by kicking the SDHI; from then on the SD interrupt asks the firmware for the
// next read (SdAsyncNextFn), DMA moves the data, and the interrupt tells the firmware it's done (SdAsyncDoneFn) and
// asks for the next one. The callbacks never run alongside the firmware's own code.
//
// Here the card reader's own thread does the one thing that waits, reading the sectors into the buffer the firmware
// handed over, and nothing else: it never touches the loading queue, a cluster or the allocator. Everything else runs
// on the firmware's thread, inside the calls it makes (kick(), busy(), checkTimeout()), which deliver a finished read
// (done) and hand out the next (next), as the interrupt would: so the callbacks never run alongside the firmware's
// code, and the firmware's thread never waits on the card for them. One read at a time, as on the Deluge.
//
// Nor do the calls here wait for the thread: there is no lock between the two, which it could be put off its core with.
#pragma once
#include "sleeping_state.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

extern "C" {
#include "RZA1/sdhi/inc/sd_async.h"
}

namespace host_card {

/// Reads `count` sectors of the card from `sector` into `buff`: 0 (SD_OK) or an SD_ERR_* code. Called on the card
/// reader's thread.
using ReadSectors = std::function<int(unsigned char* buff, unsigned long sector, long count)>;

class CardReader {
public:
	/// `onStart`, if given, runs first on the reader's thread, which starts at init(), as the firmware starts:
	/// not at the first read, which may come as a song plays.
	explicit CardReader(ReadSectors read, std::function<void()> onStart = {});
	/// Waits for a read in progress, then ends the thread; a read handed over but not started isn't read.
	~CardReader();
	CardReader(CardReader const&) = delete;
	CardReader& operator=(CardReader const&) = delete;

	// As sd_async.h's functions of the same names; each is for the firmware's thread only.
	void init(SdAsyncNextFn next, SdAsyncDoneFn done);
	void kick();
	bool busy();
	void pause();
	void resume();
	/// True if the firmware turns out to be waiting for the read under way: it looked before, and has asked the reader for
	/// nothing since but looks again, as its two loops that wait for a cluster do (audio_file_manager.cpp); its "load clusters" task kicks after
	/// each look. Said once a read. What it waits for with busy() (host_card.cpp's transfer()) isn't meant: the audio routine
	/// runs then.
	bool checkTimeout();
	void recover();

	/// For tests, from any thread: called on the reader's thread each time it has found nothing to read and is about to
	/// sleep; it sleeps when this returns. Null: none.
	void setAsItGoesToSleep(void (*call)()) { asItGoesToSleep_ = call; }

private:
	enum class State { kIdle, kReading, kFailed };

	/// Delivers a finished read, and starts the next one if it was fine.
	void poll();
	void startNext();
	void run();

	ReadSectors read_;
	std::function<void()> onStart_;
	SdAsyncNextFn next_ = nullptr;
	SdAsyncDoneFn done_ = nullptr;
	int pauseCount_ = 0;
	State state_ = State::kIdle; ///< The firmware thread's own
	// The firmware thread's own too, for checkTimeout(): its last call was one and left the same read under way; and whether that
	// read has been said to be waited for.
	bool lookedBefore_ = false;
	bool saidWaitedFor_ = false;

	// Between the firmware's thread and the reader's: who has the read and its result.
	enum class HandOver : uint32_t {
		kNone,     ///< The firmware's: nothing to read
		kAsked,    ///< The reader's: current_ is to be read
		kDone,     ///< The firmware's: the read is in its buffer, or has failed, as result_ says
		kStopping, ///< The reader's thread is to end
	};
	SleepingState<HandOver> handOver_{HandOver::kNone};
	SdAsyncRead current_{}; ///< The read in progress
	int result_ = 0;
	std::atomic<void (*)()> asItGoesToSleep_{nullptr};
	std::thread thread_;
};

} // namespace host_card
