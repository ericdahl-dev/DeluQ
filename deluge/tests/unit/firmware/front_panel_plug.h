// The front panel's real port (front_panel::PicPort, front_panel.h): the PIC's Plug in the serial ports module
// (serial_ports.h), the encoders' pins (host_encoder_pins.h) and the Command path (command_path.h). While it lives, it is
// what's connected to the PIC link. Used from one thread; the turns it passes on may come from any.
#pragma once
#include "front_panel.h"
#include "serial_ports.h"

namespace front_panel {

class PlugPort : public PicPort {
public:
	Moved exchange(std::span<uint8_t const> toFirmware, std::span<uint8_t> fromFirmware) override;
	bool takeFrame(OledFrame& frame) override;
	void turn(Encoder encoder, int detents) override;
	bool scroll(Scroll unit, int direction) override;
	bool scrollPending() const override;
	uint32_t song() const override;
	bool command(command_path::Command const& command, uint32_t song) override;
	bool commandHolds() override;
	/// As serial_ports::Plug::queuedBytes().
	[[nodiscard]] uint32_t queuedBytes() const { return pic_.queuedBytes(); }

private:
	serial_ports::Plug pic_{serial_ports::Item::pic};
};

} // namespace front_panel
