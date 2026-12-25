#include "front_panel_plug.h"
#include "command_path.h"
#include "host_encoder_pins.h"
#include "scroll_command.h"
#include <chrono>

namespace front_panel {

PicPort::Moved PlugPort::exchange(std::span<uint8_t const> toFirmware, std::span<uint8_t> fromFirmware) {
	auto const moved = pic_.exchange(toFirmware, fromFirmware);
	return {moved.queued, moved.drained, moved.lost};
}

bool PlugPort::takeFrame(OledFrame& frame) {
	return pic_.takeFrame(frame);
}

void PlugPort::turn(Encoder encoder, int detents) {
	host_encoder_pins::turnAfter(pic_.queuedBytes(), encoder, detents);
}

uint32_t PlugPort::song() const {
	return command_path::queue().song();
}

bool PlugPort::command(command_path::Command const& command, uint32_t song) {
	if (!command_path::queue().isOpen()) {
		scroll_command::refused(command); // Nobody does it: the window goes back
	}
	return command_path::queue().post(command, song, pic_.queuedBytes());
}

bool PlugPort::commandHolds() {
	return command_path::queue().holding(
	    std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

} // namespace front_panel
