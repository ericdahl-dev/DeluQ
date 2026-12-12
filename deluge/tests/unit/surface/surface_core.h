// The Push 2 surface adapter's core: the Push 2 standing in for the Deluge's PIC chip and OLED. Pure, no I/O: Push 2
// MIDI in becomes the PIC bytes the firmware reads; the PIC bytes the firmware sends become Push 2 MIDI. The I/O that
// moves these bytes to and from the devices is not here.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace surface {

/// One three-byte MIDI message (note on/off, control change).
struct MidiMessage {
	uint8_t status;
	uint8_t data1;
	uint8_t data2;
	bool operator==(const MidiMessage&) const = default;
};

/// The Deluge's encoders (hid/encoders.h). They are read from GPIO pins, not the PIC link.
enum class DelugeEncoder { SCROLL_Y, SCROLL_X, TEMPO, SELECT, MOD_0, MOD_1 };
constexpr int kDelugeEncoders = 6; ///< How many DelugeEncoder values there are
static_assert(int(DelugeEncoder::MOD_1) == kDelugeEncoders - 1, "kDelugeEncoders must count DelugeEncoder");

/// Detents to turn a Deluge encoder by: positive clockwise.
struct EncoderTurn {
	DelugeEncoder encoder;
	int detents;
	bool operator==(const EncoderTurn&) const = default;
};

/// What the core asks to be sent on.
struct Output {
	std::vector<uint8_t> toFirmware;  ///< Bytes for the firmware to read, as from the PIC
	std::vector<MidiMessage> toPush;  ///< Messages for the Push 2
	std::vector<EncoderTurn> encoderTurns; ///< For the Deluge's encoder pins
	std::vector<std::vector<uint8_t>> sysexToPush; ///< Whole sysex messages for the Push 2, F0 to F7, in order
};

class Core {
public:
	Core();

	/// When the Push 2 is (re)initialized (opened at boot or after being plugged back in): starts setting its palette to
	/// the Deluge's colors and resends the remembered sidebar colors.
	Output start();

	/// At a clean exit: puts back the palette entries start() changed.
	Output stop();

	/// A message from the Push 2.
	Output fromPush(MidiMessage message);

	/// A whole sysex message from the Push 2, F0 to F7.
	Output fromPushSysex(std::span<const uint8_t> message);

	/// Bytes the firmware sent to the PIC, in order; a message may be split across calls.
	Output fromFirmware(std::span<const uint8_t> bytes);

private:
	/// The Push 2 pad color for main-grid pad (x, y), which must be in the window.
	MidiMessage padColorMessage(int x, int y) const;
	/// The Push 2 button color message for sidebar pad (x, y): x 16 (mute) on the upper row, x 17 (audition) on the
	/// scene buttons.
	MidiMessage sidebarColorMessage(int x, int y) const;
	/// Sets entries 1-63 to the Deluge colors, keeping the white values read, then reapplies the palette.
	void setDelugePalette(Output& out);

	int windowLeft_ = 0; ///< The main-grid column shown in the Push 2's leftmost pad column
	uint8_t pressedPadByte_[64]; ///< The PIC byte each held Push 2 pad (note - 36) pressed, or none
	uint8_t padColor_[16][8]{};   ///< Last palette index of each main-grid pad, [x][y]
	uint8_t sidebarColor_[2][8]{}; ///< Last palette index of each sidebar pad, [x - 16][y]
	std::vector<uint8_t> message_; ///< The firmware's message being received
	uint8_t savedEntry_[64][8]{};  ///< Each palette entry as read before it was changed: r g b w, LSB and high bit each
	int encoderSteps_[kDelugeEncoders]{}; ///< Steps of each Deluge encoder not yet a detent, by DelugeEncoder
	uint8_t expectedEntry_ = 0;    ///< The palette entry whose reply is awaited, or 0 for none
	bool paletteRead_ = false;     ///< Whether every entry has been read, so savedEntry_ is complete
	bool paletteSet_ = false;      ///< Whether start() has changed the palette, so stop() has entries to put back
};

/// The Push 2 display frame for an OLED image (128x48, 768 bytes as the firmware queues it): the 160 lines of 2048
/// bytes sent after the frame header, mask applied.
std::vector<uint8_t> displayFrame(std::span<const uint8_t, 768> oledImage);

} // namespace surface
