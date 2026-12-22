#include "host_usb_midi.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_engine.h"

extern "C" {
#include "RZA1/usb/r_usb_basic/r_usb_basic_if.h"
#include "RZA1/usb/userdef/r_usb_hmidi_config.h"
}

// The MIDI engine's and the device manager's (midi_engine.cpp, midi_device_manager.cpp), which no header declares.
extern "C" {
extern uint8_t usbDeviceNumBeingSentToNow[];
extern uint16_t g_usb_hmidi_tmp_ep_tbl[USB_NUM_USBIP][MAX_NUM_USB_MIDI_DEVICES][(USB_EPL * 2) + 1];
void giveDetailsOfDeviceBeingSetUp(int32_t ip, char const* name, uint16_t vendorId, uint16_t productId);
void hostedDeviceConfigured(int32_t ip, int32_t midiDeviceNum);
void hostedDeviceDetached(int32_t ip, int32_t midiDeviceNum);
}

namespace host_usb_midi {
namespace {
Sink sink = nullptr;
void* sinkContext = nullptr;
bool completing = false;      ///< usbSendCompleteAsHost() is running: a send from inside it completes after it
bool completionWaiting = false; ///< A send made inside it, waiting for its completion
} // namespace

void setSink(Sink newSink, void* context) {
	sink = newSink;
	sinkContext = context;
}

size_t decodePacket(uint8_t const packet[4], uint8_t out[3]) {
	// The MIDI bytes each code index carries (USB MIDI 1.0, table 4-1): 0 and 1 are reserved.
	static constexpr uint8_t kSizes[16] = {0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1};
	size_t const size = kSizes[packet[0] & 0x0F];
	for (size_t i = 0; i < size; i++) {
		out[i] = packet[1 + i];
	}
	return size;
}

void attach(int slot, char const* name, uint16_t vendorId, uint16_t productId) {
	ConnectedUSBMIDIDevice& connected = connectedUSBMIDIDevices[0][slot];
	// What the engine left for this slot's last device, which never went (sends stop at a detach): not for this one.
	connected.ringBufReadIdx = connected.ringBufWriteIdx;
	connected.numBytesSendingNow = 0;
	g_usb_hmidi_tmp_ep_tbl[0][slot][0] = USB_CFG_HMIDI_BULK_SEND;
	giveDetailsOfDeviceBeingSetUp(0, name, vendorId, productId);
	hostedDeviceConfigured(0, slot);
}

void detach(int slot) {
	hostedDeviceDetached(0, slot);
	connectedUSBMIDIDevices[0][slot].canHaveMIDISent = 0;
}

} // namespace host_usb_midi

// The USB host stack's, as the MIDI engine calls them (midi_engine.cpp), and its mode: the host, so the engine sends to
// its hosted devices.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
uint16_t g_usb_usbmode = USB_HOST;

// The debug serial port's prints (drivers/uart/uart.c), which the MIDI device manager makes as a USB device is
// attached or detached (hostedDeviceConfigured(), hostedDeviceDetached()): they go nowhere, as on a Deluge with nothing
// on its debug port.
void uartPrint(char const* /*output*/) {
}
void uartPrintNumber(int32_t /*number*/) {
}
void uartPrintln(char const* /*output*/) {
}

// Each slot is a port of its own: no pipe to point anywhere.
void change_destination_of_send_pipe(usb_utr_t* /*ptr*/, uint16_t /*pipe*/, uint16_t* /*tbl*/, int32_t /*sq*/) {
}

// The engine's transfer to the device it is sending to (usbDeviceNumBeingSentToNow): its USB-MIDI packets go to the
// sink as MIDI bytes, one message each, and the transfer completes at once. The completion
// (usbSendCompleteAsHost()) starts the next transfer from inside it, for the same device or the next: those complete
// in a loop here, not by recursion, as a full ring is hundreds of two-packet transfers.
void usb_send_start_rohan(usb_utr_t* /*ptr*/, uint16_t /*pipe*/, uint8_t const* data, int32_t size) {
	int const slot = usbDeviceNumBeingSentToNow[0];
	for (int32_t at = 0; at + 4 <= size; at += 4) {
		uint8_t bytes[3];
		size_t const n = host_usb_midi::decodePacket(data + at, bytes);
		if (n > 0 && host_usb_midi::sink != nullptr) {
			host_usb_midi::sink(host_usb_midi::sinkContext, slot, bytes, n);
		}
	}
	host_usb_midi::completionWaiting = true;
	if (host_usb_midi::completing) {
		return;
	}
	host_usb_midi::completing = true;
	while (host_usb_midi::completionWaiting) {
		host_usb_midi::completionWaiting = false;
		usbSendCompleteAsHost(0);
	}
	host_usb_midi::completing = false;
}
}
// NOLINTEND(readability-identifier-naming)
