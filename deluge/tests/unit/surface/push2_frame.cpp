#include "push2_frame.h"
#include "surface_mapping.h"
#include <algorithm>
#include <bit>
#include <cstring>

namespace surface {

void drawOled(OledImage oled, std::span<uint16_t, kPicturePixels> pixels) {
	constexpr int kWidth = 128, kHeight = 48, kScale = mapping::kOledScale;
	constexpr int kLeft = (kDisplayWidth - kWidth * kScale) / 2, kTop = (kDisplayHeight - kHeight * kScale) / 2;
	std::ranges::fill(pixels, 0);
	for (int y = 0; y < kHeight; y++) {
		auto const line = pixels.begin() + (kTop + y * kScale) * kDisplayWidth + kLeft;
		for (int x = 0; x < kWidth; x++) {
			if (oled[(y / 8) * kWidth + x] & (1 << (y % 8))) {
				std::fill_n(line + x * kScale, kScale, 0xFFFF);
			}
		}
		for (int copy = 1; copy < kScale; copy++) {
			std::copy_n(line, kWidth * kScale, line + copy * kDisplayWidth);
		}
	}
}

DisplayFrame::DisplayFrame() : bytes_(kDisplayFrameBytes) {
	for (size_t i = 0; i < bytes_.size(); i++) {
		bytes_[i] = kDisplayMask[i % 4]; // black, masked
	}
}

void DisplayFrame::draw(Picture picture) {
	// Two pixels at a time, which the mask's four bytes cover: every OLED image and page goes through here.
	static_assert(std::endian::native == std::endian::little);
	uint32_t mask;
	std::memcpy(&mask, kDisplayMask, sizeof mask);
	for (int y = 0; y < kDisplayHeight; y++) {
		uint8_t* const line = bytes_.data() + y * kDisplayLineBytes;
		uint16_t const* const row = picture.data() + size_t(y) * kDisplayWidth;
		for (int x = 0; x < kDisplayWidth; x += 2) {
			uint32_t two;
			std::memcpy(&two, row + x, sizeof two);
			two = (two & 0x001F001F) << 11 | (two & 0x07E007E0) | (two >> 11 & 0x001F001F);
			two ^= mask;
			std::memcpy(line + 2 * x, &two, sizeof two);
		}
	}
}

} // namespace surface
