#include "push2_frame.h"
#include "surface_mapping.h"
#include <algorithm>

namespace surface {
namespace {
constexpr int kOledWidth = 128;
constexpr int kOledHeight = 48;
constexpr int kScale = mapping::kOledScale;
constexpr size_t kLeftBytes = (kDisplayWidth - kOledWidth * kScale) / 2 * 2; // where the OLED starts in a line
constexpr int kTop = (kDisplayHeight - kOledHeight * kScale) / 2;
constexpr size_t kDrawnBytes = kOledWidth * kScale * 2; // the OLED's part of a line
} // namespace

namespace {
void clear(std::vector<uint8_t>& bytes) {
	for (size_t i = 0; i < bytes.size(); i++) {
		bytes[i] = kDisplayMask[i % 4]; // black, masked
	}
}
} // namespace

DisplayFrame::DisplayFrame() : bytes_(kDisplayFrameBytes) {
	clear(bytes_);
}

void DisplayFrame::draw(OledImage oledImage) {
	if (picture_) {
		clear(bytes_);
		picture_ = false;
	}
	for (int y = 0; y < kOledHeight; y++) {
		auto const line = bytes_.begin() + (kTop + y * kScale) * kDisplayLineBytes + kLeftBytes;
		for (size_t i = 0; i < kDrawnBytes; i++) {
			size_t const x = i / (2 * kScale);
			bool const lit = oledImage[(y / 8) * kOledWidth + x] & (1 << (y % 8));
			line[i] = (lit ? 0xFF : 0x00) ^ kDisplayMask[(kLeftBytes + i) % 4];
		}
		for (int copy = 1; copy < kScale; copy++) {
			std::copy_n(line, kDrawnBytes, line + copy * kDisplayLineBytes);
		}
	}
}

void DisplayFrame::draw(std::span<uint16_t const, size_t(kDisplayWidth) * kDisplayHeight> rgb565) {
	for (int y = 0; y < kDisplayHeight; y++) {
		uint8_t* const line = bytes_.data() + y * kDisplayLineBytes;
		uint16_t const* const row = rgb565.data() + size_t(y) * kDisplayWidth;
		for (int x = 0; x < kDisplayWidth; x++) {
			uint16_t const c = row[x];
			uint16_t const wire = uint16_t((c & 0x1F) << 11 | (c & 0x07E0) | c >> 11);
			line[2 * x] = uint8_t(wire) ^ kDisplayMask[(2 * x) % 4];
			line[2 * x + 1] = uint8_t(wire >> 8) ^ kDisplayMask[(2 * x + 1) % 4];
		}
	}
	picture_ = true;
}

std::vector<uint8_t> displayFrame(OledImage oledImage) {
	DisplayFrame frame;
	frame.draw(oledImage);
	auto const bytes = frame.bytes();
	return {bytes.begin(), bytes.end()};
}

} // namespace surface
