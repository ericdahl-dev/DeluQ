#include "front_panel_plug.h"
#include "command_path.h"
#include "host_encoder_pins.h"
#include "scroll_command.h"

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

bool PlugPort::scroll(Scroll unit, int direction) {
	return scroll_command::ask(unit, direction);
}

bool PlugPort::scrollPending() const {
	return scroll_command::pending();
}

uint32_t PlugPort::song() const {
	return command_path::queue().song();
}

bool PlugPort::command(command_path::Command const& command, uint32_t song) {
	return command_path::queue().post(command, song, pic_.queuedBytes());
}

bool PlugPort::commandHolds() {
	return command_path::queue().holding();
}

} // namespace front_panel
