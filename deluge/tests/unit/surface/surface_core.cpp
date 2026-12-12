#include "surface_core.h"
#include "surface_mapping.h"
#include <algorithm>
#include <iterator>

namespace surface {

namespace {
constexpr uint8_t kNoteOff = 0x80;
constexpr uint8_t kNoteOn = 0x90;
constexpr uint8_t kNextPadOff = 252; ///< PIC: the next pad or button byte is a release (pic.h NEXT_PAD_OFF)
constexpr uint8_t kControlChange = 0xB0;
constexpr int kDelugeRows = 8;
constexpr uint8_t kNotPressed = 0xFF; ///< Not a pad byte (those are below 144)
constexpr int kMainGridColumns = 16;
constexpr int kMuteColumn = 16;     ///< The sidebar's clip status column (session_view.cpp)
constexpr int kAuditionColumn = 17; ///< The sidebar's section / audition column
/// PIC messages from the firmware (pic.h)
constexpr uint8_t kSetColourForTwoColumns = 1; ///< + the column pair (0-7 main grid, 8 sidebar), then 16 R G B
constexpr size_t kTwoColumnsLength = 1 + 2 * kDelugeRows * 3;
constexpr uint8_t kSetLedOff = 152; ///< + LED index (x + 9 * y)
constexpr uint8_t kSetLedOn = 188;  ///< + LED index
constexpr int kLedColumns = 9;      ///< NUM_LED_COLS (cpu_specific.h)
constexpr int kLeds = kLedColumns * 4;
constexpr uint8_t kSelectOled = 248;   ///< Acknowledged with the same byte (oled_low_level.c)
constexpr uint8_t kDeselectOled = 249; ///< Likewise
/// Push 2 sysex (Push 2 doc, General Sysex Format): F0, Ableton's ID 00 21 1D, device 01, model 01, then command ID
constexpr uint8_t kSysexHeader[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01};
constexpr uint8_t kEndOfSysex = 0xF7;
constexpr uint8_t kSetPaletteEntry = 0x03; ///< + index, r g b w as the low 7 bits and the high bit each
constexpr uint8_t kGetPaletteEntry = 0x04; ///< + index; the reply is 0x04, index, r g b w as in Set
constexpr uint8_t kReapplyPalette = 0x05;

std::vector<uint8_t> sysex(std::initializer_list<uint8_t> idAndArguments) {
	std::vector<uint8_t> bytes(std::begin(kSysexHeader), std::end(kSysexHeader));
	bytes.insert(bytes.end(), idAndArguments);
	bytes.push_back(kEndOfSysex);
	return bytes;
}

/// The whole length of the PIC message that starts with this byte, its arguments included: the firmware's sends in
/// pic.h (PIC::Message) and their callers. A byte that's a message alone, or isn't one, is 1.
size_t messageLength(uint8_t first) {
	if (first >= kSetColourForTwoColumns && first < kSetColourForTwoColumns + 9) {
		return kTwoColumnsLength; // SET_COLOUR_FOR_TWO_COLUMNS + pair, 16 colors
	}
	switch (first) {
	case 18:  // SET_DEBOUNCE_TIME, ms
	case 19:  // SET_REFRESH_TIME, ms
	case 23:  // SET_FLASH_LENGTH, ms
	case 225: // SET_UART_SPEED, divider
	case 243: // SET_DIMMER_INTERVAL, interval
	case 244: // SET_MIN_INTERRUPT_INTERVAL, ms
		return 2;
	case 20:  // SET_GOLD_KNOB_0_INDICATORS, kNumGoldKnobIndicatorLEDs (4) brightnesses
	case 21:  // SET_GOLD_KNOB_1_INDICATORS
	case 224: // UPDATE_SEVEN_SEGMENT_DISPLAY, kNumericDisplayLength (4) digits
		return 5;
	case 241: // SET_SCROLL_UP, kDisplayWidth + kSideBarWidth (18) colors
	case 242: // SET_SCROLL_DOWN
		return 1 + 18 * 3;
	default:
		break;
	}
	if (first >= 228 && first < 228 + kDelugeRows) {
		return 4; // SET_SCROLL_ROW + row, one color
	}
	// Alone: SET_FLASH_COLOR + index (10-17), RESEND_BUTTON_STATES (22), SET_PAD_FLASHING + pad (24-151), SET_LED_OFF /
	// SET_LED_ON + LED (152-223), the horizontal scrolls (236-239), DONE_SENDING_ROWS (240),
	// REQUEST_FIRMWARE_VERSION (245), ENABLE_OLED (247), SELECT_OLED / DESELECT_OLED (248, 249), SET_DC_LOW / HIGH
	// (250, 251).
	return 1;
}

/// The PIC's byte for a front-panel button (the firmware's button::fromCartesian(), hid/button.h).
uint8_t buttonByte(mapping::DelugeButton b) {
	return 9 * (b.y + 2 * kDelugeRows) + b.x;
}

/// The PIC's byte for a main-grid or sidebar pad (the firmware's Pad::toChar(), hid/matrix/pad.cpp).
uint8_t padByte(int x, int y) {
	uint8_t value = 9 * y + x / 2;
	if (x % 2 == 1) {
		value += 9 * kDelugeRows;
	}
	return value;
}
} // namespace

Core::Core() {
	std::fill(std::begin(pressedPadByte_), std::end(pressedPadByte_), kNotPressed);
}

Output Core::start() {
	Output out;
	if (paletteRead_) {
		setDelugePalette(out); // Read once: the Push 2 may still hold the Deluge colors
	}
	else {
		expectedEntry_ = mapping::kFirstDelugeEntry;
		out.sysexToPush.push_back(sysex({kGetPaletteEntry, expectedEntry_}));
	}
	for (int x = kMuteColumn; x <= kAuditionColumn; x++) {
		for (int y = 0; y < kDelugeRows; y++) {
			out.toPush.push_back(sidebarColorMessage(x, y));
		}
	}
	return out;
}

Output Core::stop() {
	Output out;
	expectedEntry_ = 0; // A reply after this asks for nothing more
	if (!paletteSet_) {
		return out;
	}
	paletteSet_ = false;
	for (uint8_t i = mapping::kFirstDelugeEntry; i <= mapping::kLastDelugeEntry; i++) {
		auto const& e = savedEntry_[i];
		out.sysexToPush.push_back(sysex({kSetPaletteEntry, i, e[0], e[1], e[2], e[3], e[4], e[5], e[6], e[7]}));
	}
	out.sysexToPush.push_back(sysex({kReapplyPalette}));
	return out;
}

Output Core::fromPushSysex(std::span<const uint8_t> message) {
	Output out;
	size_t const id = std::size(kSysexHeader);
	if (message.size() == id + 11 && std::equal(std::begin(kSysexHeader), std::end(kSysexHeader), message.begin())
	    && message.back() == kEndOfSysex && message[id] == kGetPaletteEntry && message[id + 1] >= mapping::kFirstDelugeEntry
	    && message[id + 1] <= mapping::kLastDelugeEntry && message[id + 1] == expectedEntry_) {
		uint8_t const entry = message[id + 1];
		std::copy_n(&message[id + 2], 8, savedEntry_[entry]);
		if (entry < mapping::kLastDelugeEntry) {
			expectedEntry_ = entry + 1;
			out.sysexToPush.push_back(sysex({kGetPaletteEntry, expectedEntry_}));
			return out;
		}
		expectedEntry_ = 0;
		paletteRead_ = true;
		setDelugePalette(out);
	}
	return out;
}

void Core::setDelugePalette(Output& out) {
	for (uint8_t i = mapping::kFirstDelugeEntry; i <= mapping::kLastDelugeEntry; i++) {
		auto const c = mapping::delugeEntryColor(i);
		out.sysexToPush.push_back(sysex({kSetPaletteEntry, i, uint8_t(c.r & 0x7F), uint8_t(c.r >> 7),
		                                 uint8_t(c.g & 0x7F), uint8_t(c.g >> 7), uint8_t(c.b & 0x7F), uint8_t(c.b >> 7),
		                                 savedEntry_[i][6], savedEntry_[i][7]}));
	}
	out.sysexToPush.push_back(sysex({kReapplyPalette}));
	paletteSet_ = true;
}

Output Core::fromPush(MidiMessage message) {
	Output out;
	uint8_t const type = message.status & 0xF0;
	if ((type == kNoteOn || type == kNoteOff) && message.data1 >= mapping::kFirstPadNote
	    && message.data1 < mapping::kFirstPadNote + mapping::kPadColumns * kDelugeRows) {
		int pad = message.data1 - mapping::kFirstPadNote;
		uint8_t const here = padByte(windowLeft_ + pad % mapping::kPadColumns, pad / mapping::kPadColumns);
		if (type == kNoteOff) {
			// Released where it was pressed, even if the window has moved since
			out.toFirmware.push_back(kNextPadOff);
			out.toFirmware.push_back(pressedPadByte_[pad] != kNotPressed ? pressedPadByte_[pad] : here);
			pressedPadByte_[pad] = kNotPressed;
		}
		else {
			pressedPadByte_[pad] = here;
			out.toFirmware.push_back(here);
		}
	}
	else if (type == kControlChange && message.data1 >= mapping::kFirstSceneCC
	         && message.data1 < mapping::kFirstSceneCC + kDelugeRows) {
		if (message.data2 == 0) {
			out.toFirmware.push_back(kNextPadOff);
		}
		out.toFirmware.push_back(padByte(kAuditionColumn, message.data1 - mapping::kFirstSceneCC));
	}
	else if (type == kControlChange && message.data1 >= mapping::kFirstUpperRowCC
	         && message.data1 < mapping::kFirstUpperRowCC + kDelugeRows) {
		if (message.data2 == 0) {
			out.toFirmware.push_back(kNextPadOff);
		}
		out.toFirmware.push_back(padByte(kMuteColumn, mapping::kFirstUpperRowCC + kDelugeRows - 1 - message.data1));
	}
	else if (auto encoder = type == kControlChange ? mapping::delugeEncoderFor(message.data1) : std::nullopt) {
		// Push 2 doc, Encoders: 7-bit two's complement, 1-63 right, 127-64 left
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		int& pending = encoderSteps_[int(*encoder)];
		if ((pending > 0 && steps < 0) || (pending < 0 && steps > 0)) {
			pending = 0; // A reversal drops the steps carried the other way
		}
		pending += steps;
		int const detents = pending / mapping::stepsPerDetent(message.data1);
		pending -= detents * mapping::stepsPerDetent(message.data1);
		if (detents != 0) {
			out.encoderTurns.push_back({*encoder, detents});
		}
	}
	else if (auto button = type == kControlChange ? mapping::delugeButtonFor(message.data1) : std::nullopt) {
		if (message.data2 == 0) {
			out.toFirmware.push_back(kNextPadOff);
		}
		out.toFirmware.push_back(buttonByte(*button));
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

MidiMessage Core::sidebarColorMessage(int x, int y) const {
	uint8_t const cc = x == kMuteColumn ? mapping::kFirstUpperRowCC + kDelugeRows - 1 - y : mapping::kFirstSceneCC + y;
	return {kControlChange, cc, sidebarColor_[x - kMainGridColumns][y]};
}

Output Core::fromFirmware(std::span<const uint8_t> bytes) {
	Output out;
	for (uint8_t byte : bytes) {
		message_.push_back(byte);
		uint8_t const first = message_[0];
		if (message_.size() < messageLength(first)) {
			continue;
		}
		if (first >= kSetColourForTwoColumns && first < kSetColourForTwoColumns + 9) {
			int const leftColumn = 2 * (first - kSetColourForTwoColumns);
			for (int i = 0; i < 2 * kDelugeRows; i++) {
				int const x = leftColumn + i / kDelugeRows;
				int const y = i % kDelugeRows;
				uint8_t const* rgb = &message_[1 + 3 * i];
				if (x >= kMainGridColumns) {
					sidebarColor_[x - kMainGridColumns][y] = mapping::paletteIndex(rgb[0], rgb[1], rgb[2]);
					out.toPush.push_back(sidebarColorMessage(x, y));
					continue;
				}
				padColor_[x][y] = mapping::paletteIndex(rgb[0], rgb[1], rgb[2]);
				if (x >= windowLeft_ && x < windowLeft_ + mapping::kPadColumns) {
					out.toPush.push_back(padColorMessage(x, y));
				}
			}
		}
		else if (first >= kSetLedOff && first < kSetLedOn + kLeds) {
			bool const on = first >= kSetLedOn;
			int const led = first - (on ? kSetLedOn : kSetLedOff);
			if (auto cc = mapping::pushButtonFor({led % kLedColumns, led / kLedColumns})) {
				out.toPush.push_back({kControlChange, *cc, on ? mapping::litValue(*cc) : mapping::kLedOff});
			}
		}
		else if (first == kSelectOled || first == kDeselectOled) {
			out.toFirmware.push_back(first);
		}
		message_.clear();
	}
	return out;
}

std::vector<uint8_t> displayFrame(std::span<const uint8_t, 768> oledImage) {
	// Push 2 display (spike 01's push2_display_test.py): 960x160, lines of 2048 bytes (1920 pixel bytes, 128 filler),
	// RGB565 little-endian, each line XORed with E7 F3 E7 FF repeating.
	constexpr int kWidth = 960;
	constexpr int kHeight = 160;
	constexpr size_t kLineBytes = 2048;
	constexpr uint8_t kMask[4] = {0xE7, 0xF3, 0xE7, 0xFF};
	// OLED: 128x48, 6 rows of 128 bytes, bit n of a byte the nth pixel down (Canvas::drawPixel()).
	constexpr int kOledWidth = 128;
	constexpr int kOledHeight = 48;
	constexpr int kLeft = (kWidth - kOledWidth * mapping::kOledScale) / 2;
	constexpr int kTop = (kHeight - kOledHeight * mapping::kOledScale) / 2;

	std::vector<uint8_t> frame(kHeight * kLineBytes, 0);
	for (int y = 0; y < kOledHeight; y++) {
		for (int x = 0; x < kOledWidth; x++) {
			if (!(oledImage[(y / 8) * kOledWidth + x] & (1 << (y % 8)))) {
				continue;
			}
			for (int dy = 0; dy < mapping::kOledScale; dy++) {
				for (int dx = 0; dx < mapping::kOledScale; dx++) {
					size_t const i = (kTop + y * mapping::kOledScale + dy) * kLineBytes
					                 + (kLeft + x * mapping::kOledScale + dx) * 2;
					frame[i] = 0xFF; // white
					frame[i + 1] = 0xFF;
				}
			}
		}
	}
	for (size_t i = 0; i < frame.size(); i++) {
		frame[i] ^= kMask[i % 4];
	}
	return frame;
}

} // namespace surface
