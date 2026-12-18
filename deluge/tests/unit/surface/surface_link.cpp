#include "surface_link.h"
#include "note_repeat.h"
#include "scroll_command.h"
#include <chrono>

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

bool Link::pump() {
	auto const changes = panel_.pump();
	route(core_.fromPanel(changes, panel_.mirror()));
	if (scroll_command::settled()) { // Else what the firmware says is from before a scroll asked for
		route(core_.scrollable(scroll_command::possible()));
	}
	route(core_.tick(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), panel_));
	return changes.oled;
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
