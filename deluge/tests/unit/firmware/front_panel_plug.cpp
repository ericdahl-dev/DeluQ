#include "front_panel_plug.h"
#include "host_encoder_pins.h"

namespace front_panel {

PicPort::Moved PlugPort::exchange(std::span<uint8_t const> toFirmware, std::span<uint8_t> fromFirmware) {
	auto const moved = pic_.exchange(toFirmware, fromFirmware);
	return {moved.queued, moved.drained, moved.lost};
}

bool PlugPort::takeFrame(OledFrame& frame) {
	return pic_.takeFrame(frame);
}

void PlugPort::turn(Encoder encoder, int detents) {
	host_encoder_pins::turn(encoder, detents);
}

} // namespace front_panel
