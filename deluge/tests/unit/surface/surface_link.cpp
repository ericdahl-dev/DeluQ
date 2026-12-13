#include "surface_link.h"
#include "host_encoder_pins.h"
#include <array>

namespace surface {

Link::Link(Push2Io& push) : push_(push) {
}

void Link::start() {
	route(core_.start());
}

void Link::stop() {
	route(core_.stop());
}

void Link::fromPushSysex(std::span<uint8_t const> message) {
	route(core_.fromPushSysex(message));
}

void Link::fromPush(MidiMessage message) {
	route(core_.fromPush(message));
}

void Link::pump() {
	std::array<uint8_t, 256> fromFirmware{};
	serial_ports::Moved moved{};
	do {
		moved = pic_.exchange(toFirmware_, fromFirmware);
		picBytesLost_ += moved.lost;
		toFirmware_.erase(toFirmware_.begin(), toFirmware_.begin() + static_cast<std::ptrdiff_t>(moved.queued));
		route(core_.fromFirmware(std::span(fromFirmware).first(moved.drained)));
	} while (moved.drained == fromFirmware.size());

	serial_ports::OledFrame frame{};
	if (pic_.takeFrame(frame)) {
		auto const shown = displayFrame(frame);
		push_.sendDisplayFrame(shown);
	}
}

uint64_t Link::picBytesLost() const {
	return picBytesLost_;
}

void Link::route(Output const& out) {
	toFirmware_.insert(toFirmware_.end(), out.toFirmware.begin(), out.toFirmware.end());
	host_encoder_pins::turn(out);
	for (auto const& message : out.toPush) {
		push_.send(message);
	}
	for (auto const& message : out.sysexToPush) {
		push_.sendSysex(message);
	}
}

} // namespace surface
