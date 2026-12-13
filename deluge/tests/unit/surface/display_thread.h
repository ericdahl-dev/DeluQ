// A display on a thread of its own (Dex l1efivvt): the display seam's adapter that hands each frame and tick to another
// display (the Push 2's display writer) on the display thread, so whoever shows it (the surface runner's pump) never
// waits on that display's USB transfers. A frame shown while the display is still busy waits in a latest-frame slot,
// replaced by a newer one (as the serial ports module's OLED slot does, ADR 0001); ticks keep only the latest time.
#pragma once
#include "display_out.h"
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace surface {

class DisplayThread : public DisplayOut {
public:
	/// Starts the display thread, which from now on is the only one that calls display.
	explicit DisplayThread(DisplayOut& display);
	/// Stops the display thread and waits for it (for the frame it is sending, if any). A frame still waiting is dropped.
	~DisplayThread() override;
	DisplayThread(DisplayThread const&) = delete;
	DisplayThread& operator=(DisplayThread const&) = delete;

	/// Copies the frame into the latest-frame slot (replacing one still waiting) and returns: never waits for the display.
	void show(std::span<uint8_t const> frame, double now) override;
	/// Records the time for the display's next tick and returns: never waits for the display.
	void tick(double now) override;

	/// Frames replaced in the slot by a newer one before the display thread took them.
	uint64_t framesReplaced() const;

private:
	void run();

	DisplayOut& display_;
	std::vector<uint8_t> incoming_; ///< The showing thread's: the frame being copied, before it's swapped into the slot
	mutable std::mutex mutex_;      ///< Guards the members below; held only to swap and set, never while copying or showing
	std::condition_variable wake_;
	std::vector<uint8_t> waiting_; ///< The latest-frame slot
	bool frameWaiting_ = false;
	double frameAt_ = 0;
	bool tickWaiting_ = false;
	double tickAt_ = 0;
	bool stopping_ = false;
	uint64_t replaced_ = 0;
	std::thread thread_; ///< Last: started once the members above are made
};

} // namespace surface
