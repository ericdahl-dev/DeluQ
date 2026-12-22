#include "usb_midi_link.h"
#include "host_usb_midi.h"
#include "playback/playback_handler.h"
#include "scheduler_api.h"

namespace usb_midi_link {
namespace {
usb_midi::Out* out = nullptr;
int8_t task = -1;
bool wasPlaying = false;
std::array<bool, usb_midi::kSlots> attached{};

void toRing(void* context, int slot, uint8_t const* bytes, size_t size) {
	static_cast<usb_midi::Out*>(context)->send(slot, std::span<uint8_t const>(bytes, size));
}
} // namespace

void service() {
	if (out == nullptr) {
		return;
	}
	usb_midi::Event event{};
	while (out->nextEvent(event)) {
		if (event.kind == usb_midi::Event::Kind::found) {
			host_usb_midi::attach(event.slot, event.name, event.vendorId, event.productId);
			attached[event.slot] = true;
		}
		else {
			host_usb_midi::detach(event.slot);
			attached[event.slot] = false;
		}
	}
	// Playback stopped: the engine sends its own note offs; all notes off as well, for any it didn't.
	bool const playing = playbackHandler.isEitherClockActive();
	if (wasPlaying && !playing) {
		out->allNotesOff();
	}
	wasPlaying = playing;
}

void install(usb_midi::Out& to) {
	out = &to;
	wasPlaying = playbackHandler.isEitherClockActive();
	host_usb_midi::setSink(&toRing, out);
	if (task < 0) {
		// Ports come and go within a few milliseconds of the writer finding out; a stop is seen as quickly.
		task = addRepeatingTask(&service, 30, 0.002, 0.005, 0.02, "USB MIDI", RESOURCE_NONE);
	}
}

void uninstall() {
	if (task >= 0) {
		removeTask(task);
		task = -1;
	}
	for (int slot = 0; slot < usb_midi::kSlots; slot++) {
		if (attached[slot]) {
			host_usb_midi::detach(slot);
			attached[slot] = false;
		}
	}
	host_usb_midi::setSink(nullptr, nullptr);
	out = nullptr;
}

} // namespace usb_midi_link
