#include "surface_link.h"
#include "note_repeat.h"
#include "scroll_command.h"
#include "mix_command.h"
#include "touch_strip_command.h"
#include <chrono>

namespace surface {

Link::Link(Push2Io& push, std::optional<PushPalette::Colors> factoryColors)
    : push_(push), core_(&note_repeat::surfaceRepeater(), factoryColors) {
}

void Link::start() {
	route(core_.start(panel_.mirror()));
}

void Link::stop() {
	// The palette put back (sysex) before the pads and buttons are blanked: as Core::stop() says, whatever order
	// route() takes for other output.
	auto const out = core_.stop();
	if (out.bend) {
		touch_strip_command::askBend(*out.bend); // A bend held is centered
	}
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
	double const now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	auto const changes = panel_.pump();
	route(core_.fromPanel(changes, panel_.mirror()));
	// Read before the screens refused: the firmware counts a refusal before it marks the scroll taken
	bool const scrollWaiting = panel_.scrollWaiting();
	scrollsTaken(now);
	// Else what the firmware says is from before a scroll asked for, or one still queued behind a full PIC buffer
	if (!scrollWaiting) {
		route(core_.scrollable(scroll_command::possible()));
	}
	route(core_.rowPlace(touch_strip_command::place()));
	route(core_.tick(now, panel_));
	return changes.oled;
}

void Link::scrollsTaken(double now) {
	// Each scroll timed from its own ask: one taken and the next asked within one pump is a new ask, not the old one
	uint32_t const asks = scroll_command::asks.load(std::memory_order_acquire);
	if (!scroll_command::pending()) {
		scrollAskedAt_ = -1;
	}
	else if (scrollAskedAt_ < 0 || asks != asksSeen_) {
		scrollAskedAt_ = now;
		asksSeen_ = asks;
	}
	else if (now - scrollAskedAt_ > kScrollGiveUpAfter && scroll_command::cancel()) {
		scrollAskedAt_ = -1;
	}
	uint32_t const earlier = scroll_command::screensRefused[0].load(std::memory_order_acquire);
	uint32_t const later = scroll_command::screensRefused[1].load(std::memory_order_acquire);
	route(core_.screensRefused(earlier - refusedSeen_[0], later - refusedSeen_[1], panel_));
	refusedSeen_[0] = earlier;
	refusedSeen_[1] = later;
}

uint64_t Link::picBytesLost() const {
	return panel_.picBytesLost();
}

front_panel::Mirror const& Link::mirror() const {
	return panel_.mirror();
}

void Link::route(Output const& out) {
	if (out.wavCombo) {
		wavCombos_++;
	}
	if (out.bend) {
		touch_strip_command::askBend(*out.bend);
	}
	if (out.mixTurn) {
		mix_command::askTurn(out.mixTurn->window, out.mixTurn->strip, out.mixTurn->steps);
	}
	for (auto const& message : out.toPush) {
		push_.send(message);
	}
	for (auto const& message : out.sysexToPush) {
		push_.sendSysex(message);
	}
}

} // namespace surface
