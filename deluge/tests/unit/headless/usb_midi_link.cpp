#include "usb_midi_link.h"
#include "host_time.h"
#include "host_usb_midi.h"
#include "io/midi/midi_device_manager.h"
#include "playback/playback_handler.h"
#include "scheduler_api.h"

static_assert(usb_midi::kSlots == MAX_NUM_USB_MIDI_DEVICES, "a USB MIDI out slot for each hosted USB device slot");

namespace usb_midi_link {
namespace {
usb_midi::Out* out = nullptr;
int8_t task = -1;
int8_t timerTask = -1;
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
	// All notes off owed for a note off a full ring dropped.
	out->sendOwed();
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
	if (timerTask < 0) {
		// The MIDI/gate output timer's interrupt (Dex pv7czb8k, ADR 0002): dispatched on the firmware thread, between
		// tasks, every half millisecond or so. The audio engine arms the timer after each render for the MIDI and
		// gates due in it (scheduleMidiGateOutISR()); its handler sends what is due and arms it again. Without it, MIDI
		// out (notes, clock) waits in the engine's queue until the queue is full. Only with USB MIDI out on: nothing
		// else on the board listens.
		timerTask = addRepeatingTask(&host_time::dispatchInterrupts, 1, 0.0002, 0.0005, 0.001, "MIDI/gate timer",
		                             RESOURCE_NONE);
	}
}

void uninstall() {
	if (task >= 0) {
		removeTask(task);
		task = -1;
	}
	if (timerTask >= 0) {
		removeTask(timerTask);
		timerTask = -1;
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
