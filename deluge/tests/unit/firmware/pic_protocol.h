// The PIC link's framing: which bytes the firmware sends the PIC (pic.h, PIC::Message) start a message, and how long
// each message is. Shared by the serial ports module, which plays the PIC chip (serial_ports.cpp), and the surface
// core, which turns the messages into Push 2 MIDI (../surface/surface_core.cpp). No firmware headers: the surface core
// builds without the firmware.
#pragma once
#include <cstddef>
#include <cstdint>

namespace pic_protocol {

constexpr int kRows = 8; ///< The main grid's rows (kDisplayHeight)

/// Messages from the firmware (pic.h PIC::Message)
constexpr uint8_t kSetColourForTwoColumns = 1; ///< + the column pair (0-7 main grid, 8 sidebar), then 16 R G B
constexpr size_t kTwoColumnsLength = 1 + 2 * kRows * 3;
constexpr uint8_t kSetLedOff = 152; ///< + LED index (x + 9 * y)
constexpr uint8_t kSetLedOn = 188;  ///< + LED index
constexpr uint8_t kRequestFirmwareVersion = 245;
constexpr uint8_t kSelectOled = 248;
constexpr uint8_t kDeselectOled = 249;

/// Responses to the firmware (pic.h PIC::Response)
constexpr uint8_t kFirmwareVersionNext = 245; ///< The next byte is the version, with kOledPresent
constexpr uint8_t kOledPresent = 128;         ///< The version byte's top bit: an OLED is fitted
constexpr uint8_t kPadsEnd = 2 * 9 * kRows;   ///< Bytes below it are pads (Pad::isPad()), from it on buttons
constexpr uint8_t kButtonsEnd = 180;          ///< Bytes from kPadsEnd below it are buttons (PIC::kPadAndButtonMessagesEnd)
constexpr uint8_t kNextPadOff = 252;          ///< The next pad or button byte is a release
constexpr uint8_t kNoPresses = 254;           ///< No pad or button is held: the firmware lets go of any it has
constexpr uint8_t kUnknownBreak = 253;        ///< Ends start-up's read of the PIC's answers (deluge.cpp)

/// The whole length of the PIC message that starts with this byte, its arguments included: the firmware's sends in
/// pic.h (PIC::Message) and their callers. A byte that's a message alone, or isn't one, is 1.
constexpr size_t messageLength(uint8_t first) {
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
	if (first >= 228 && first < 228 + kRows) {
		return 4; // SET_SCROLL_ROW + row, one color
	}
	// Alone: SET_FLASH_COLOR + index (10-17), RESEND_BUTTON_STATES (22), SET_PAD_FLASHING + pad (24-151), SET_LED_OFF /
	// SET_LED_ON + LED (152-223), the horizontal scrolls (236-239), DONE_SENDING_ROWS (240),
	// REQUEST_FIRMWARE_VERSION (245), ENABLE_OLED (247), SELECT_OLED / DESELECT_OLED (248, 249), SET_DC_LOW / HIGH
	// (250, 251).
	return 1;
}

/// Follows the firmware's bytes to the PIC, a byte at a time, and says which start a message.
class Framer {
public:
	/// Whether this byte starts a message (otherwise it's an argument of the one before).
	constexpr bool startsMessage(uint8_t byte) {
		if (remaining_ > 0) {
			remaining_--;
			return false;
		}
		remaining_ = messageLength(byte) - 1;
		return true;
	}

private:
	size_t remaining_ = 0;
};

} // namespace pic_protocol
