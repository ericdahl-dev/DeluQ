#include "surface_core.h"
#include "surface_mapping.h"

namespace surface {

namespace {
constexpr uint8_t kNoteOff = 0x80;
constexpr uint8_t kNoteOn = 0x90;
constexpr uint8_t kNextPadOff = 252; ///< PIC: the next pad or button byte is a release (pic.h NEXT_PAD_OFF)
constexpr uint8_t kControlChange = 0xB0;
constexpr int kDelugeRows = 8;
constexpr int kMainGridColumns = 16;
constexpr int kMuteColumn = 16;     ///< The sidebar's clip status column (session_view.cpp)
constexpr int kAuditionColumn = 17; ///< The sidebar's section / audition column
/// PIC messages from the firmware (pic.h)
constexpr uint8_t kSetColourForTwoColumns = 1; ///< + the column pair (0-7 main grid, 8 sidebar), then 16 R G B
constexpr size_t kTwoColumnsLength = 1 + 2 * kDelugeRows * 3;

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
	else if (type == kControlChange && message.data2 != 0 && message.data1 >= mapping::kFirstSceneCC
	         && message.data1 < mapping::kFirstSceneCC + kDelugeRows) {
		out.toFirmware.push_back(padByte(kAuditionColumn, message.data1 - mapping::kFirstSceneCC));
	}
	else if (type == kControlChange && message.data2 != 0 && message.data1 >= mapping::kFirstUpperRowCC
	         && message.data1 < mapping::kFirstUpperRowCC + kDelugeRows) {
		out.toFirmware.push_back(padByte(kMuteColumn, mapping::kFirstUpperRowCC + kDelugeRows - 1 - message.data1));
	}
	else if (type == kControlChange && (message.data1 == mapping::kWindowRightCC || message.data1 == mapping::kWindowLeftCC)
	         && message.data2 != 0) {
		windowLeft_ = message.data1 == mapping::kWindowRightCC ? mapping::kPadColumns : 0;
		bool const atLeft = windowLeft_ == 0;
		out.toPush.push_back({kControlChange, mapping::kWindowLeftCC, atLeft ? mapping::kLedOff : mapping::kLedOn});
		out.toPush.push_back({kControlChange, mapping::kWindowRightCC, atLeft ? mapping::kLedOn : mapping::kLedOff});
		for (int y = 0; y < kDelugeRows; y++) {
			for (int x = windowLeft_; x < windowLeft_ + mapping::kPadColumns; x++) {
				out.toPush.push_back(padColorMessage(x, y));
			}
		}
	}
	return out;
}

MidiMessage Core::padColorMessage(int x, int y) const {
	return {kNoteOn, uint8_t(mapping::kFirstPadNote + y * mapping::kPadColumns + x - windowLeft_), padColor_[x][y]};
}

Output Core::fromFirmware(std::span<const uint8_t> bytes) {
	Output out;
	for (uint8_t byte : bytes) {
		message_.push_back(byte);
		uint8_t const first = message_[0];
		if (first >= kSetColourForTwoColumns && first < kSetColourForTwoColumns + 9) {
			if (message_.size() < kTwoColumnsLength) {
				continue;
			}
			int const leftColumn = 2 * (first - kSetColourForTwoColumns);
			for (int i = 0; i < 2 * kDelugeRows; i++) {
				int const x = leftColumn + i / kDelugeRows;
				int const y = i % kDelugeRows;
				if (x >= kMainGridColumns) {
					continue;
				}
				uint8_t const* rgb = &message_[1 + 3 * i];
				padColor_[x][y] = mapping::paletteIndex(rgb[0], rgb[1], rgb[2]);
				if (x >= windowLeft_ && x < windowLeft_ + mapping::kPadColumns) {
					out.toPush.push_back(padColorMessage(x, y));
				}
			}
		}
		message_.clear();
	}
	return out;
}

} // namespace surface
