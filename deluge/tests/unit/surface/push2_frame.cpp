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

DisplayFrame::DisplayFrame() : bytes_(kDisplayFrameBytes) {
	for (size_t i = 0; i < bytes_.size(); i++) {
		bytes_[i] = kDisplayMask[i % 4]; // black, masked
	}
}

void DisplayFrame::draw(OledImage oledImage) {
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

std::vector<uint8_t> displayFrame(OledImage oledImage) {
	DisplayFrame frame;
	frame.draw(oledImage);
	auto const bytes = frame.bytes();
	return {bytes.begin(), bytes.end()};
}

} // namespace surface
