#include "surface_link.h"
#include "note_repeat.h"

namespace surface {

Link::Link(Push2Io& push) : push_(push), core_(&note_repeat::surfaceRepeater()) {
}

void Link::start() {
	route(core_.start(panel_.mirror()));
}

void Link::stop() {
	// The palette put back (sysex) before the pads and buttons are blanked: as Core::stop() says, whatever order
	// route() takes for other output.
	auto const out = core_.stop();
	for (auto const& message : out.sysexToPush) {
		push_.sendSysex(message);
	}
	for (auto const& message : out.toPush) {
		push_.send(message);
	}
}

void Link::fromPushSysex(std::span<uint8_t const> message) {
	route(core_.fromPushSysex(message));
}

void Link::fromPush(MidiMessage message) {
	route(core_.fromPush(message, panel_));
}

void Link::pump() {
	auto const changes = panel_.pump();
	route(core_.fromPanel(changes, panel_.mirror()));
	if (changes.oled) {
		auto const shown = displayFrame(panel_.mirror().oled);
		push_.sendDisplayFrame(shown);
	}
}

uint64_t Link::picBytesLost() const {
	return panel_.picBytesLost();
}

front_panel::Mirror const& Link::mirror() const {
	return panel_.mirror();
}

void Link::route(Output const& out) {
	for (auto const& message : out.toPush) {
		push_.send(message);
	}
	for (auto const& message : out.sysexToPush) {
		push_.sendSysex(message);
	}
}

} // namespace surface
