// A Push 2 display frame, the one place its format is written: 960x160 pixels, RGB565 little-endian, in 160 lines of
// 2048 bytes (1920 pixel bytes, 128 filler), each XORed with the mask E7 F3 E7 FF repeating (Ableton's "Push 2 MIDI and
// Display Interface Manual", Display Interface Protocol; spike 01's push2_display_test.py). What the Push screen sends
// (push_screen.h) and what the HDMI mirror is given (display_out.h). Pure, no I/O.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace surface {

constexpr int kDisplayWidth = 960;
constexpr int kDisplayHeight = 160;
constexpr size_t kDisplayLineBytes = 2048;
constexpr size_t kDisplayFrameBytes = kDisplayHeight * kDisplayLineBytes;
constexpr uint8_t kDisplayMask[4] = {0xE7, 0xF3, 0xE7, 0xFF};

/// An OLED image as the firmware queues it: 128x48, 6 rows of 128 bytes, bit n of a byte the nth pixel down
/// (Canvas::drawPixel()).
using OledImage = std::span<uint8_t const, 768>;

/// One frame's bytes, the mask applied, black until drawn on. Its buffer is allocated once: keep it and draw each image
/// on it.
class DisplayFrame {
public:
	DisplayFrame();
	/// The OLED image white on black, scaled up (mapping::kOledScale) and centered, in place of the last one.
	void draw(OledImage oledImage);
	/// A whole picture, 960x160 RGB565 (red in the top 5 bits) row by row, in place of the last one: the Mix page's
	/// (push_mix_page.h). The display's own order has red in the bottom 5 bits; this swaps them.
	void draw(std::span<uint16_t const, size_t(kDisplayWidth) * kDisplayHeight> rgb565);
	std::span<uint8_t const, kDisplayFrameBytes> bytes() const {
		return std::span<uint8_t const, kDisplayFrameBytes>(bytes_);
	}

private:
	std::vector<uint8_t> bytes_; ///< Always kDisplayFrameBytes
	bool picture_ = false;       ///< Whether a whole picture was drawn last: an OLED image then clears it first
};

/// The bytes of a new frame with this OLED image drawn on it.
std::vector<uint8_t> displayFrame(OledImage oledImage);

} // namespace surface
