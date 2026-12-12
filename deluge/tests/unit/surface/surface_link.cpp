#include "surface_link.h"
#include <array>

namespace surface {

Link::Link(Push2Io& push) : push_(push) {
}

void Link::fromPush(MidiMessage message) {
	route(core_.fromPush(message));
}

void Link::pump() {
	auto const moved = pic_.exchange(toFirmware_, {});
	toFirmware_.erase(toFirmware_.begin(), toFirmware_.begin() + static_cast<std::ptrdiff_t>(moved.queued));
}

void Link::route(Output const& out) {
	toFirmware_.insert(toFirmware_.end(), out.toFirmware.begin(), out.toFirmware.end());
}

} // namespace surface
