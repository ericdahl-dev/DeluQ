#include "touch_strip.h"
#include <algorithm>
#include <iterator>

namespace surface {

namespace {
/// Push 2 sysex (Push 2 doc, General Sysex Format): F0, Ableton's ID 00 21 1D, device 01, model 01, then command ID
constexpr uint8_t kSysexHeader[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01};
constexpr uint8_t kEndOfSysex = 0xF7;
constexpr uint8_t kSetConfiguration = 0x17; ///< + the configuration flags
constexpr uint8_t kSetLeds = 0x19;          ///< + 16 bytes, two LEDs a byte
constexpr uint8_t kLit = 7;                 ///< The touch strip palette's full white (Push 2 doc, Default Color Palettes)

std::vector<uint8_t> sysex(std::initializer_list<uint8_t> idAndArguments) {
	std::vector<uint8_t> bytes(std::begin(kSysexHeader), std::end(kSysexHeader));
	bytes.insert(bytes.end(), idAndArguments);
	bytes.push_back(kEndOfSysex);
	return bytes;
}
} // namespace

std::vector<uint8_t> TouchStrip::ledsSysex(std::array<uint8_t, kLeds> const& leds) {
	std::vector<uint8_t> bytes(std::begin(kSysexHeader), std::end(kSysexHeader));
	bytes.push_back(kSetLeds);
	for (int k = 0; k < 16; k++) {
		uint8_t const upper = 2 * k + 1 < kLeds ? leds[2 * k + 1] & 7 : 0;
		bytes.push_back(uint8_t((leds[2 * k] & 7) | upper << 3));
	}
	bytes.push_back(kEndOfSysex);
	return bytes;
}

TouchStrip::Effect TouchStrip::start(bool noteView) {
	Effect out;
	noteView_ = noteView;
	touched_ = false;
	anchor_.reset();
	mode(out);
	return out;
}

TouchStrip::Effect TouchStrip::stop() {
	Effect out;
	center(out);
	touched_ = false;
	anchor_.reset();
	out.sysex.push_back(sysex({kSetConfiguration, kBendConfig}));
	return out;
}

TouchStrip::Effect TouchStrip::touched(bool on) {
	Effect out;
	touched_ = on;
	anchor_.reset(); // The first position after a touch is where the swipe starts, not a move
	if (!on) {
		center(out);
	}
	return out;
}

TouchStrip::Effect TouchStrip::moved(int position) {
	Effect out;
	if (!touched_) {
		return out;
	}
	if (noteView_) {
		out.bend = position;
		bending_ = true;
		return out;
	}
	if (!anchor_) {
		anchor_ = position;
		return out;
	}
	int const rows = (position - *anchor_) / kEighth; // Toward zero: a part of an eighth either way is no row yet
	out.rows = place_ ? std::clamp(rows, -place_->below, place_->above) : rows;
	// Past the last row the swipe starts again where the finger is, so a swipe back scrolls at its first eighth
	*anchor_ = out.rows == rows ? *anchor_ + rows * kEighth : position;
	if (place_ && out.rows != 0) {
		place_->below += out.rows;
		place_->above -= out.rows;
		showPlace(out);
	}
	return out;
}

TouchStrip::Effect TouchStrip::view(bool noteView) {
	Effect out;
	if (noteView == noteView_) {
		return out;
	}
	noteView_ = noteView;
	center(out);
	touched_ = false; // The finger still down counts again once lifted and put down
	anchor_.reset();
	mode(out);
	return out;
}

TouchStrip::Effect TouchStrip::place(std::optional<RowPlace> place) {
	Effect out;
	place_ = place;
	showPlace(out);
	return out;
}

void TouchStrip::center(Effect& out) {
	if (bending_) {
		out.bend = touch_strip_command::kCenter;
		bending_ = false;
	}
}

void TouchStrip::mode(Effect& out) {
	out.sysex.push_back(sysex({kSetConfiguration, noteView_ ? kBendConfig : kScrollConfig}));
	pointSent_ = kNotSent;
	showPlace(out);
}

void TouchStrip::showPlace(Effect& out) {
	if (noteView_) {
		return; // The Push 2 lights the strip itself
	}
	int point = -1;
	if (place_) {
		int const rows = place_->below + place_->above;
		point = rows > 0 ? (place_->below * (kLeds - 1) + rows / 2) / rows : 0;
	}
	if (point == pointSent_) {
		return;
	}
	std::array<uint8_t, kLeds> leds{};
	if (point >= 0) {
		leds[point] = kLit;
	}
	out.sysex.push_back(ledsSysex(leds));
	pointSent_ = point;
}

} // namespace surface
