// The display seam's HDMI side: where the Push 2 display frames the surface runner draws (push2_frame.h: 160 lines of
// 2048 bytes, mask applied) go besides the Push 2 itself, which the Push screen sends to (push_screen.h). One adapter:
// the HDMI mirror's shared memory (hdmi::MirrorPublisher, hdmi_shared.h). Used from the surface runner's thread, never
// the firmware's real-time one, and never waited for.
#pragma once
#include "push2_frame.h"
#include <cstdint>
#include <span>

namespace surface {

class DisplayOut {
public:
	virtual ~DisplayOut() = default;
	/// A new frame (DisplayFrame::bytes()), at this time in seconds.
	virtual void show(std::span<uint8_t const> frame, double now) = 0;
	/// Called often (every few ms), at this time in seconds, frame or not.
	virtual void tick(double now) = 0;
};

} // namespace surface
