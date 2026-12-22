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
void attach(int slot, char const* name, uint16_t vendorId, uint16_t productId);
/// The port in this slot went: the engine sends it nothing more.
void detach(int slot);

/// One USB-MIDI event packet (USB MIDI 1.0, 4 bytes: cable and code index, then up to 3 MIDI bytes) as the MIDI bytes
/// it carries, into out: how many (0 for a reserved code index).
size_t decodePacket(uint8_t const packet[4], uint8_t out[3]);

} // namespace host_usb_midi
