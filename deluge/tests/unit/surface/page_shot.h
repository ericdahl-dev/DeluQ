// For the programs that draw a Push page's design cases into image files (MixPageShot, DevicePageShot) and the tests that
// compare them: a picture as RGB bytes and as a PPM file, and an OLED image to dock.
#pragma once
#include "font5x7.h"
#include "push_page.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace surface::page_shot {

/// A 960x160 RGB565 picture as RGB bytes.
inline std::vector<uint8_t> rgbBytes(std::vector<uint16_t> const& pixels) {
	std::vector<uint8_t> out;
	out.reserve(pixels.size() * 3);
	for (uint16_t const pixel : pixels) {
		push_page::Rgb const c = push_page::rgbOf(pixel);
		out.push_back(uint8_t(c.r));
		out.push_back(uint8_t(c.g));
		out.push_back(uint8_t(c.b));
	}
	return out;
}

/// zlib's CRC-32, as the reference's checksums are made.
inline uint32_t crc32(uint8_t const* data, size_t size) {
	uint32_t crc = ~0u;
	for (size_t i = 0; i < size; i++) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; bit++) {
			crc = crc & 1 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
		}
	}
	return ~crc;
}

inline bool writePpm(std::string const& path, std::vector<uint16_t> const& pixels) {
	std::FILE* f = std::fopen(path.c_str(), "wb");
	if (f == nullptr) {
		std::perror(path.c_str());
		return false;
	}
	std::vector<uint8_t> const rgb = rgbBytes(pixels);
	std::fprintf(f, "P6\n960 160\n255\n");
	std::fwrite(rgb.data(), 1, rgb.size(), f);
	return std::fclose(f) == 0;
}

/// An OLED image with the designs' stand-in words: SWING over 50.
inline std::array<uint8_t, 768> swing() {
	std::array<uint8_t, 768> oled{};
	auto plot = [&](int x, int y) {
		if (x >= 0 && x < 128 && y >= 0 && y < 48) {
			oled[(y / 8) * 128 + x] |= uint8_t(1 << (y % 8));
		}
	};
	font::draw("SWING", 1, (128 - font::width(5, 1)) / 2, 6, plot);
	font::draw("50", 2, (128 - font::width(2, 2)) / 2, 20, plot);
	return oled;
}

} // namespace surface::page_shot
