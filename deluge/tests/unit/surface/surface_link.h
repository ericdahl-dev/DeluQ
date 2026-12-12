// The surface adapter: the Push 2 at the far end of the Deluge's PIC link. It holds the PIC's plug in the serial ports
// module (../firmware/serial_ports.h) and a surface core, and moves what each side says to the other. Its Push 2 side
// is the I/O given to it (USB MIDI and the display's bulk endpoint on the device, a recording in the tests).
// Used from one thread, not the firmware's real-time one: it allocates.
#pragma once
#include "serial_ports.h"
#include "surface_core.h"
#include <cstdint>
#include <span>
#include <vector>

namespace surface {

/// What carries the adapter's messages to the Push 2.
class Push2Io {
public:
	virtual ~Push2Io() = default;
	virtual void send(MidiMessage message) = 0;
	/// A whole sysex message, F0 to F7.
	virtual void sendSysex(std::span<uint8_t const> message) = 0;
	/// A display frame: the 160 lines of 2048 bytes that follow the frame header (displayFrame()).
	virtual void sendDisplayFrame(std::span<uint8_t const> frame) = 0;
};

class Link {
public:
	/// Plugs into the PIC's serial port item; while the link lives, the Push 2 is what's connected to it.
	explicit Link(Push2Io& push);

	/// When the Push 2 is (re)initialized: as Core::start().
	void start();

	/// At a clean exit: as Core::stop().
	void stop();

	/// A message from the Push 2. What it means for the firmware goes at the next pump().
	void fromPush(MidiMessage message);

	/// A whole sysex message from the Push 2, F0 to F7.
	void fromPushSysex(std::span<uint8_t const> message);

	/// Moves bytes over the PIC link: what's waiting for the firmware is queued for it, and what the firmware has sent
	/// is drained and passed on to the Push 2.
	void pump();

	/// Bytes the firmware sent the PIC that were written over before pump() drained them, since the link was made.
	uint64_t picBytesLost() const;

private:
	void route(Output const& out);

	Push2Io& push_;
	Core core_;
	serial_ports::Plug pic_{serial_ports::Item::pic};
	std::vector<uint8_t> toFirmware_; ///< Bytes for the firmware not yet queued
	uint64_t picBytesLost_ = 0;
};

} // namespace surface
