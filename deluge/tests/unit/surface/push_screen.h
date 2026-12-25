// The Push screen: pictures in (push_pictures.h), the Push 2's display kept showing the latest. It owns everything between
// the two: the frame's encoding and mask (push2_frame.h), the wire format and when to send again (push2_display.h), and a thread of
// its own that does the work, so whoever shows a picture (the surface runner's pump) never waits on USB.
#pragma once
#include "push2_display.h"
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace surface {

class PushScreen {
public:
	/// Starts the screen's thread, which from now until stop() is the only one that uses sink. The thread takes the
	/// scheduling policy of the one that makes the screen, at nice 10: below the ones that play.
	/// repeatSeconds: as DisplayWriter's.
	explicit PushScreen(DisplaySink& sink, double repeatSeconds = DisplayWriter::kKeepAliveSeconds);
	/// As stop().
	~PushScreen();
	PushScreen(PushScreen const&) = delete;
	PushScreen& operator=(PushScreen const&) = delete;

	/// Shows a picture. Copies it and returns, never waiting for the display: a picture shown while the display is busy
	/// waits for it, replaced by a newer one. The display keeps the last picture until stop(), sent again as often as it
	/// needs.
	void show(Picture picture);

	/// Asks the thread to stop and returns, never waiting for the display: the frame it is sending, if any, still goes
	/// whole, and nothing after it (no repeat, no picture still waiting, none shown later).
	void requestStop();

	struct Counts {
		uint64_t sent;     ///< Frames sent whole, repeats included
		uint64_t failed;   ///< Frames whose sending failed part way
		uint64_t replaced; ///< Pictures replaced by a newer one before their sending began
	};
	/// As requestStop(), then waits for the thread (for the frame it is sending, if any) and says what it did.
	Counts stop();

private:
	void run();

	DisplayWriter writer_; ///< The thread's, until it has stopped
	std::mutex mutex_;     ///< Guards the members below; never held while sending
	std::condition_variable wake_;
	bool waiting_ = false;           ///< Whether a picture waits to be sent
	std::vector<uint16_t> picture_;  ///< The one that does, its size kept
	bool stopping_ = false;
	uint64_t replaced_ = 0;
	std::thread thread_; ///< Last: started once the members above are made
};

} // namespace surface
