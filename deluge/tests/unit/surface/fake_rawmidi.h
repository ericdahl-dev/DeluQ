// A stand-in for the few functions of ALSA that the rawmidi ports call (push2_rawmidi.cpp, usb_midi_alsa.cpp), for their
// tests: one card, its rawmidi devices, and one port open at a time. A read or a write gives the kernel's errors, and
// the seconds that a close would have waited in the kernel are counted, not waited.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fake_rawmidi {

/// A rawmidi device of the card: its subdevices' names each way. A subdevice can have an input, an output or both.
struct Device {
	std::vector<std::string> inputs;
	std::vector<std::string> outputs;
};

struct Port {
	std::vector<Device> devices;
	size_t waiting = 0; ///< Bytes in the output's buffer
	bool unplugged = false;
	bool nonblocking = true;
	double waited = 0;    ///< Seconds the kernel would have kept the caller
	int transfersCut = 0; ///< Closed or dropped with no drain before it: the last transfer may be lost
	bool drained = false;
	std::vector<uint8_t> incoming; ///< What the far end has sent, not read yet
	int inputFile = -1;            ///< The input's file, for poll(); -1: it gives none
};
extern Port port;

} // namespace fake_rawmidi
