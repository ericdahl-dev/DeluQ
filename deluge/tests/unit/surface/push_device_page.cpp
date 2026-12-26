#include "push_device_page.h"
#include "font5x7.h"
#include "hosted_maps.h"
#include "readout.h"
#include "reduction_hold.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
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
constexpr int kDrumPresetRight = 264;   ///< Before the drum's hint, likewise
constexpr int kDrumHintLeft = 270;
constexpr int kShortFill = 10; ///< An outline shorter than this has no inside to see: it would read as solid
constexpr int kPointerGap = 2; ///< Black on each side of the pointer: white on yellow doesn't show
constexpr int kReductionLeft = 730, kReductionTop = 86, kReductionWidth = 220, kReductionHeight = 26; ///< The song's meter
constexpr int kDockLeft = 3, kDockRight = 4; ///< The columns whose values the dock covers

template <size_t kBytes>
std::string_view textOf(char const (&text)[kBytes]) {
	return {text, strnlen(text, kBytes)};
}

/// 0 at the bottom to 1 at the top, for any float.
double alongBar(double position, bool bipolar) {
	double const x = bipolar ? (position + 1) / 2 : position;
	return x > 0 ? std::min(x, 1.0) : 0; // not a number: the bottom
}
/// Which of its positions a control is at.
int choiceAt(double position, bool bipolar, int choices) {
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
	double position;
	bool bipolar;
	int choices;
	bool solid;                  ///< Set: filled, not an outline
	std::optional<double> preset; ///< Marked, if there is one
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
	if (high > low && (b.solid || high - low >= kShortFill)) {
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
	int const gap = std::max(at - 1 - kPointerGap, 0);
	s.fill(left + gap, y, std::min(at + 2 + kPointerGap, kBarWidth) - gap, kBarHeight, color::black);
	s.fill(left + at - 1, y, 3, kBarHeight + 5, color::white);
}

/// A line of a value at 2x, cut to its column: "1:86" with its "1:" dim.
void drawValueLine(Canvas const& s, int x, int y, std::string_view text, uint16_t ink) {
	text = text.substr(0, kColumnCharacters);
	size_t const label = text.find(':') + 1; // 0 without one
	s.text(x, y, text.substr(0, label), 2, color::dim);
	s.text(x + int(label) * 2 * font::kCellWidth, y, text.substr(label), 2, ink);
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
	size_t const firstLabel = first.find(':'), restLabel = rest.find(':');
	if (firstLabel != std::string_view::npos && restLabel != std::string_view::npos && std::max(firstLabel, restLabel) > 1) {
		// Two parts named by words ("LOW:37 BAND:63"): the words dim without their colons, the numbers under each
		// other, one empty cell after the longer word
		int const numbers = x + 10 + (int(std::max(firstLabel, restLabel)) + 1) * 2 * font::kCellWidth;
		s.text(x + 10, kTop - 5, first.substr(0, firstLabel), 2, color::dim);
		s.text(numbers, kTop - 5, first.substr(firstLabel + 1), 2, ink);
		s.text(x + 10, kTop + 12, rest.substr(0, restLabel), 2, color::dim);
		s.text(numbers, kTop + 12, rest.substr(restLabel + 1), 2, ink);
		return;
	}
	if (rest.contains(':') || end > x + kColumnRight) {
		drawValueLine(s, x + 10, kTop - 5, first, ink);
		drawValueLine(s, x + 10, kTop + 12, rest, ink);
		return;
	}
	s.text(x + 10, kTop, first, 3, ink);
	s.text(unit, kTop + 7, rest, 2, ink);
}

/// What lies over the page, as far as it changes what is drawn under it.
struct Over {
	bool popup; ///< The banner: no values, whose lower rows would stick out under it
	bool dock;  ///< The dock hides some columns' values, which a touch then shows in the name's place
};

/// A model's name: 3x up to 6 characters, else, or in two words, 2x on the same baseline.
void drawModel(Canvas const& s, int x, std::string_view name, uint16_t ink) {
	bool const large = name.size() <= 6 && !name.contains(' ');
	s.text(x + 10, large ? 55 : 62, name.substr(0, kColumnCharacters), large ? 3 : 2, ink);
}

/// model: the control is a synth's map of models, whose text is the model's name.
void drawControl(Canvas const& s, int i, Control const& c, uint16_t ink, bool touched, Over over, bool model = false) {
	std::string const name = push_page::upper(textOf(c.name)).substr(0, kNameCharacters);
	if (name.empty()) {
		return;
	}
	std::string const text = push_page::upper(textOf(c.text));
	int const x = i * kColumnWidth;
	uint16_t const words = c.idle ? color::dim : color::white;
	if (touched) {
		std::string value = text;
		std::erase(value, ' ');
		bool const covered = over.dock && (i == kDockLeft || i == kDockRight);
		s.fill(x + 2, 21, 116, 21, color::white);
		s.text(x + 10, 25, covered ? value.substr(0, kColumnCharacters) : name, 2, color::black);
	}
	else {
		s.text(x + 10, 25, name, 2, words);
	}
	if (!over.popup) {
		model ? drawModel(s, x, text, words) : drawValue(s, x, text, words);
	}
	if (c.idle) {
		// Why, in the bar's place: the knob that wakes it may be on another page
		s.text(x + 10, 93, push_page::upper(textOf(c.why)).substr(0, kColumnCharacters), 2, color::dim);
		return;
	}
	bool const set = c.state != State::unset;
	drawBar(s, x + kBarLeft, kBarTop,
	        {.position = c.position,
	         .bipolar = c.bipolar,
	         .choices = c.choices,
	         .solid = set,
	         .preset = set ? std::optional(c.preset) : std::nullopt},
	        ink);
	if (c.state == State::automated) {
		s.fill(x + 6, 116, 54, 18, ink);
		s.text(x + 10, 118, "AUTO", 2, color::black);
	}
	else if (c.state == State::overridden) {
		s.frame(x + 6, 116, 54, 18, ink);
		s.text(x + 10, 118, "AUTO", 2, ink);
	}
}

std::string goldNumber(GoldKnob const& knob) {
	if (!knob.pan) {
		return std::to_string(knob.number);
	}
	return knob.number == 0 ? "C" : (knob.number < 0 ? "L" : "R") + std::to_string(std::abs(int(knob.number)));
}

/// A MIDI CC with no name of its own: "CC 74".
bool unnamedCc(std::string_view name) {
	return name.size() > 3 && name.starts_with("CC ")
	       && std::all_of(name.begin() + 3, name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/// Its name's last word, which tells the two apart, and under the color bar what comes before it; the Deluge's number;
/// and a bar that is always solid: it has no preset's place to go back to. An unnamed CC stays whole in the header: its
/// number alone, over the value, would read as a second value.
void drawGoldKnob(Canvas const& s, int i, GoldKnob const& knob, uint16_t ink, Over over) {
	std::string const name = push_page::upper(textOf(knob.name));
	if (name.empty()) {
		return;
	}
	int const x = i * kColumnWidth;
	size_t const space = unnamedCc(name) ? std::string::npos : name.rfind(' ');
	size_t const last = space == std::string::npos ? 0 : space + 1;
	s.text(x + 10, 25, std::string_view(name).substr(last, kColumnCharacters), 2, color::white);
	if (!over.popup) {
		std::string_view const before = std::string_view(name).substr(0, last == 0 ? 0 : space);
		s.text(x + 10, 50, before.substr(0, kColumnCharacters), 2, color::dim);
		s.text(x + 10, 70, goldNumber(knob), 3, color::white);
	}
	drawBar(s, x + kBarLeft, kBarTop + kGoldBarDown,
	        {.position = positionOfKnob(knob.position, knob.bipolar),
	         .bipolar = knob.bipolar,
	         .choices = 0,
	         .solid = true,
	         .preset = std::nullopt},
	        ink);
}

/// Whose params the encoders turn, and for a kit, how to turn the other's.
struct GoldLines {
	char const* line;
	char const* hint;
};
GoldLines goldLines(Whose whose, bool cv) {
	switch (whose) {
	case Whose::none: break;
	case Whose::songOff: return {"ENCODERS 1 AND 2 TURN NOTHING NOW", "SHIFT + DEVICE: THE SONG"};
	case Whose::track: return {"ENCODERS 1 AND 2 TURN THIS TRACK", ""};
	case Whose::kit: return {"ENCODERS 1 AND 2 TURN THE KIT", "SHIFT + DEVICE: THIS DRUM"};
	case Whose::drum: return {"ENCODERS 1 AND 2 TURN THIS DRUM", "SHIFT + DEVICE: THE KIT"};
	case Whose::midi: return {"ENCODERS 1 AND 2 SEND CCS", ""};
	case Whose::song: return {"ENCODERS 1 AND 2 TURN THE SONG", ""};
	}
	return {cv ? "NOTHING TO TURN ON A CV TRACK" : "ENCODERS 1 AND 2 TURN NOTHING NOW", ""};
}

void drawGoldKnobs(Canvas const& s, GoldKnob const (&gold)[2], Whose whose, bool cv, uint16_t ink, Over over) {
	for (int i = 0; i < 2; i++) {
		drawGoldKnob(s, i, gold[i], ink, over);
	}
	GoldLines const lines = goldLines(whose, cv);
	s.center(240, 84, 480, lines.line, 2, color::white);
	s.center(240, 104, 480, lines.hint, 2, color::dim);
	s.text(730, 25, "SCROLL X", 2, color::white);
	s.text(850, 25, "SCROLL Y", 2, color::white);
}

/// The map of a synth's models in place of its controls, while its encoder is turned (docs/ux/push-device-page-m24.md section
/// 2): a column a group, in the map's order; the model that plays filled, the one it was at the touch outlined; and beside
/// the control's name what the model is.
void drawMap(Canvas const& s, Page const& p, uint16_t ink) {
	constexpr int kFirstRow = 65, kRow = 18;
	s.fill(0, 21, push_page::kColumns * kColumnWidth, 22, color::black);
	s.fill(0, 48, push_page::kColumns * kColumnWidth, 91, color::black);
	s.fill(2, 21, 116, 21, color::white);
	s.text(10, 25, push_page::upper(textOf(p.input.controls[0].name)), 2, color::black);
	int column = -1, row = 0;
	std::string_view group;
	for (size_t i = 0; i < p.map.size(); i++) {
		Page::Place const& place = p.map[i];
		if (column < 0 || place.group != group) {
			group = place.group;
			column++;
			row = 0;
			if (column >= push_page::kColumns) {
				return;
			}
			s.text(column * kColumnWidth + 10, 50, group, 2, color::dim);
		}
		int const x = column * kColumnWidth, y = kFirstRow + kRow * row++;
		bool const plays = int(i) == p.input.map.place;
		if (plays) {
			s.text(130, 25, place.line, 2, color::white);
			s.fill(x + 4, y, 112, kRow, ink);
		}
		else if (int(i) == p.input.map.before) {
			s.frame(x + 4, y, 112, kRow, color::white);
		}
		s.text(x + 10, y + 2, place.name, 2, plays ? color::black : color::white);
	}
}

/// While the map's automation plays, the other knobs' names would change with every model: those that are the model's own are
/// numbers instead, in percent. The second output, the last, is OFF at 0.
void nameByNumber(Control (&controls)[8]) {
	for (int const i : {1, 2, 3, 7}) {
		Control& c = controls[i];
		c.position = alongBar(c.position, c.bipolar);
		c.preset = alongBar(c.preset, c.bipolar);
		c.bipolar = c.idle = false;
		c.choices = 0;
		std::snprintf(c.name, sizeof c.name, "KNOB %d", i + 1);
		int const percent = int(c.position * 100 + 0.5);
		i == 7 && percent == 0 ? std::snprintf(c.text, sizeof c.text, "OFF")
		                       : std::snprintf(c.text, sizeof c.text, "%d %%", percent);
	}
}

void drawNotice(Canvas const& s, int x, Notice const& notice) {
	if (notice.box) {
		s.fill(x - 4, 0, font::width(notice.words.size(), 2) + 8, 20, notice.color);
	}
	s.text(x, 3, notice.words, 2, notice.box ? color::black : notice.color);
}

/// The top strip's left: the track's number, what plays it, and its whole name or a notice in the name's place.
void drawIdentity(Canvas const& s, Page const& p) {
	int x = 10;
	if (p.notice && p.notice->wholeStrip) {
		drawNotice(s, x, *p.notice);
		return;
	}
	if (!p.number.empty()) {
		s.text(x, 3, p.number, 2, color::dim);
		x += font::width(p.number.size(), 2) + 12;
	}
	s.text(x, 3, p.engine, 2, color::white);
	x += font::width(p.engine.size(), 2) + 14;
	bool const drum = p.input.drum && p.input.shows == Shows::controls;
	if (drum) {
		s.text(kDrumHintLeft, 2, "SHIFT+DEVICE", 1, color::dim);
		s.text(kDrumHintLeft, 11, "THE KIT", 1, color::dim);
	}
	if (p.notice) {
		drawNotice(s, x, *p.notice);
		return;
	}
	// The last character's blank column (2 px at this size) may be past the end.
	int const room = ((drum ? kDrumPresetRight : kPresetRight) - x + 2) / (2 * font::kCellWidth);
	s.text(x, 3, readout::fitName(p.preset, size_t(std::max(0, room))), 2, color::text);
}
/// What the song's compressor takes off, over the last two columns, which turn nothing (docs/ux/push-song-compressor.md
/// section 5): the most of the last 1.5 s as a number, and a bar that lies, to the right as more is taken off.
void drawReduction(Canvas const& s, Song const& song, Over over) {
	std::string const off = push_page::upper(textOf(song.off));
	s.text(kReductionLeft, 25, "GAIN REDUCTION", 2, off.empty() ? color::white : color::dim);
	if (song.masterGlue && !over.popup) {
		s.right(kReductionLeft + kReductionWidth, 62, "+ MST GLUE", 2, color::dim);
	}
	if (!off.empty()) {
		if (!over.popup) {
			s.text(kReductionLeft, 55, "OFF", 3, color::white);
		}
		s.text(kReductionLeft, 93, off, 2, color::dim);
		return;
	}
	if (!over.popup) {
		int const decibels = ReductionHold::decibels(song.held);
		drawValue(s, kReductionLeft - 10, decibels != 0 ? "-" + std::to_string(decibels) + " DB" : "0 DB", color::white);
	}
	s.fill(kReductionLeft, kReductionTop, kReductionWidth, kReductionHeight, color::trough);
	s.fill(kReductionLeft, kReductionTop, reductionPlace(song.reduction), kReductionHeight, color::amber);
	for (int const tick : {2, 4, 6, 8, 12, 16}) {
		int const x = kReductionLeft + reductionPlace(10 * tick);
		s.fill(x, kReductionTop, 1, kReductionHeight, color::black);
		s.fill(x, kReductionTop + kReductionHeight, 1, 4, color::dim);
	}
	if (int const held = reductionPlace(song.held); held >= 3) {
		s.fill(kReductionLeft + held - 3, kReductionTop, 3, kReductionHeight, color::white);
	}
	s.text(kReductionLeft, 119, "0", 2, color::dim);
	for (int const tick : {4, 8}) {
		s.center(kReductionLeft + reductionPlace(10 * tick) - 5, 119, 10, std::to_string(tick), 2, color::dim);
	}
	s.right(kReductionLeft + kReductionWidth, 119, "20", 2, color::dim);
}

/// A synth with settings: the pages' keys, then what plays and which sound or a notice, a health readout only if one
/// isn't quiet, and the transport (docs/ux/push-device-page-2.md section 3).
void drawPagedStrip(Canvas const& s, Page const& p) {
	for (size_t i = 0; i < p.pageKeys.size(); i++) {
		bool const chosen = int(i) == p.pageShown;
		push_page::drawKey(s, int(i), p.pageKeys[i].name, chosen);
		if (p.pageKeys[i].changed) {
			s.fill(int(i) * kColumnWidth + 104, 7, 6, 6, chosen ? color::black : color::text);
		}
	}
	push_page::drawTransport(s, p);
	// The most serious readout that isn't quiet: an underrun, then the output, then the load
	bool alarm = true;
	if (p.underruns.alert != push_page::Alert::quiet) {
		push_page::drawReadout(s, 512, 81, "UNDER", "RUNS", p.underruns);
	}
	else if (p.output.alert != push_page::Alert::quiet) {
		push_page::drawReadout(s, 512, 81, "OUT", "DBFS", p.output);
	}
	else if (p.load.alert != push_page::Alert::quiet) {
		push_page::drawReadout(s, 512, 81, "AUDIO", "LOAD", p.load);
	}
	else {
		alarm = false;
	}
	int const left = p.namesLeft;
	if (p.notice && !p.notice->lasting) { // In the synth's and the name's place
		drawNotice(s, left + 2, *p.notice);
		return;
	}
	std::string_view const words = p.notice ? p.notice->words : std::string_view(p.engine);
	s.text(left, 3, words, 2, p.notice ? p.notice->color : color::white);
	int const x = left + font::width(words.size(), 2) + 14;
	int const room = ((alarm ? 504 : 594) - x + 2) / (2 * font::kCellWidth);
	if (room > 0) {
		s.text(x, 3, readout::fitName(p.preset, size_t(room)), 2, color::text);
	}
}
} // namespace

int barPlace(double position, bool bipolar) {
	return int(alongBar(position, bipolar) * (kBarWidth - 1) + 0.5);
}

int reductionPlace(int tenths) {
	int const t = std::max(tenths, 0);
	return std::min((t <= 80 ? 4 * t + 1 : t + 241) / 2, kReductionWidth);
}

namespace {
/// The columns a page of a synth with settings shows.
Control const* columnsOf(Input const& input, int page) {
	return page > 0 && page <= input.pages ? input.settings[page - 1] : input.controls;
}

/// For the song, by the same order; KNOBS is the Deluge's own, whose params are recorded.
std::optional<Notice> songNoticeOf(Input const& input, Hand const& hand) {
	bool const comp = hand.songPage == 0;
	if (comp && hand.remove && std::ranges::any_of(input.song.controls, [](Control const& c) { return c.state != State::unset; })) {
		return Notice{"TOUCH: RESET", color::white, true};
	}
	if (hand.mute) {
		return Notice{"MUTE A TRACK", color::amber, true};
	}
	if (hand.solo) {
		return Notice{"SOLO A TRACK", color::blue, true};
	}
	if (comp && input.song.step) {
		return Notice{"NOT PER STEP", color::white, true};
	}
	if (comp && input.recordOn) {
		return Notice{.words = "NO AUTO", .color = color::amber, .lasting = true};
	}
	return std::nullopt;
}

/// For a synth with settings, by the order of docs/ux/push-device-page-2.md section 3.
std::optional<Notice> pagedNoticeOf(Input const& input, engine_status::Track const& track,
                                    engine_status::Status const& status, Hand const& hand) {
	bool const main = hand.page == 0;
	Control const* const columns = columnsOf(input, hand.page);
	if (hand.remove && std::any_of(columns, columns + 8, [](Control const& c) {
		    return c.name[0] != 0 && c.state != State::unset;
	    })) {
		return Notice{"TOUCH: RESET", color::white, true};
	}
	if (hand.mute) {
		return Notice{"MUTE A TRACK", color::amber, true};
	}
	if (hand.solo) {
		return Notice{"SOLO A TRACK", color::blue, true};
	}
	if (hand.shift && input.drum) {
		return Notice{"DEVICE: KIT", color::white, true};
	}
	if (input.step) {
		return Notice{main ? "STEP" : "NOT PER STEP", color::white, true};
	}
	if (hand.map && input.map.place != input.map.before) { // What undo brings back
		std::string const was(hosted::mapPlace(hosted::Kind(input.map.engine), input.map.before).name);
		return Notice{"UNDO: " + was + (input.map.letGo ? " + KNOBS" : ""), color::text};
	}
	if (hand.autoStays && main) {
		return Notice{"AUTO STAYS", color::white};
	}
	if (hand.whose && input.clips > 1) {
		return Notice{main ? "THIS CLIP" : "ALL CLIPS", color::white};
	}
	if (input.recordOn && !main) {
		return Notice{.words = "NO AUTO", .color = color::amber, .lasting = true};
	}
	if (!mix::silenced(track, status)) {
		return std::nullopt;
	}
	if (track.muted) {
		return Notice{.words = "MUTED", .color = color::amber, .lasting = true};
	}
	return track.off ? Notice{.words = "CLIP OFF", .color = color::amber, .lasting = true}
	                 : Notice{.words = "OTHER SOLO", .color = color::blue, .lasting = true};
}
} // namespace

std::optional<Notice> noticeOf(Input const& input, engine_status::Track const& track,
                               engine_status::Status const& status, Hand const& hand) {
	if (input.shows == Shows::controls && input.pages > 0) {
		return pagedNoticeOf(input, track, status, hand);
	}
	bool const anySet = input.shows == Shows::controls && std::ranges::any_of(input.controls, [](Control const& c) {
		                    return c.name[0] != 0 && c.state != State::unset;
	                    });
	if (hand.remove && anySet) {
		return Notice{"TOUCH A CONTROL TO RESET", color::white, true, true};
	}
	if (hand.mute) {
		return Notice{"MUTE", color::amber, true};
	}
	if (hand.solo) {
		return Notice{"SOLO", color::blue, true};
	}
	if (input.step) {
		return Notice{"STEP", color::white, true};
	}
	if (!mix::silenced(track, status)) {
		return std::nullopt;
	}
	if (track.muted) {
		return Notice{"MUTED", color::amber};
	}
	return track.off ? Notice{"CLIP OFF", color::amber} : Notice{"OTHER SOLO", color::blue};
}

Page pageOf(mix::Page const& mix, engine_status::Status const& status, Input const& input, Hand const& hand) {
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
	page.songKey = true;
	if (hand.song) {
		page.shown = page.song = true;
		page.input = input;
		page.touched = hand.touched;
		page.engine = "SONG";
		page.preset = status.songName[0] != 0 ? push_page::upper(textOf(status.songName)) : "UNSAVED SONG";
		page.color = color::text; // The song's params are in no track's color
		page.notice = songNoticeOf(input, hand);
		page.pageShown = hand.songPage;
		page.pageKeys.push_back({.name = "COMP", .changed = std::ranges::any_of(input.song.controls, [](Control const& c) {
			                         return c.state != State::unset;
		                         })});
		if (!input.song.clipView) {
			page.pageKeys.push_back({.name = "KNOBS"});
		}
		page.namesLeft = 2 * kColumnWidth + 4;
		for (push_page::NameKey& key : page.keys) {
			key.outlined = !hand.mute && !hand.solo; // Beside the song are the tracks: none of them is what shows
		}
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
	page.cv = track.kind == engine_status::Kind::cv;
	page.touched = hand.touched;
	page.notice = noticeOf(input, track, status, hand);
	if (input.shows == Shows::controls && input.pages > 0) {
		page.pageShown = hand.page >= 0 && hand.page <= input.pages ? hand.page : 0;
		for (int i = 0; i <= input.pages; i++) {
			Control const* const columns = columnsOf(input, i);
			page.pageKeys.push_back(
			    {.name = i == 0 ? "MAIN" : push_page::upper(textOf(input.pageNames[i - 1])).substr(0, 9),
			     .changed = std::any_of(columns, columns + 8, [](Control const& c) {
				     return c.name[0] != 0 && c.state != State::unset;
			     })});
		}
		page.namesLeft = int(page.pageKeys.size()) * kColumnWidth + 4;
		for (int i = 0; hand.map && i < input.map.places; i++) {
			hosted::PlaceInfo const place = hosted::mapPlace(hosted::Kind(input.map.engine), i);
			page.map.push_back({place.group, place.name, place.line});
		}
		if (input.map.places > 0 && status.playing && !input.step && input.controls[0].state == State::automated) {
			nameByNumber(page.input.controls);
		}
	}
	if (hand.drums) {
		engine_status::KitDrums const& drums = input.drums;
		int const count = std::min<int>(drums.count, engine_status::KitDrums::kMost);
		bool const reset = hand.remove && std::ranges::any_of(page.pageKeys, &Page::PageKey::changed);
		// A hosted synth with no settings has no page keys: its controls alone
		bool const resetControls = hand.remove && input.shows == Shows::controls && input.pages == 0
		                           && std::ranges::any_of(input.controls, [](Control const& c) {
			                              return c.name[0] != 0 && c.state != State::unset;
		                              });
		for (int i = 0; i < push_page::kColumns; i++) {
			int const drum = hand.firstDrum + i;
			if (drum >= count) {
				page.keys[size_t(i)] = {};
				continue;
			}
			bool const selected = drum == drums.selected;
			bool const whole = selected && (reset || resetControls); // Delete and this key: every page of the drum
			page.keys[size_t(i)] = {
			    .shown = true,
			    .name = whole ? "RESET ALL" : readout::fitName(push_page::upper(textOf(drums.names[drum])), 9),
			    .color = page.color,
			    .selected = selected,
			    .tapped = whole};
		}
		page.bank.clear();
		page.moreDrums = count > push_page::kColumns;
		page.drums = page.moreDrums ? "DRUMS " + std::to_string(hand.firstDrum / 8 + 1) + "/" + std::to_string((count + 7) / 8)
		                            : "DRUMS";
	}
	return page;
}

void render(Page const& page, OledImage oled, Pixels pixels) {
	std::fill(pixels.begin(), pixels.end(), color::black);
	Canvas const s{pixels};
	bool const paged = page.shown && !page.pageKeys.empty();
	if (!paged) {
		push_page::drawStrip(s, page);
	}
	if (!page.message.empty()) {
		push_page::drawMessage(s, page.message);
	}
	if (page.shown) {
		if (paged) {
			drawPagedStrip(s, page);
		}
		else {
			drawIdentity(s, page);
		}
		if (page.moreDrums) {
			push_page::drawKey(s, 7, page.drums, false);
		}
		else if (!page.drums.empty()) {
			s.center(842, 3, 116, page.drums, 2, color::dim);
		}
		Input const& input = page.input;
		Over const over{.popup = !page.dock && !page.popup.empty(), .dock = page.dock};
		uint16_t const ink = page.color;
		s.fill(4, 44, 952, 4, page.dimmed ? push_page::dimmed(ink) : ink);
		if (page.song && page.pageShown == 0) {
			for (int i = 0; i < Song::kControls; i++) {
				Control column = input.song.controls[i];
				if (input.song.step) { // The song has none: all dim
					column.idle = true;
					column.why[0] = 0;
				}
				drawControl(s, i, column, ink, page.touched == i && !column.idle, over);
			}
			drawReduction(s, input.song, over);
		}
		else if (page.song) {
			drawGoldKnobs(s, input.song.gold, input.song.whose, false, ink, over);
		}
		else if (input.shows == Shows::controls) {
			Control const* const columns = columnsOf(input, paged ? page.pageShown : 0);
			// A step held on a page of settings: a turn would be meant for the step, and a setting has none. All dim
			bool const dark = paged && page.pageShown > 0 && input.step;
			for (int i = 0; i < push_page::kColumns; i++) {
				Control column = columns[i];
				if (dark) {
					column.idle = true;
					column.why[0] = 0;
				}
				bool const model = i == 0 && page.pageShown == 0 && input.map.places > 0;
				drawControl(s, i, column, ink, page.touched == i && !dark, over, model);
			}
			if (!page.map.empty() && !over.popup) {
				drawMap(s, page, ink);
			}
		}
		else if (input.shows == Shows::goldKnobs) {
			drawGoldKnobs(s, input.gold, input.whose, page.cv, ink, over);
		}
	}
	for (int i = 0; i < push_page::kColumns; i++) {
		if (page.keys[i].shown) {
			push_page::drawNameKey(s, i, page.keys[i]);
		}
	}
	if (page.songKey) { // In the BPM's place on every state of the page, so it never moves
		s.fill(6 * kColumnWidth, 0, kColumnWidth, 20, color::black);
		push_page::drawKey(s, 6, "SONG", page.song);
	}
	push_page::drawOver(s, page.dock, page.popup, oled);
}

} // namespace surface::device
