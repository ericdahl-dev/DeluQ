// The Push screen: the OLED image or a whole picture (the Mix page's, push_mix_page.h) in, the Push 2's display kept
// showing the latest. It owns everything between the two: the
// frame's encoding and mask (push2_frame.h), the wire format and when to send again (push2_display.h), and a thread of
// its own that does the work, so whoever shows an image (the surface runner's pump) never waits on USB.
#pragma once
#include "push2_display.h"
#include <array>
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

	/// Shows an OLED image. Copies it and returns, never waiting for the display: an image shown while the display is
	/// busy waits for it, replaced by a newer one. The display keeps the last image until stop(), sent again as often
	/// as it needs.
	void show(OledImage oledImage);
	/// A whole picture, 960x160 RGB565 (red in the top 5 bits), as show() an image: copied, the latest of the two waits.
	using Picture = std::span<uint16_t const, size_t(kDisplayWidth) * kDisplayHeight>;
	void show(Picture picture);

	/// Asks the thread to stop and returns, never waiting for the display: the frame it is sending, if any, still goes
	/// whole, and nothing after it (no repeat, no image still waiting, none shown later).
	void requestStop();

	struct Counts {
		uint64_t sent;     ///< Frames sent whole, repeats included
		uint64_t failed;   ///< Frames whose sending failed part way
		uint64_t replaced; ///< Images and pictures replaced by a newer one before their sending began
	};
	/// As requestStop(), then waits for the thread (for the frame it is sending, if any) and says what it did.
	Counts stop();

private:
	void run();

	DisplayWriter writer_; ///< The thread's, until it has stopped
	std::mutex mutex_;     ///< Guards the members below; never held while sending
	std::condition_variable wake_;
	enum class Waiting : uint8_t { none, image, picture };
	Waiting waiting_ = Waiting::none;           ///< What waits to be sent: the latest of the two
	std::array<uint8_t, 768> waitingImage_{};   ///< The latest-image slot
	std::vector<uint16_t> waitingPicture_;      ///< The latest-picture slot, its size kept
	bool stopping_ = false;
	uint64_t replaced_ = 0;
	std::thread thread_; ///< Last: started once the members above are made
};

} // namespace surface
