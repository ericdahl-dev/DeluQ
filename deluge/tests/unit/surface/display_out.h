// The display seam: where the firmware's OLED frames go once the surface link has made them Push 2 display frames
// (displayFrame(): 160 lines of 2048 bytes, mask applied). Two adapters: the Push 2's display (DisplayWriter,
// push2_display.h) and the HDMI mirror's shared memory (hdmi::MirrorPublisher, hdmi_shared.h). Used from the surface
// runner's threads (the Push 2's on a thread of its own: display_thread.h), never the firmware's real-time one.
#pragma once
#include "push2_frame.h"
#include <cstdint>
#include <span>
#include <vector>

namespace surface {

class DisplayOut {
public:
	virtual ~DisplayOut() = default;
	/// A new frame (displayFrame()'s), at this time in seconds.
	virtual void show(std::span<uint8_t const> frame, double now) = 0;
	/// Called often (every few ms), at this time in seconds, frame or not.
	virtual void tick(double now) = 0;
};

/// Passes each frame and tick on to every display added, in the order added.
class DisplayFanOut : public DisplayOut {
public:
	void add(DisplayOut& display);
	void show(std::span<uint8_t const> frame, double now) override;
	void tick(double now) override;
	bool empty() const { return displays_.empty(); }

private:
	std::vector<DisplayOut*> displays_;
};

} // namespace surface
