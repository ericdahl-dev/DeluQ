// The Push 2 surface adapter's core: the Push 2 standing in for the Deluge's PIC chip and OLED. Pure, no I/O: Push 2
// MIDI in becomes the PIC bytes the firmware reads; the PIC bytes the firmware sends become Push 2 MIDI. The I/O that
// moves these bytes to and from the devices is not here.
#pragma once

#include <cstdint>
#include <vector>

namespace surface {

/// One three-byte MIDI message (note on/off, control change).
struct MidiMessage {
	uint8_t status;
	uint8_t data1;
	uint8_t data2;
	bool operator==(const MidiMessage&) const = default;
};

/// What the core asks to be sent on.
struct Output {
	std::vector<uint8_t> toFirmware;  ///< Bytes for the firmware to read, as from the PIC
	std::vector<MidiMessage> toPush;  ///< Messages for the Push 2
};

class Core {
public:
	/// A message from the Push 2.
	Output fromPush(MidiMessage message);

private:
	int windowLeft_ = 0; ///< The main-grid column shown in the Push 2's leftmost pad column
};

} // namespace surface
