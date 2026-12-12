#include "surface_core.h"
#include "surface_mapping.h"

namespace surface {

namespace {
constexpr uint8_t kNoteOff = 0x80;
constexpr uint8_t kNoteOn = 0x90;
constexpr uint8_t kNextPadOff = 252; ///< PIC: the next pad or button byte is a release (pic.h NEXT_PAD_OFF)
constexpr uint8_t kControlChange = 0xB0;
constexpr int kDelugeRows = 8;

/// The PIC's byte for a main-grid or sidebar pad (the firmware's Pad::toChar(), hid/matrix/pad.cpp).
uint8_t padByte(int x, int y) {
	uint8_t value = 9 * y + x / 2;
	if (x % 2 == 1) {
		value += 9 * kDelugeRows;
	}
	return value;
}
} // namespace

Output Core::fromPush(MidiMessage message) {
	Output out;
	uint8_t const type = message.status & 0xF0;
	if ((type == kNoteOn || type == kNoteOff) && message.data1 >= mapping::kFirstPadNote
	    && message.data1 < mapping::kFirstPadNote + mapping::kPadColumns * kDelugeRows) {
		int pad = message.data1 - mapping::kFirstPadNote;
		if (type == kNoteOff) {
			out.toFirmware.push_back(kNextPadOff);
		}
		out.toFirmware.push_back(padByte(windowLeft_ + pad % mapping::kPadColumns, pad / mapping::kPadColumns));
	}
	else if (type == kControlChange && message.data1 == mapping::kWindowRightCC
	         && message.data2 != 0) {
		windowLeft_ = mapping::kPadColumns;
	}
	return out;
}

} // namespace surface
