// The front panel's real port (front_panel::PicPort, front_panel.h): the PIC's Plug in the serial ports module
// (serial_ports.h) and the encoders' pins (host_encoder_pins.h). While it lives, it is what's connected to the PIC
// link. Used from one thread; the turns it passes on may come from any.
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

private:
	serial_ports::Plug pic_{serial_ports::Item::pic};
};

} // namespace front_panel
