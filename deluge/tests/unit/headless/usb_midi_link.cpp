#include "usb_midi_link.h"
#include "host_time.h"
#include "host_usb_midi.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_engine.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "scheduler_api.h"
#include "usb_midi_in.h"
#include <utility>

static_assert(usb_midi::kSlots == MAX_NUM_USB_MIDI_DEVICES, "a USB MIDI out slot for each hosted USB device slot");

namespace usb_midi_link {
namespace {
usb_midi::Out* out = nullptr;
int8_t task = -1;
int8_t timerTask = -1;
bool wasPlaying = false;
bool ended = false; ///< letGo() was called: nothing more is read from the ports, as a key pressed now would stay down
std::array<bool, usb_midi::kSlots> attached{};
std::array<usb_midi::InStream, usb_midi::kSlots> streams; ///< USB MIDI in: each port's bytes as the engine reads them
std::array<bool, usb_midi::kSlots> detachWaiting{};      ///< A port gone, its releases not all read by the engine yet
std::array<int, usb_midi::kSlots> detachWaitedPasses{};   ///< service() passes it has waited

void toRing(void* context, int slot, uint8_t const* bytes, size_t size) {
	static_cast<usb_midi::Out*>(context)->send(slot, std::span<uint8_t const>(bytes, size));
}

/// What the port in this slot has sent since the last time, into its stream, as much as the stream has room for.
void readInput(int slot) {
	uint8_t bytes[256];
	usb_midi::InStream& stream = streams[slot];
	while (stream.room() > 0) {
		size_t const n = out->takeInput(slot, std::span(bytes, std::min(sizeof bytes, stream.room())));
		if (n == 0) {
			return;
		}
		stream.feed(std::span<uint8_t const>(bytes, n));
	}
}

/// The USB stack stand-in's source (host_usb_midi.h): the slot's next packets for the engine.
size_t toEngine(void* /*context*/, int slot, uint8_t* packets, size_t max) {
	if (out == nullptr || slot < 0 || slot >= usb_midi::kSlots) {
		return 0;
	}
	if (!detachWaiting[slot] && !ended) {
		readInput(slot);
	}
	return streams[slot].take(std::span(packets, max));
}

/// A gone port detached, once the engine has read all it was given, or it has waited kDetachWaitPasses: whether it is.
bool detachIfRead(int slot) {
	bool const read = streams[slot].empty() && host_usb_midi::received(slot);
	if (!read && ++detachWaitedPasses[slot] <= kDetachWaitPasses) {
		return false;
	}
	streams[slot].reset();
	host_usb_midi::detach(slot);
	attached[slot] = false;
	detachWaiting[slot] = false;
	return true;
}
} // namespace

void service() {
	if (out == nullptr) {
		return;
	}
	// Gone ports whose releases the engine has read since: detached. Until they all are, later events wait, in order.
	bool waiting = false;
	for (int slot = 0; slot < usb_midi::kSlots; slot++) {
		waiting |= detachWaiting[slot] && !detachIfRead(slot);
	}
	usb_midi::Event event{};
	while (!waiting && out->nextEvent(event)) {
		int const slot = event.slot;
		if (event.kind == usb_midi::Event::Kind::found) {
			streams[slot].reset();
			host_usb_midi::attach(slot, event.name, event.vendorId, event.productId, event.usbProductId);
			attached[slot] = true;
		}
		else if (attached[slot]) {
			// What it sent before it went, then the release of what it held, for the engine to read before the detach.
			readInput(slot);
			streams[slot].releaseHeld();
			detachWaiting[slot] = true;
			detachWaitedPasses[slot] = 0;
			waiting = !detachIfRead(slot);
		}
	}
	host_usb_midi::keepIds();
	// All notes off owed for a note off a full ring dropped.
	out->sendOwed();
	// Playback stopped: the engine sends its own note offs; all notes off as well, for any it didn't.
	bool const playing = playbackHandler.isEitherClockActive();
	if (wasPlaying && !playing) {
		out->allNotesOff();
	}
	wasPlaying = playing;
}

void letGo() {
	if (out == nullptr) {
		return;
	}
	ended = true;
	// What the engine hasn't read yet may hold a Start, which would play the song again.
	bool const ignoringWas = std::exchange(playbackHandler.ignoringMidiClockInput, true);
	auto const allRead = [] {
		for (int slot = 0; slot < usb_midi::kSlots; slot++) {
			if (attached[slot] && !(streams[slot].empty() && host_usb_midi::received(slot))) {
				return false;
			}
		}
		return true;
	};
	for (int slot = 0; slot < usb_midi::kSlots; slot++) {
		if (attached[slot]) {
			streams[slot].releaseHeld();
		}
	}
	// Each pass the engine reads 16 packets or one clock a port: a full stream's worth of passes is the most it can take.
	for (size_t pass = 0; pass < usb_midi::InStream::kCapacity + 2 && !allRead(); pass++) {
		midiEngine.checkIncomingUsbMidi();
	}
	playbackHandler.ignoringMidiClockInput = ignoringWas;
	// The pads' notes, as the firmware ends them before it loads another song. (Note view's have gone already, where the
	// repeater pressed them: note_repeat::uninstall().)
	if (currentSong != nullptr) {
		currentSong->stopAllAuditioning();
	}
}

void install(usb_midi::Out& to) {
	out = &to;
	ended = false;
	wasPlaying = playbackHandler.isEitherClockActive();
	host_usb_midi::setSink(&toRing, out);
	host_usb_midi::setSource(&toEngine, nullptr);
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
	host_usb_midi::setSource(nullptr, nullptr); // the main loop has ended: what waits for the engine is dropped
	for (int slot = 0; slot < usb_midi::kSlots; slot++) {
		if (attached[slot]) {
			host_usb_midi::detach(slot);
			attached[slot] = false;
		}
		detachWaiting[slot] = false;
		streams[slot].reset();
	}
	host_usb_midi::setSink(nullptr, nullptr);
	out = nullptr;
}

} // namespace usb_midi_link
