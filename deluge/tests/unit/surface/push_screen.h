// The Push screen: pictures in (push_pictures.h), the Push 2's display kept showing the latest. It owns everything between
// the two: the frame's encoding and mask (push2_frame.h), the wire format and when to send again (push2_display.h), and a thread of
// its own that does the work, so whoever shows a picture (the surface runner's pump) never waits on USB.
#pragma once
#include "push2_display.h"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace surface {

class PushScreen {
public:
	/// A frame takes the Push 2 about 20 ms (49 a second, measured on the board): this is for a display that is slow, and
	/// keeps a stop within the 2 s that the run scripts' guard gives it (the sum is at Instance::stop()).
	static constexpr double kStopWaitSeconds = 0.15;
	/// Starts the screen's thread, which from now until stop() is the only one that uses sink. The thread takes the
	/// scheduling policy of the one that makes the screen, at nice 10: below the ones that play.
	/// repeatSeconds: as DisplayWriter's. stopWaitSeconds: how long after requestStop() the frame being sent may go on.
	explicit PushScreen(DisplaySink& sink, double repeatSeconds = DisplayWriter::kKeepAliveSeconds,
	                    double stopWaitSeconds = kStopWaitSeconds);
	/// As stop().
	~PushScreen();
	PushScreen(PushScreen const&) = delete;
	PushScreen& operator=(PushScreen const&) = delete;

	/// Shows a picture. Copies it and returns, never waiting for the display: a picture shown while the display is busy
	/// waits for it, replaced by a newer one. The display keeps the last picture until stop(), sent again as often as it
	/// needs.
	void show(Picture picture);

	/// Asks the thread to stop and returns, never waiting for the display: the frame it is sending, if any, still goes
	/// whole if the display takes it within stopWaitSeconds, else no more of it than the transfer under way then; and
	/// nothing after it (no repeat, no picture still waiting, none shown later).
	void requestStop();

	struct Counts {
		uint64_t sent;     ///< Frames sent whole, repeats included
		uint64_t failed;   ///< Frames whose sending failed part way
		uint64_t replaced; ///< Pictures replaced by a newer one before their sending began
		bool cutShort;     ///< Whether the stop left the last frame unfinished, the display being too slow (one of failed)
	};
	/// As requestStop(), then waits for the thread and says what it did. At most stopWaitSeconds from the first request, and
	/// one transfer (a second, push2_usb.cpp).
	Counts stop();

private:
	/// The display as the writer has it: once the stop's wait is over, it takes nothing more.
	class UntilTheStop : public DisplaySink {
	public:
		UntilTheStop(PushScreen& screen, DisplaySink& sink) : screen_(screen), sink_(sink) {}
		bool write(std::span<uint8_t const> transfer) override { return screen_.maySend() && sink_.write(transfer); }

	private:
		PushScreen& screen_;
		DisplaySink& sink_;
	};
	void run();
	bool maySend(); ///< Whether the frame being sent may go on; if not, the stop has cut it short

	UntilTheStop display_;
	DisplayWriter writer_; ///< The thread's, until it has stopped
	std::mutex mutex_;     ///< Guards the members below; never held while sending
	std::condition_variable wake_;
	bool waiting_ = false;           ///< Whether a picture waits to be sent
	std::vector<uint16_t> picture_;  ///< The one that does, its size kept
	bool stopping_ = false;
	std::chrono::duration<double> const stopWait_;
	std::chrono::steady_clock::time_point stopAskedAt_; ///< Once stopping_
	bool cutShort_ = false;
	uint64_t replaced_ = 0;
	std::thread thread_; ///< Last: started once the members above are made
};

} // namespace surface
