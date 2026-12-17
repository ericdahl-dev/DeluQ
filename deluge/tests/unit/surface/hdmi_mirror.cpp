#include "hdmi_mirror.h"
#include "push2_display.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace surface::hdmi {
namespace {
constexpr size_t kLineBytes = 2048;
constexpr uint8_t kMask[4] = {0xE7, 0xF3, 0xE7, 0xFF}; // displayFrame()'s, repeating from each line's start

// The status line's font: 5x7, each row's 5 bits leftmost first (bit 4 the left column). Characters not here are
// blank, space among them.
struct Glyph {
	char character;
	uint8_t rows[7];
};
constexpr Glyph kFont[] = {
    {'0', {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110}},
    {'1', {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}},
    {'2', {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111}},
    {'3', {0b11111, 0b00010, 0b00100, 0b00010, 0b00001, 0b10001, 0b01110}},
    {'4', {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010}},
    {'5', {0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110}},
    {'6', {0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110}},
    {'7', {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000}},
    {'8', {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110}},
    {'9', {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100}},
    {'A', {0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}},
    {'B', {0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110}},
    {'C', {0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110}},
    {'D', {0b11100, 0b10010, 0b10001, 0b10001, 0b10001, 0b10010, 0b11100}},
    {'E', {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111}},
    {'F', {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b10000}},
    {'G', {0b01110, 0b10001, 0b10000, 0b10111, 0b10001, 0b10001, 0b01111}},
    {'H', {0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}},
    {'I', {0b01110, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}},
    {'J', {0b00111, 0b00010, 0b00010, 0b00010, 0b00010, 0b10010, 0b01100}},
    {'K', {0b10001, 0b10010, 0b10100, 0b11000, 0b10100, 0b10010, 0b10001}},
    {'L', {0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111}},
    {'M', {0b10001, 0b11011, 0b10101, 0b10101, 0b10001, 0b10001, 0b10001}},
    {'N', {0b10001, 0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001}},
    {'O', {0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}},
    {'P', {0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000}},
    {'Q', {0b01110, 0b10001, 0b10001, 0b10001, 0b10101, 0b10010, 0b01101}},
    {'R', {0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001}},
    {'S', {0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110}},
    {'T', {0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100}},
    {'U', {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}},
    {'V', {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01010, 0b00100}},
    {'W', {0b10001, 0b10001, 0b10001, 0b10101, 0b10101, 0b10101, 0b01010}},
    {'X', {0b10001, 0b10001, 0b01010, 0b00100, 0b01010, 0b10001, 0b10001}},
    {'Y', {0b10001, 0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100}},
    {'Z', {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b11111}},
    {'.', {0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b01100, 0b01100}},
    {'%', {0b11000, 0b11001, 0b00010, 0b00100, 0b01000, 0b10011, 0b00011}},
    {'-', {0b00000, 0b00000, 0b00000, 0b11111, 0b00000, 0b00000, 0b00000}},
    {':', {0b00000, 0b01100, 0b01100, 0b00000, 0b01100, 0b01100, 0b00000}},
    {'/', {0b00000, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b00000}},
    // What names on the dashboard have besides.
    {'_', {0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b11111}},
    {'+', {0b00000, 0b00100, 0b00100, 0b11111, 0b00100, 0b00100, 0b00000}},
    {'#', {0b01010, 0b01010, 0b11111, 0b01010, 0b11111, 0b01010, 0b01010}},
    {'&', {0b01100, 0b10010, 0b10100, 0b01000, 0b10101, 0b10010, 0b01101}},
    {'\'', {0b01100, 0b00100, 0b01000, 0b00000, 0b00000, 0b00000, 0b00000}},
    {',', {0b00000, 0b00000, 0b00000, 0b00000, 0b01100, 0b00100, 0b01000}},
    {'!', {0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00000, 0b00100}},
    {'(', {0b00010, 0b00100, 0b01000, 0b01000, 0b01000, 0b00100, 0b00010}},
    {')', {0b01000, 0b00100, 0b00010, 0b00010, 0b00010, 0b00100, 0b01000}},
};

Glyph const* glyphFor(char c) {
	for (auto const& glyph : kFont) {
		if (glyph.character == c) {
			return &glyph;
		}
	}
	return nullptr;
}
} // namespace

std::vector<uint16_t> framePixels(std::span<uint8_t const> frame) {
	if (frame.size() != kDisplayFrameBytes) {
		return {};
	}
	std::vector<uint16_t> pixels(kFrameWidth * kFrameHeight);
	for (int y = 0; y < kFrameHeight; y++) {
		for (int x = 0; x < kFrameWidth; x++) {
			size_t const i = y * kLineBytes + x * 2;
			uint8_t const low = frame[i] ^ kMask[i % 4];
			uint8_t const high = frame[i + 1] ^ kMask[(i + 1) % 4];
			pixels[y * kFrameWidth + x] = uint16_t(low | high << 8);
		}
	}
	return pixels;
}

Layout layoutFor(int screenWidth, int screenHeight) {
	int const scale = std::max(1, screenWidth / kFrameWidth);
	int const textScale = std::max(1, screenWidth / (kCellWidth * kStatusColumns));
	int const line = kCellHeight * textScale;
	int const frameWidth = kFrameWidth * scale;
	int const frameHeight = kFrameHeight * scale;
	int const top = std::max(0, (screenHeight - (frameHeight + 2 * line)) / 2);
	int const shownWidth = std::min(frameWidth, screenWidth);
	int const shownHeight = std::clamp(screenHeight - top, 0, frameHeight);
	int const statusTop = std::min(top + frameHeight + line, screenHeight);
	return {
	    .scale = scale,
	    .frame = {(screenWidth - shownWidth) / 2, top, shownWidth, shownHeight},
	    .frameLeft = (frameWidth - shownWidth) / 2,
	    .frameTop = (frameHeight - shownHeight) / 2,
	    .status = {0, statusTop, screenWidth, std::min(line, screenHeight - statusTop)},
	    .textScale = textScale,
	};
}

void scaleFrame(std::span<uint16_t const> pixels, int scale, std::span<uint32_t> out, int stride) {
	if (pixels.size() != size_t(kFrameWidth * kFrameHeight) || scale < 1 || stride < kFrameWidth * scale
	    || out.size() < size_t((kFrameHeight * scale - 1) * stride + kFrameWidth * scale)) {
		return;
	}
	for (int y = 0; y < kFrameHeight; y++) {
		uint32_t* row = &out[size_t(y * scale) * stride];
		for (int x = 0; x < kFrameWidth; x++) {
			uint16_t const p = pixels[y * kFrameWidth + x];
			uint32_t const red = p & 0x1F;
			uint32_t const green = (p >> 5) & 0x3F;
			uint32_t const blue = p >> 11;
			uint32_t const rgb = (red << 3 | red >> 2) << 16 | (green << 2 | green >> 4) << 8 | (blue << 3 | blue >> 2);
			std::fill_n(row + x * scale, scale, rgb);
		}
		for (int dy = 1; dy < scale; dy++) {
			std::copy_n(row, kFrameWidth * scale, row + size_t(dy) * stride);
		}
	}
}

void drawBorder(Layout const& layout, std::span<uint32_t> screen, int stride) {
	constexpr uint32_t kBorderColor = 0x303030;
	Rect const& frame = layout.frame;
	int const rows = int(screen.size()) / stride;
	int const left = std::max(0, frame.x - 2);
	int const right = std::min(stride, frame.x + frame.width + 2);
	int const bottom = std::min(rows, frame.y + frame.height + 2);
	for (int y = std::max(0, frame.y - 2); y < bottom; y++) {
		std::fill_n(&screen[size_t(y) * stride + left], right - left, kBorderColor);
	}
	for (int y = frame.y; y < frame.y + frame.height; y++) {
		std::fill_n(&screen[size_t(y) * stride + frame.x], frame.width, 0u);
	}
}

void drawFrame(std::span<uint16_t const> pixels, Layout const& layout, std::vector<uint32_t>& scaled,
               std::span<uint32_t> screen, int stride) {
	int const width = kFrameWidth * layout.scale;
	scaled.resize(size_t(width) * kFrameHeight * layout.scale);
	scaleFrame(pixels, layout.scale, scaled, width);
	for (int row = 0; row < layout.frame.height; row++) {
		std::copy_n(&scaled[size_t(layout.frameTop + row) * width + layout.frameLeft], layout.frame.width,
		            &screen[size_t(layout.frame.y + row) * stride + layout.frame.x]);
	}
}

std::string statusLine(Readings const& readings) {
	char line[160];
	if (!readings.engineRunning) {
		std::snprintf(line, sizeof line, "ENGINE NOT RUNNING  BOARD CPU %.0f%%  HDMI %.1f FPS", readings.boardCpu, readings.fps);
		return line;
	}
	char out[24] = "SILENT";
	if (readings.outputPeak > 0) {
		std::snprintf(out, sizeof out, "%.1f DBFS", 20 * std::log10(readings.outputPeak / 2147483647.0));
	}
	std::snprintf(line, sizeof line, "AUDIO LOAD %.0f%%  BOARD CPU %.0f%%  UNDERRUNS %llu  OUT %s  HDMI %.1f FPS",
	              readings.audioLoad, readings.boardCpu, (unsigned long long)readings.underruns, out, readings.fps);
	return line;
}

bool hasGlyph(char c) {
	return glyphFor(c) != nullptr;
}

void drawText(std::string_view text, int scale, uint32_t color, std::span<uint32_t> out, int stride, int x, int y) {
	int const rows = int(out.size()) / stride;
	for (size_t i = 0; i < text.size(); i++) {
		Glyph const* glyph = glyphFor(text[i]);
		if (glyph == nullptr) {
			continue;
		}
		int const left = x + int(i) * kCellWidth * scale;
		for (int row = 0; row < 7; row++) {
			for (int column = 0; column < 5; column++) {
				if (!(glyph->rows[row] & (0x10 >> column))) {
					continue;
				}
				for (int dy = 0; dy < scale; dy++) {
					int const py = y + row * scale + dy;
					for (int dx = 0; dx < scale; dx++) {
						int const px = left + column * scale + dx;
						if (px >= 0 && px < stride && py >= 0 && py < rows) {
							out[size_t(py) * stride + px] = color;
						}
					}
				}
			}
		}
	}
}

std::optional<CpuTimes> boardCpuTimes(std::string_view procStat) {
	if (!procStat.starts_with("cpu ")) {
		return std::nullopt;
	}
	std::string const line(procStat.substr(0, procStat.find('\n')));
	unsigned long long field[8] = {};
	if (std::sscanf(line.c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &field[0], &field[1], &field[2],
	                &field[3], &field[4], &field[5], &field[6], &field[7])
	    < 4) {
		return std::nullopt;
	}
	uint64_t total = 0;
	for (auto const ticks : field) {
		total += ticks;
	}
	return CpuTimes{.busy = total - field[3] - field[4], .total = total};
}

} // namespace surface::hdmi
