// The bytes the Push 2's display gets for three OLED images, pinned: hashes computed from the documented format by
// display_pin.py, never from this code's output. For the tests of whatever sends display frames.
#pragma once
#include "push2_display.h"
#include <array>
#include <cstdint>
#include <mutex>
#include <span>
#include <vector>

namespace display_pin {

using Image = std::array<uint8_t, 768>;

/// FNV-1a, 64 bits.
inline uint64_t hash(std::span<uint8_t const> bytes, uint64_t h = 0xCBF29CE484222325) {
	for (uint8_t const byte : bytes) {
		h = (h ^ byte) * 0x100000001B3;
	}
	return h;
}

inline Image filled(uint8_t value) {
	Image image;
	image.fill(value);
	return image;
}
/// Knuth's MMIX generator from seed 1, each state's top byte: like nothing it could be flipped or shifted into.
inline Image noise() {
	Image image;
	uint64_t state = 1;
	for (auto& byte : image) {
		state = state * 6364136223846793005u + 1442695040888963407u;
		byte = static_cast<uint8_t>(state >> 56);
	}
	return image;
}

/// An OLED image as the picture the display shows for it.
struct OledPicture {
	explicit OledPicture(Image const& image) : pixels(surface::kPicturePixels) {
		surface::drawOled(image, std::span<uint16_t, surface::kPicturePixels>(pixels.data(), pixels.size()));
	}
	operator surface::Picture() const { return surface::Picture(pixels.data(), pixels.size()); }
	std::vector<uint16_t> pixels;
};
/// The bytes of the frame that shows a picture.
inline std::vector<uint8_t> frameOf(surface::Picture picture) {
	surface::DisplayFrame frame;
	frame.draw(picture);
	return {frame.bytes().begin(), frame.bytes().end()};
}

struct Pin {
	char const* name;
	Image image;
	uint64_t wire;   ///< The header and the frame, as they go to the display
	uint64_t pixels; ///< The frame's 960x160 RGB565 pixels, little-endian, as the HDMI mirror shows them
};
inline std::array<Pin, 3> pins() {
	return {{{"blank", filled(0x00), 0xE8072ECC408091A4, 0x156ED4086987E325},
	         {"full", filled(0xFF), 0x3A60BA218BCA11A4, 0xDCF4D105483B1325},
	         {"noise", noise(), 0x683F904A2763B5F6, 0x33746455132279DB}}};
}

/// A display that keeps the hash of each whole frame sent to it, the header and 20 chunks of 16 KB, and counts every
/// transfer that isn't in its place. Written to from one thread, read from any.
class HashingSink : public surface::DisplaySink {
public:
	bool write(std::span<uint8_t const> transfer) override {
		std::lock_guard lock(mutex_);
		if (transfer.size() != (next_ == 0 ? 16u : 16384u)) {
			misplaced_++;
			return true;
		}
		hash_ = next_ == 0 ? hash(transfer) : hash(transfer, hash_);
		if (++next_ == 21) {
			frames_.push_back(hash_);
			next_ = 0;
		}
		return true;
	}
	std::vector<uint64_t> frames() const {
		std::lock_guard lock(mutex_);
		return frames_;
	}
	int misplaced() const {
		std::lock_guard lock(mutex_);
		return misplaced_;
	}

private:
	mutable std::mutex mutex_;
	std::vector<uint64_t> frames_;
	uint64_t hash_ = 0;
	int next_ = 0; ///< The transfer of the frame expected next: 0 the header, then 1 to 20
	int misplaced_ = 0;
};

} // namespace display_pin
