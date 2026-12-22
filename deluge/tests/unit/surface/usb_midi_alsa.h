// USB MIDI out's and in's ports over ALSA rawmidi (usb_midi_out.h): every rawmidi subdevice the system has, by name,
// and one opened for output and input, non-blocking. Checked on the board, not by the unit tests.
#pragma once
#include "usb_midi_out.h"

namespace usb_midi {

/// Every rawmidi subdevice with an output, on every card: its address (hw:card,device,subdevice), its subdevice name
/// (or its device's, where the subdevice has none), and the card's USB ID if it is a USB device
/// (/proc/asound/cardN/usbid).
std::vector<PortInfo> listAlsaPorts();
/// The port opened for output and input (output alone if it has no input), non-blocking, or null (one line on stderr
/// says why, once per port and reason). The port finder's thread only (usb_midi_out.h).
std::unique_ptr<surface::MidiPort> openAlsaPort(PortInfo const& port);

} // namespace usb_midi
