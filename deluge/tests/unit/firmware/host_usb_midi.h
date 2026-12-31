// The engine's USB host port on the host (Dex exz8vwb8): the MIDI engine's hosted USB devices
// (MIDIDeviceManager, connectedUSBMIDIDevices) are the board's USB MIDI ports, each in a slot of its own, and what the
// engine sends them leaves through the USB host stack's send (usb_send_start_rohan()), which here hands it, as MIDI
// bytes, to a sink: the USB MIDI out rings (usb_midi_out.h). The headless profile's; the other profiles have no USB
// host (unbuilt_usb_host.cpp).
//
// All on the firmware thread, where the engine runs: the MIDI engine sends from its tasks and from the MIDI/gate
// output timer's interrupt dispatch, and attach() and detach() change what it sends to. Sending never waits nor
// allocates: the sink copies and returns, and the send completes at once (the USB transfer is the MIDI writer's,
// later, on its own thread). attach() allocates (the device's name; a new device in the engine's list), on the firmware
// thread, but only when a port is plugged in or found at the start, not while notes are sent.
#pragma once
#include <cstddef>
#include <cstdint>

namespace host_usb_midi {

/// Where the MIDI bytes for a slot go: one MIDI message (or a piece of sysex) per call. Firmware thread.
using Sink = void (*)(void* context, int slot, uint8_t const* bytes, size_t size);
/// The sink, or none (nullptr): what is sent then goes nowhere.
void setSink(Sink sink, void* context);

/// A port found: the engine gets a hosted USB device in this slot, known by this name (its settings are saved by
/// name) and these IDs, as a Deluge does when a device is plugged into its USB host port. Anything the slot held for
/// an earlier device is dropped.
/// productId is the port's own, made from its name: the engine takes two devices of the same IDs for one, renamed, so
/// the ports of one device need different ones, and songs, SETTINGS/MIDIDevices.XML and the settings' learned commands
/// (which keep the IDs alone, without the name) hold it. usbProductId is the device's real one, or 0. The engine gets
/// it instead if it is that of a controller the engine has code for (a Launch Control XL, a LUMI Keys), and no other
/// port has that controller now; and what was saved of the port under its own ID stays the port's.
void attach(int slot, char const* name, uint16_t vendorId, uint16_t productId, uint16_t usbProductId = 0);
/// The attached ports' IDs put back as attach() gave them, where a song or a settings file loaded since has written over
/// them (the engine takes a file's IDs for a device it finds by name): a file of an earlier DeluQ has a special
/// controller's port under the port's own ID. One put back is set up again, as if just plugged in. Often, cheap.
void keepIds();
/// The port in this slot went: the engine sends it nothing more.
void detach(int slot);

/// USB MIDI in (Dex v6gzc943): where a hosted device's incoming USB-MIDI packets come from. Called from the USB stack
/// stand-in, usb_cstd_usb_task(), for each slot with a device attached whose receive the engine has set up: up to
/// max bytes of whole 4-byte packets into packets, how many bytes (0: none now). Firmware thread; it may be called
/// from inside the engine's card and display work too (MidiEngine::serviceUSBWhileBusy()), so it only copies.
using Source = size_t (*)(void* context, int slot, uint8_t* packets, size_t max);
/// The source, or none (nullptr). With one, the engine's USB is up (usbCurrentlyInitialized, which a Deluge's USB
/// set-up sets): its MIDI routine checks for incoming USB MIDI, as a Deluge's does.
void setSource(Source source, void* context);
/// Whether the engine has read everything delivered to this slot (nothing received waits to be read).
bool received(int slot);

/// One USB-MIDI event packet (USB MIDI 1.0, 4 bytes: cable and code index, then up to 3 MIDI bytes) as the MIDI bytes
/// it carries, into out: how many (0 for a reserved code index).
size_t decodePacket(uint8_t const packet[4], uint8_t out[3]);

} // namespace host_usb_midi
