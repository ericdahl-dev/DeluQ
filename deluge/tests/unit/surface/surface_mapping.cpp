#include "surface_mapping.h"
#include "surface_core.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>

namespace surface::mapping {

namespace {
/// The palette cube's levels a channel (delugeEntryColor(), paletteIndex()).
constexpr uint8_t kLevels[4] = {0, 40, 120, 255};

struct ButtonPair {
	uint8_t cc; ///< Push 2 button (Push 2 doc, MIDI Implementation Chart)
	DelugeButton deluge;
};
/// Push 2 buttons for the Deluge's front-panel buttons and encoder pushes. Deluge coordinates from
/// definitions_cxx.hpp. The lower-row buttons under track encoders 1, 2, 7 and 8 push the Deluge encoders those
/// encoders turn; master pushes select, metronome (next to the tempo encoder) pushes tempo.
constexpr ButtonPair kButtons[] = {
    {85, {8, 3}},  // play -> PLAY
    {86, {8, 2}},  // record -> RECORD
    {49, {8, 0}},  // shift -> SHIFT
    {51, {3, 1}},  // session -> SESSION_VIEW (song)
    {113, {3, 2}}, // clip -> CLIP_VIEW
    {50, {3, 3}},  // note -> KEYBOARD
    {119, {7, 1}}, // undo -> BACK (the Deluge's back is its undo)
    {111, {6, 1}}, // browse -> LOAD
    {87, {6, 3}},  // new -> SAVE
    {58, {6, 0}},  // scale -> SCALE_MODE
    {31, {6, 2}},  // layout -> CROSS_SCREEN_EDIT
    {3, {7, 3}},   // tap tempo -> TAP_TEMPO
    {89, {7, 0}},  // automate -> LEARN
    {116, {7, 2}}, // quantize -> SYNC_SCALING
    {56, {8, 1}},  // repeat -> TRIPLETS
    {110, {3, 0}}, // device -> AFFECT_ENTIRE
    {22, {5, 0}},  // track 3 below display -> SYNTH
    {23, {5, 1}},  // track 4 below display -> KIT
    {24, {5, 2}},  // track 5 below display -> MIDI
    {25, {5, 3}},  // track 6 below display -> CV
    {20, {0, 3}},  // track 1 below display -> MOD_ENCODER_1 push (upper gold knob)
    {21, {0, 2}},  // track 2 below display -> MOD_ENCODER_0 push (lower gold knob)
    {26, {0, 1}},  // track 7 below display -> X_ENC push (horizontal)
    {27, {0, 0}},  // track 8 below display -> Y_ENC push (vertical)
    {28, {4, 3}},  // master -> SELECT_ENC push
    {9, {4, 1}},   // metronome -> TEMPO_ENC push
};

/// kButtons' CCs, for walking them without a lookup each.
constexpr auto kButtonCCs = [] {
	std::array<uint8_t, std::size(kButtons)> ccs{};
	for (size_t i = 0; i < ccs.size(); i++) {
		ccs[i] = kButtons[i].cc;
	}
	return ccs;
}();

struct LitColor {
	uint8_t cc;    ///< A Push 2 button with an RGB LED (Push 2 doc, MIDI Mapping figure)
	uint8_t index; ///< Its lit color, a stock RGB entry the doc lists as kept (Default Color Palettes)
};
/// The RGB buttons in kButtons; the rest of kButtons are white buttons.
constexpr LitColor kLitColors[] = {
    {85, 126}, // play: green
    {86, 127}, // record: red
    {89, 122}, // automate: white
    {20, 122}, // track 1-8 below display: white
    {21, 122}, {22, 122}, {23, 122}, {24, 122}, {25, 122}, {26, 122}, {27, 122},
};

struct DimColor {
	uint8_t cc;       ///< One of kLitColors' RGB buttons
	uint8_t cube;     ///< Its dim once DeluQ's colors are in the palette: a cube entry, 16 r + 4 g + b by level
	uint8_t stock;    ///< Its dim before then: a stock entry (Push 2 doc, Default Color Palettes)
};
/// The RGB buttons' dims (docs/ux/push-button-leds.md section 2): Play and Record in their own hue, 40 of 255, once the
/// cube is set; the white-lit ones stock 123 (64, 64, 64), right from the first message.
constexpr DimColor kDimColors[] = {
    {85, 4, 123},  // play: 0, 40, 0
    {86, 16, 123}, // record: 40, 0, 0
    {89, 123, 123}, // automate: light gray
    {20, 123, 123}, // track 1-8 below display: light gray
    {21, 123, 123}, {22, 123, 123}, {23, 123, 123}, {24, 123, 123}, {25, 123, 123}, {26, 123, 123}, {27, 123, 123},
};

/// The Push 2 buttons for Deluge buttons with no LED (docs/ux/push-button-leds.md section 3.1): lower row 1, 2, 7 and
/// 8 (the gold knobs' and X and Y encoders' pushes), Master (select's) and Metronome (tempo's).
constexpr uint8_t kLitWhileHeld[] = {20, 21, 26, 27, 28, 9};

struct EncoderPair {
	uint8_t cc; ///< Push 2 encoder (Push 2 doc, MIDI Implementation Chart)
	DelugeEncoder deluge;
	int stepsPerDetent;
};
/// Push 2 doc, Encoders: "The total step count sent for a 360° turn is approx. 210, except for the detented tempo
/// encoder, where one turn is 18 steps." So the smooth encoders (track and master) give one Deluge detent per 8 steps,
/// about 26 a turn; the tempo encoder's steps are already detents, one each.
constexpr int kSmoothStepsPerDetent = 8;

/// Push 2 encoders for the Deluge's: the two gold knobs on track encoders 1 and 2, horizontal and vertical on 7 and
/// 8, select on master, tempo on tempo. Swing and track encoders 3-6 turn nothing.
constexpr EncoderPair kEncoders[] = {
    {71, DelugeEncoder::MOD_1, kSmoothStepsPerDetent},    // track 1 -> upper gold knob
    {72, DelugeEncoder::MOD_0, kSmoothStepsPerDetent},    // track 2 -> lower gold knob
    {77, DelugeEncoder::SCROLL_X, kSmoothStepsPerDetent}, // track 7 -> horizontal
    {78, DelugeEncoder::SCROLL_Y, kSmoothStepsPerDetent}, // track 8 -> vertical
    {79, DelugeEncoder::SELECT, kSmoothStepsPerDetent},   // master -> select
    {14, DelugeEncoder::TEMPO, 1},                        // tempo -> tempo
};
} // namespace

std::optional<DelugeEncoder> delugeEncoderFor(uint8_t cc) {
	for (auto const& e : kEncoders) {
		if (e.cc == cc) {
			return e.deluge;
		}
	}
	return std::nullopt;
}

uint8_t litValue(uint8_t cc) {
	for (auto const& l : kLitColors) {
		if (l.cc == cc) {
			return l.index;
		}
	}
	return kLedOn;
}

uint8_t dimValue(uint8_t cc, bool cubeColors) {
	for (auto const& d : kDimColors) {
		if (d.cc == cc) {
			return cubeColors ? d.cube : d.stock;
		}
	}
	return kLedDim;
}

bool litWhileHeld(uint8_t cc) {
	return std::ranges::find(kLitWhileHeld, cc) != std::end(kLitWhileHeld);
}

int stepsPerDetent(uint8_t cc) {
	for (auto const& e : kEncoders) {
		if (e.cc == cc) {
			return e.stepsPerDetent;
		}
	}
	return 1;
}

uint8_t sidebarCC(SidebarPad pad) {
	constexpr int kRows = 8;
	return pad.x == kMuteColumn ? kFirstUpperRowCC + kRows - 1 - pad.y : kFirstSceneCC + pad.y;
}

std::optional<SidebarPad> sidebarPadFor(uint8_t cc) {
	constexpr int kRows = 8;
	if (cc >= kFirstSceneCC && cc < kFirstSceneCC + kRows) {
		return SidebarPad{kAuditionColumn, cc - kFirstSceneCC};
	}
	if (cc >= kFirstUpperRowCC && cc < kFirstUpperRowCC + kRows) {
		return SidebarPad{kMuteColumn, kFirstUpperRowCC + kRows - 1 - cc};
	}
	return std::nullopt;
}

std::optional<DelugeButton> delugeButtonFor(uint8_t cc) {
	for (auto const& b : kButtons) {
		if (b.cc == cc) {
			return b.deluge;
		}
	}
	return std::nullopt;
}

std::span<uint8_t const> delugeButtonCCs() {
	return kButtonCCs;
}

std::optional<uint8_t> pushButtonFor(DelugeButton button) {
	for (auto const& b : kButtons) {
		if (b.deluge.x == button.x && b.deluge.y == button.y) {
			return b.cc;
		}
	}
	return std::nullopt;
}

Rgb delugeEntryColor(uint8_t entry) {
	return {kLevels[entry / 16 % 4], kLevels[entry / 4 % 4], kLevels[entry % 4]};
}

uint8_t paletteIndex(uint8_t r, uint8_t g, uint8_t b) {
	// The nearest level; halfway between two (20, 80) goes to the brighter one.
	auto level = [](uint8_t c) {
		int nearest = 0;
		for (int i = 1; i < 4; i++) {
			if (std::abs(c - kLevels[i]) <= std::abs(c - kLevels[nearest])) {
				nearest = i;
			}
		}
		return nearest;
	};
	return 16 * level(r) + 4 * level(g) + level(b);
}

} // namespace surface::mapping
