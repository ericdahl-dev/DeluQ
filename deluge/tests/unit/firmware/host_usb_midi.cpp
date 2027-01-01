#include "host_usb_midi.h"
#include "io/midi/cable_types/usb_hosted.h"
#include "io/midi/device_specific/midi_device_launch_control_xl.h"
#include "io/midi/device_specific/midi_device_lumi_keys.h"
#include "io/midi/device_specific/specific_midi_device.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_engine.h"

#include <array>
#include <cstring>
#include <new>
#include <type_traits>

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
void usbReceiveComplete(int32_t ip, int32_t deviceNum, int32_t tranlen);
}
// The MIDI engine's (midi_engine.cpp): whether the USB stack is up. A Deluge's USB set-up sets it (USBConnection.c).
extern uint8_t usbCurrentlyInitialized; // NOLINT(readability-identifier-naming)

namespace host_usb_midi {
namespace {
Sink sink = nullptr;
void* sinkContext = nullptr;
bool completing = false;      ///< usbSendCompleteAsHost() is running: a send from inside it completes after it
bool completionWaiting = false; ///< A send made inside it, waiting for its completion
Source source = nullptr;
void* sourceContext = nullptr;

/// Whether these IDs are those of a controller the engine has code for.
bool special(uint16_t vendorId, uint16_t productId) {
	return MIDIDeviceLumiKeys::matchesVendorProduct(vendorId, productId)
	       || MIDIDeviceLaunchControlXL::matchesVendorProduct(vendorId, productId);
}

/// Whether the engine knows a device of these IDs by another name than this one (connected now, if only those count).
/// One without a name doesn't count: it is what a learned command in the settings left, waiting for its device.
bool anotherHas(char const* name, uint16_t vendorId, uint16_t productId, bool connectedOnly) {
	auto& devices = MIDIDeviceManager::hostedMIDIDevices;
	for (int32_t i = 0; i < devices.getNumElements(); i++) {
		auto* device = static_cast<MIDICableUSBHosted*>(devices.getElement(i));
		if (device->vendorId == vendorId && device->productId == productId && !device->name.isEmpty()
		    && std::strcmp(device->name.get(), name) != 0 && (!connectedOnly || device->connectionFlags != 0)) {
			return true;
		}
	}
	return false;
}

/// What the settings hold by the port's own ID alone becomes this port's, whichever ID the port gets now: the device it
/// made gets the port's name; or, if the engine has a device of that name already (from SETTINGS/MIDIDevices.XML, saved
/// since with another ID), the learned commands are that one's.
void nameWhatIsKnownById(char const* name, uint16_t vendorId, uint16_t productId) {
	auto& devices = MIDIDeviceManager::hostedMIDIDevices;
	bool known = false;
	int32_t const at = devices.search(name, GREATER_OR_EQUAL, &known);
	for (int32_t i = 0; i < devices.getNumElements(); i++) {
		auto* device = static_cast<MIDICableUSBHosted*>(devices.getElement(i));
		if (device->vendorId != vendorId || device->productId != productId || !device->name.isEmpty()) {
			continue;
		}
		if (!known) {
			String newName;
			newName.set(name);
			devices.renameMember(i, &newName);
			return;
		}
		auto* named = static_cast<MIDICableUSBHosted*>(devices.getElement(at));
		for (LearnedMIDI& command : midiEngine.globalMIDICommands) {
			if (command.cable == device) {
				command.cable = named;
			}
		}
		for (LearnedMIDI& channel : midiEngine.midiFollowChannelType) {
			if (channel.cable == device) {
				channel.cable = named;
			}
		}
		return;
	}
}

struct Ids {
	uint16_t vendorId = 0;
	uint16_t productId = 0;
};
std::array<Ids, MAX_NUM_USB_MIDI_DEVICES> given{}; ///< The IDs each slot's port was attached with

/// The device made again as a Device, where it is, so that whatever points to it still does; its settings kept.
template <typename Device>
MIDICableUSBHosted* madeAgainAs(MIDICableUSBHosted* device) {
	static_assert(sizeof(Device) == sizeof(MIDICableUSBHosted));
	MIDICableUSBHosted const settings = *device;
	device->~MIDICableUSBHosted();
	auto* made = static_cast<MIDICableUSBHosted*>(new (static_cast<void*>(device)) Device());
	*made = settings;
	return made;
}

/// The engine chooses a device's class, with its own code for a special controller, by the IDs the device is made with,
/// which a song or the settings may have given before it was plugged in. Now its IDs are the port's: so is the class.
/// (Where the special controllers' code isn't a class of device but goes beside one, the engine sees to it itself.)
template <typename Lumi, typename LaunchControl>
void classByIds(MIDICableUSBHosted* device) {
	if constexpr (std::is_base_of_v<MIDICableUSBHosted, Lumi> && std::is_base_of_v<MIDICableUSBHosted, LaunchControl>) {
		if (Lumi::matchesVendorProduct(device->vendorId, device->productId)) {
			madeAgainAs<Lumi>(device);
		}
		else if (LaunchControl::matchesVendorProduct(device->vendorId, device->productId)) {
			madeAgainAs<LaunchControl>(device);
		}
		else {
			madeAgainAs<MIDICableUSBHosted>(device);
		}
	}
}
} // namespace

void setSource(Source newSource, void* context) {
	source = newSource;
	sourceContext = context;
	usbCurrentlyInitialized = newSource != nullptr;
}

bool received(int slot) {
	return connectedUSBMIDIDevices[0][slot].numBytesReceived == 0;
}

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

void attach(int slot, char const* name, uint16_t vendorId, uint16_t productId, uint16_t usbProductId) {
	nameWhatIsKnownById(name, vendorId, productId);
	if (special(vendorId, usbProductId) && !anotherHas(name, vendorId, usbProductId, true)) {
		productId = usbProductId;
	}
	else {
		// Two names can make one ID, and a name can make a special controller's: the next that is free, then.
		while (productId == 0 || special(vendorId, productId) || anotherHas(name, vendorId, productId, false)) {
			productId++;
		}
	}
	ConnectedUSBMIDIDevice& connected = connectedUSBMIDIDevices[0][slot];
	// What the engine left for this slot's last device, which never went (sends stop at a detach): not for this one.
	connected.ringBufReadIdx = connected.ringBufWriteIdx;
	connected.numBytesSendingNow = 0;
	g_usb_hmidi_tmp_ep_tbl[0][slot][0] = USB_CFG_HMIDI_BULK_SEND;
	giveDetailsOfDeviceBeingSetUp(0, name, vendorId, productId);
	hostedDeviceConfigured(0, slot);
	if (connected.cable[0] != nullptr) {
		classByIds<MIDIDeviceLumiKeys, MIDIDeviceLaunchControlXL>(static_cast<MIDICableUSBHosted*>(connected.cable[0]));
	}
	given[slot] = {.vendorId = vendorId, .productId = productId};
}

void keepIds() {
	for (int slot = 0; slot < MAX_NUM_USB_MIDI_DEVICES; slot++) {
		auto* device = static_cast<MIDICableUSBHosted*>(connectedUSBMIDIDevices[0][slot].cable[0]);
		if (device == nullptr || (device->connectionFlags & (1 << slot)) == 0
		    || (device->vendorId == given[slot].vendorId && device->productId == given[slot].productId)) {
			continue;
		}
		device->vendorId = given[slot].vendorId;
		device->productId = given[slot].productId;
		createSpecificMidiDevice(*device); // The engine let go of its code for a special controller with the IDs
		device->freshly_connected = true;
	}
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

// The USB stack's task, which the engine calls before it reads what its hosted devices sent
// (MidiEngine::check_incoming_usb()): on a Deluge its callbacks complete the receive transfers the engine set up
// (setupUSBHostReceiveTransfer()), the received USB-MIDI packets in the device's receiveData. Here each slot whose
// receive is set up gets what the source has for it (USB MIDI in, Dex v6gzc943), and its transfer completes, as
// usbReceiveCompletePeripheralOrA1() completes one: the engine reads it at once, in checkIncomingUsbMidi(). Nothing
// arrived: the transfer stays waiting. The engine's timestamp for a clock (timeLastBRDY, the audio DMA's place at the
// USB interrupt on a Deluge) stays 0 here, which the engine takes as "now", when it reads the clock.
void usb_cstd_usb_task(void) {
	if (host_usb_midi::source == nullptr) {
		return;
	}
	for (int slot = 0; slot < MAX_NUM_USB_MIDI_DEVICES; slot++) {
		ConnectedUSBMIDIDevice& connected = connectedUSBMIDIDevices[0][slot];
		if (connected.cable[0] == nullptr || !connected.currentlyWaitingToReceive) {
			continue;
		}
		constexpr size_t kTransfer = 64; // the engine's receive size (setupUSBHostReceiveTransfer())
		size_t const n = host_usb_midi::source(host_usb_midi::sourceContext, slot, connected.receiveData, kTransfer);
		if (n > 0) {
			usbReceiveComplete(0, slot, int32_t(kTransfer - n)); // tranlen: what didn't arrive of the transfer
		}
	}
}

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
