#include "push_device_page.h"
#include "font5x7.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace surface::device {
namespace {
using push_page::Canvas;
using push_page::kColumnWidth;
namespace color = push_page::color;

constexpr int kBarLeft = 10, kBarTop = 90, kBarWidth = 100, kBarHeight = 20;
constexpr int kCenter = 50;       ///< A bipolar control's, on the bar
constexpr int kCellGap = 4;       ///< Between a control's positions
constexpr int kLeastCell = 4;     ///< A position narrower than this has no inside: the bar is drawn as continuous
constexpr int kGoldBarDown = 6;   ///< A gold knob's bar is this much lower than a control's
constexpr size_t kNameCharacters = 8;
constexpr size_t kColumnCharacters = 9; ///< At 2x, from X+10 to X+116
constexpr int kColumnRight = 118;       ///< Nothing of a column is past X+118
constexpr int kPresetRight = 342;       ///< The preset's name ends before it
constexpr int kDockLeft = 3, kDockRight = 4; ///< The columns whose values the dock covers

template <size_t kBytes>
std::string_view textOf(char const (&text)[kBytes]) {
	return {text, strnlen(text, kBytes)};
}

/// 0 at the bottom to 1 at the top, for any float.
double alongBar(float position, bool bipolar) {
	double const x = bipolar ? (double(position) + 1) / 2 : double(position);
	return x > 0 ? std::min(x, 1.0) : 0; // not a number: the bottom
}
/// Which of its positions a control is at.
int choiceAt(float position, bool bipolar, int choices) {
	return std::min(int(alongBar(position, bipolar) * choices), choices - 1);
}

/// A 2 px outline, or filled where it is too narrow to have an inside.
void hollow(Canvas const& s, int x, int y, int w, int h, uint16_t ink) {
	s.fill(x, y, w, h, ink);
	if (w > 4) {
		s.fill(x + 2, y + 2, w - 4, h - 4, color::black);
	}
}

/// The preset's own place, over the bar of a control that has been set: a triangle pointing down at it.
void drawPresetMark(Canvas const& s, int middle, int y) {
	for (int row = 0; row < 5; row++) {
		s.fill(middle - 4 + row, y - 7 + row, 9 - 2 * row, 1, color::text);
	}
}

struct Bar {
	float position;
	bool bipolar;
	int choices;
	bool solid;                  ///< Set: filled, not an outline
	std::optional<float> preset; ///< Marked, if there is one
};

/// A control with positions: a cell for each, the chosen one filled and underlined (design, section 2).
void drawChoices(Canvas const& s, int left, int y, int cell, Bar const& b, uint16_t ink) {
	int const at = choiceAt(b.position, b.bipolar, b.choices);
	for (int i = 0; i < b.choices; i++) {
		int const x = left + i * (cell + kCellGap);
		if (i != at) {
			s.fill(x, y, cell, kBarHeight, color::trough);
			s.frame(x, y, cell, kBarHeight, color::dim);
		}
		else if (b.solid) {
			s.fill(x, y, cell, kBarHeight, ink);
		}
		else {
			hollow(s, x, y, cell, kBarHeight, ink);
		}
	}
	if (b.preset) {
		drawPresetMark(s, left + choiceAt(*b.preset, b.bipolar, b.choices) * (cell + kCellGap) + cell / 2, y);
	}
	s.fill(left + at * (cell + kCellGap), y + kBarHeight + 2, cell, 3, color::white);
}

void drawBar(Canvas const& s, int left, int y, Bar const& b, uint16_t ink) {
	if (b.choices > 0) {
		int const cell = (kBarWidth + kCellGap) / b.choices - kCellGap;
		if (cell >= kLeastCell) {
			drawChoices(s, left, y, cell, b, ink);
			return;
		}
	}
	s.fill(left, y, kBarWidth, kBarHeight, color::trough);
	s.fill(left, y, 1, kBarHeight, color::dim);
	s.fill(left + kBarWidth - 1, y, 1, kBarHeight, color::dim);
	int const at = barPlace(b.position, b.bipolar);
	int const from = b.bipolar ? kCenter : 0;
	int const low = std::min(at, from), high = std::max(at, from);
	if (high > low) {
		if (b.solid) {
			s.fill(left + low, y, high - low + 1, kBarHeight, ink);
		}
		else {
			hollow(s, left + low, y, high - low + 1, kBarHeight, ink);
		}
	}
	if (b.bipolar) {
		s.fill(left + kCenter, y - 2, 1, kBarHeight + 4, color::white);
	}
	if (b.preset) {
		drawPresetMark(s, left + barPlace(*b.preset, b.bipolar), y);
	}
	s.fill(left + at - 1, y, 3, kBarHeight + 5, color::white);
}

/// The number at 3x and its unit at 2x on the same baseline. Two values ("1:86 2:100") are at 2x, one above the other,
/// and so is a text that would run out of its column.
void drawValue(Canvas const& s, int x, std::string_view text, uint16_t ink) {
	constexpr int kTop = 55;
	size_t const space = text.find(' ');
	std::string_view const first = text.substr(0, space);
	std::string_view const rest = space == std::string_view::npos ? std::string_view() : text.substr(space + 1);
	int const unit = x + 10 + font::width(first.size(), 3) + 4;
	int const end = rest.empty() ? unit - 4 : unit + font::width(rest.size(), 2);
	if (rest.contains(':') || end > x + kColumnRight) {
		s.text(x + 10, kTop - 5, first.substr(0, kColumnCharacters), 2, ink);
		s.text(x + 10, kTop + 12, rest.substr(0, kColumnCharacters), 2, ink);
		return;
	}
	s.text(x + 10, kTop, first, 3, ink);
	s.text(unit, kTop + 7, rest, 2, ink);
}

/// covered: the dock hides its value, which a touch then shows in the name's place.
void drawControl(Canvas const& s, int i, Control const& c, uint16_t trackColor, bool touched, bool covered) {
	std::string const name = push_page::upper(textOf(c.name)).substr(0, kNameCharacters);
	if (name.empty()) {
		return;
	}
	std::string const text = push_page::upper(textOf(c.text));
	int const x = i * kColumnWidth;
	uint16_t const ink = c.idle ? color::dim : color::white;
	if (touched) {
		std::string value = text;
		std::erase(value, ' ');
		s.fill(x + 2, 21, 116, 21, color::white);
		s.text(x + 10, 25, covered ? value.substr(0, kColumnCharacters) : name, 2, color::black);
	}
	else {
		s.text(x + 10, 25, name, 2, ink);
	}
	drawValue(s, x, text, ink);
	if (c.idle) {
		return;
	}
	bool const set = c.state != State::unset;
	drawBar(s, x + kBarLeft, kBarTop,
	        {.position = c.position,
	         .bipolar = c.bipolar,
	         .choices = c.choices,
	         .solid = set,
	         .preset = set ? std::optional(c.preset) : std::nullopt},
	        trackColor);
	if (c.state == State::automated) {
		s.fill(x + 6, 117, 54, 20, color::white);
		s.text(x + 10, 120, "AUTO", 2, color::black);
	}
}

std::string goldNumber(GoldKnob const& knob) {
	if (!knob.pan) {
		return std::to_string(knob.number);
	}
	return knob.number == 0 ? "C" : (knob.number < 0 ? "L" : "R") + std::to_string(std::abs(int(knob.number)));
}

/// Its name on two lines, the Deluge's number, and a bar that is always solid: it has no preset's place to go back to.
void drawGoldKnob(Canvas const& s, int i, GoldKnob const& knob, uint16_t ink) {
	std::string const name = push_page::upper(textOf(knob.name));
	if (name.empty()) {
		return;
	}
	int const x = i * kColumnWidth;
	size_t const space = name.find(' ');
	s.text(x + 10, 25, std::string_view(name).substr(0, std::min(space, kColumnCharacters)), 2, color::white);
	if (space != std::string::npos) {
		s.text(x + 10, 50, std::string_view(name).substr(space + 1, kColumnCharacters), 2, color::white);
	}
	s.text(x + 10, 70, goldNumber(knob), 3, color::white);
	float const along = float(knob.position) / 128;
	drawBar(s, x + kBarLeft, kBarTop + kGoldBarDown,
	        {.position = knob.bipolar ? 2 * along - 1 : along,
	         .bipolar = knob.bipolar,
	         .choices = 0,
	         .solid = true,
	         .preset = std::nullopt},
	        ink);
}

char const* whoseKnobs(GoldKnobs whose) {
	switch (whose) {
	case GoldKnobs::none: break;
	case GoldKnobs::track: return "GOLD KNOBS 1 AND 2 TURN THIS TRACK";
	case GoldKnobs::kit: return "GOLD KNOBS 1 AND 2 TURN THE KIT";
	case GoldKnobs::drum: return "GOLD KNOBS 1 AND 2 TURN THIS DRUM";
	case GoldKnobs::midi: return "GOLD KNOBS 1 AND 2 SEND CCS";
	case GoldKnobs::song: return "GOLD KNOBS 1 AND 2 TURN THE SONG";
	}
	return "A CV TRACK HAS NO GOLD KNOBS";
}

void drawGoldKnobs(Canvas const& s, Page const& p) {
	uint16_t const ink = p.input.whose == GoldKnobs::song ? color::text : p.color;
	for (int i = 0; i < 2; i++) {
		drawGoldKnob(s, i, p.input.gold[i], ink);
	}
	s.center(240, 72, 480, "NO DEVICE PAGE FOR THIS TRACK", 2, color::white);
	s.center(240, 96, 480, whoseKnobs(p.input.whose), 2, color::dim);
	s.text(730, 25, "SCROLL X", 2, color::white);
	s.text(850, 25, "SCROLL Y", 2, color::white);
}

/// The top strip's left: the track's number, what plays it, and its whole name.
void drawIdentity(Canvas const& s, Page const& p) {
	int x = 10;
	if (!p.number.empty()) {
		s.text(x, 3, p.number, 2, color::dim);
		x += font::width(p.number.size(), 2) + 12;
	}
	s.text(x, 3, p.engine, 2, color::white);
	x += font::width(p.engine.size(), 2) + 14;
	size_t const room = size_t(std::max(0, (kPresetRight - x) / (2 * font::kCellWidth)));
	s.text(x, 3, readout::fitName(p.preset, room), 2, color::text);
}
} // namespace

int barPlace(float position, bool bipolar) {
	return int(alongBar(position, bipolar) * (kBarWidth - 1) + 0.5);
}

Page pageOf(mix::Page const& mix, engine_status::Status const& status, Input const& input, std::optional<int> touched) {
	Page page;
	static_cast<push_page::Strip&>(page) = mix;
	page.message = mix.message;
	page.popup = mix.popup;
	page.dock = mix.dock;
	for (size_t i = 0; i < page.keys.size(); i++) {
		page.keys[i] = mix.columns[i];
	}
	if (!page.message.empty()) { // no song, or nothing from the engine yet
		return page;
	}
	if (input.track < 0 || input.track >= std::min(status.trackCount, engine_status::kMaxTracks)) {
		page.message = "SELECT A TRACK BELOW";
		return page;
	}
	engine_status::Track const& track = status.tracks[input.track];
	page.shown = true;
	for (int g = 0; g < std::min(status.gridCount, engine_status::kMaxTracks); g++) {
		if (status.grid[g] == input.track) {
			page.number = std::to_string(g + 1);
			break;
		}
	}
	std::string_view const engine = textOf(input.engine), preset = textOf(input.preset);
	page.engine = push_page::upper(engine.empty() ? engine_status::kindName(track.kind) : engine);
	page.preset = push_page::upper(preset.empty() ? textOf(track.name) : preset);
	page.color = push_page::trackColor(track.hue);
	page.dimmed = mix::silenced(track, status);
	page.input = input;
	page.touched = touched;
	return page;
}

void render(Page const& page, OledImage oled, Pixels pixels) {
	std::fill(pixels.begin(), pixels.end(), color::black);
	Canvas const s{pixels};
	push_page::drawStrip(s, page);
	if (!page.message.empty()) {
		push_page::drawMessage(s, page.message);
	}
	if (page.shown) {
		drawIdentity(s, page);
		s.fill(4, 44, 952, 4, page.dimmed ? push_page::dimmed(page.color) : page.color);
		if (page.input.shows == Shows::controls) {
			for (int i = 0; i < push_page::kColumns; i++) {
				bool const covered = page.dock && (i == kDockLeft || i == kDockRight);
				drawControl(s, i, page.input.controls[i], page.color, page.touched == i, covered);
			}
		}
		else if (page.input.shows == Shows::goldKnobs) {
			drawGoldKnobs(s, page);
		}
	}
	for (int i = 0; i < push_page::kColumns; i++) {
		if (page.keys[i].shown) {
			push_page::drawNameKey(s, i, page.keys[i]);
		}
	}
	push_page::drawOver(s, page.dock, page.popup, oled);
}

} // namespace surface::device
