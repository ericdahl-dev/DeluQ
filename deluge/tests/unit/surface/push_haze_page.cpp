#include "push_haze_page.h"
#include "font5x7.h"
#include "haze/haze_values.h"
#include "push_device_column.h"
#include "readout.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace surface::haze_page {
namespace {
using device::Control;
using device::State;
using hosted::haze::kTimes;
using push_page::Canvas;
using push_page::kColumnWidth;
using push_page::kColumns;
using Told = engine_status::Haze;
using Its = hosted::haze::Control;
namespace color = push_page::color;

constexpr int kNameLeft = 364;  ///< After three keys, though there are two: the third is to be STRETCH's
constexpr int kWordsGap = 14;
constexpr int kStripRight = 598, kStripRightOfAlarm = 508; ///< The words beside the name end before the transport, or a readout
constexpr int kFrozenBesideBox = 516;
constexpr char const* kName = "HAZE";

std::string format(char const* pattern, auto... values) {
	char text[48];
	std::snprintf(text, sizeof text, pattern, values...);
	return text;
}
template <size_t kBytes>
void put(char (&out)[kBytes], std::string const& text) {
	std::snprintf(out, kBytes, "%s", text.c_str());
}

/// A column. position, loaded: 0 to 1, or for a bipolar one -1 to 1. set: another than the song was loaded with.
Control control(char const* name, std::string const& text, double position, double loaded, bool set, bool bipolar = false) {
	Control c{};
	put(c.name, name);
	put(c.text, text);
	c.position = position;
	c.preset = loaded;
	c.bipolar = bipolar;
	c.state = set ? State::set : State::unset;
	return c;
}
void silence(Control& c, char const* why) {
	c.idle = true;
	put(c.why, why);
}

/// The eight controls of the mode that plays, and what stands under them.
class Eight {
public:
	Eight(Told const& told, Page& page)
	    : told_(told), page_(page), mode_(size_t(told.mode) % Told::kModes), delay_(mode_ == size_t(hosted::haze::Mode::delay)) {
		if (delay_) {
			told_.frozen ? stepsBack() : time(Its::position, "TIME", told_.timePlays, told_.timeLeast, told_.timeMost);
			time(Its::size, "LOOP", told_.loopPlays, told_.loopLeast, told_.loopMost);
			if (Words& under = page_.under[size_t(Its::size)]; !told_.frozen && under.text.empty()) {
				under = {"AT FREEZE", color::dim};
			}
		}
		else {
			percentOf(Its::position, "POSITION", format("%d MS", int(told_.positionMs)));
			percentOf(Its::size, "SIZE", format("%d MS", int(told_.sizeMs)));
		}
		put(Its::pitch, "PITCH", format("%s%d ST", of(Its::pitch) > 0 ? "+" : "", of(Its::pitch)), 24, true);
		percentOf(Its::density, delay_ ? "BLUR" : "DENSITY");
		if (delay_) {
			tone();
		}
		else {
			percentOf(Its::smooth, "SMOOTH");
			if (told_.limited) {
				page_.under[size_t(Its::density)] = {"LIMITED", color::amber};
			}
		}
		percentOf(Its::feedback, "FEEDBACK");
		percentOf(Its::reverb, "REVERB");
		int const decibels = hosted::haze::returnDecibels(of(Its::level));
		bool const off = of(Its::level) == 0;
		put(Its::level, "RETURN", off ? "OFF" : format("%s%d DB", decibels > 0 ? "+" : "", decibels), 55);
		if (told_.frozen) {
			silence(page_.columns[size_t(Its::feedback)], "FROZEN"); // Nothing goes in, so nothing goes round
		}
		for (size_t i = 0; off && i < size_t(Its::level); i++) {
			silence(page_.columns[i], "NO RETURN");
		}
	}

private:
	[[nodiscard]] int of(Its which) const { return told_.values[mode_][size_t(which)]; }
	[[nodiscard]] int loaded(Its which) const { return told_.loaded[mode_][size_t(which)]; }
	/// most: what the value is over for its place on the bar.
	void put(Its which, char const* name, std::string const& text, double most, bool bipolar = false) {
		page_.columns[size_t(which)] =
		    control(name, text, of(which) / most, loaded(which) / most, of(which) != loaded(which), bipolar);
	}
	void percentOf(Its which, char const* name, std::string const& text = {}) {
		put(which, name, text.empty() ? format("%d %%", of(which)) : text, 100);
	}
	/// A note value: what sounds, at its place among those that can play now, and what was chosen if that can't.
	void time(Its which, char const* name, int plays, int least, int most) {
		constexpr int kAll = hosted::haze::kAll;
		auto const place = [least, most](int value) {
			return value == kAll || value > most ? 1.0 : value < least ? 0.0 : double(value - least) / std::max(most - least, 1);
		};
		int const chosen = std::clamp<int>(of(which), 0, kTimes.size() - 1);
		page_.columns[size_t(which)] = control(name, plays == kAll ? "MAX" : plays < 0 ? "MIN" : kTimes[size_t(plays) % kTimes.size()].name,
		                                       place(plays), place(loaded(which)), chosen != loaded(which));
		if (plays != chosen) {
			page_.under[size_t(which)] = {std::string("FOR ") + kTimes[size_t(chosen)].name, color::dim};
		}
	}
	/// A frozen DELAY's POSITION: performance, so never a value that was set.
	void stepsBack() {
		int const most = told_.mostStepsBack, back = told_.stepsBack;
		Control& c = page_.columns[size_t(Its::position)];
		c = control("POSITION", back == 0 ? "NEWEST" : format("-%d/16", back), double(back) / std::max(most, 1), 0, false);
		if (most == 0) {
			silence(c, "NO ROOM");
		}
	}
	void tone() {
		int const at = of(Its::smooth), hz = told_.toneHz;
		std::string const said = hz < 1000 ? format("%d", hz) : hz < 9950 ? format("%.1fK", hz / 1000.0) : format("%.0fK", hz / 1000.0);
		std::string const text = at == 50 ? std::string("OPEN") : (at < 50 ? "LP " : "HP ") + said;
		page_.columns[size_t(Its::smooth)] =
		    control("TONE", text, at / 50.0 - 1, loaded(Its::smooth) / 50.0 - 1, at != loaded(Its::smooth), true);
	}

	Told const& told_;
	Page& page_;
	size_t mode_;
	bool delay_;
};

/// The current track, if it is a kit with drums.
engine_status::Track const* kitOf(engine_status::Status const& status) {
	int const track = status.currentTrack;
	return track >= 0 && track < std::min(status.trackCount, engine_status::kMaxTracks) && status.drums.listed > 0
	           ? &status.tracks[track]
	           : nullptr;
}

/// How a track's send is written, as on the Mix page.
std::string sendOf(engine_status::Status const& status, int track) {
	return mix::sendText(status.haze.trackSends[track]);
}

/// The first of the boxes that stand in the name's place for what is held.
std::optional<Words> boxOf(engine_status::Status const& status, device::Hand const& hand, bool changed) {
	if (hand.remove && changed) {
		return Words{"TOUCH: RESET", color::white};
	}
	if (hand.mute) {
		return Words{"MUTE A TRACK", color::amber};
	}
	if (hand.solo) {
		return Words{"SOLO A TRACK", color::blue};
	}
	if (status.haze.stepHeld) {
		return Words{"NOT PER STEP", color::white};
	}
	return std::nullopt;
}

/// The words after the name: at most one thing, and only what there is room for whole. A kit's name is cut.
Words saidOf(Page const& page, engine_status::Status const& status, engine_status::Track const* kit) {
	bool const alarm = push_page::anyReadout(page);
	int const left = kNameLeft + font::width(std::strlen(kName), 2) + kWordsGap
	                 + (page.frozen ? font::width(std::strlen("FROZEN"), 2) + 4 + kWordsGap : 0);
	int const right = alarm ? kStripRightOfAlarm : kStripRight;
	auto const fits = [&](std::string_view words) { return left + font::width(words.size(), 2) <= right; };
	Words said;
	if (status.device.recordOn) {
		said = {"NO AUTO", color::amber};
	}
	else if (page.drums && !page.frozen && kit != nullptr) {
		std::string const send = ": " + sendOf(status, status.currentTrack);
		int const room = (right - left + 2) / (2 * font::kCellWidth) - int(send.size());
		std::string const name = push_page::upper(std::string_view(kit->name, strnlen(kit->name, sizeof kit->name)));
		return {readout::fitName(name, size_t(std::max(room, 0))) + send, color::text};
	}
	else if (!status.haze.sends && !page.frozen) {
		said = {"NO TRACK SENDS", color::dim};
	}
	return fits(said.text) ? said : Words{};
}

void drawBox(Canvas const& s, int x, std::string_view words, uint16_t ground) {
	s.fill(x, 0, font::width(words.size(), 2) + 8, 20, ground);
	s.text(x + 4, 3, words, 2, color::black);
}

/// A key over column i, on black: BPM and the bank are under some of them.
void drawKeyOver(Canvas const& s, int i, std::string_view name, bool chosen) {
	s.fill(i * kColumnWidth, 0, kColumnWidth, 20, color::black);
	push_page::drawKey(s, i, name, chosen);
}

void drawStrip(Canvas const& s, Page const& p) {
	constexpr std::string_view kModeNames[Told::kModes] = {"GRANULAR", "DELAY"};
	for (int i = 0; !p.drums && i < Told::kModes; i++) {
		bool const plays = i == p.mode;
		push_page::drawKey(s, i, kModeNames[i], plays);
		if (p.changed[size_t(i)]) { // 6 px further right than the other pages', which would touch GRANULAR
			s.fill(i * kColumnWidth + 110, 7, 6, 6, plays ? color::black : color::text);
		}
	}
	push_page::drawTransport(s, p);
	bool const alarm = push_page::drawWorstReadout(s, p);
	drawKeyOver(s, 6, p.back ? "BACK" : "SONG", false);
	if (!p.drumsKey.empty()) {
		drawKeyOver(s, 7, p.drumsKey, p.drums);
	}
	if (p.box) {
		drawBox(s, kNameLeft - 2, p.box->text, p.box->color);
		if (p.frozen && !alarm) {
			drawBox(s, kFrozenBesideBox, "FROZEN", color::white);
		}
		return;
	}
	s.text(kNameLeft, 3, kName, 2, color::white);
	int x = kNameLeft + font::width(std::strlen(kName), 2) + kWordsGap;
	if (p.frozen) {
		drawBox(s, x - 4, "FROZEN", color::white);
		x += font::width(std::strlen("FROZEN"), 2) + 4 + kWordsGap;
	}
	s.text(x, 3, p.said.text, 2, p.said.color);
}
} // namespace

Page pageOf(mix::Page const& mix, engine_status::Status const& status, device::Hand const& hand) {
	Told const& told = status.haze;
	Page page;
	static_cast<push_page::Strip&>(page) = mix;
	page.popup = mix.popup;
	page.dock = mix.dock;
	page.touched = hand.touched;
	page.back = hand.back;
	page.frozen = hand.frozen;
	page.mode = told.mode % Told::kModes;
	for (size_t i = 0; i < page.changed.size(); i++) {
		page.changed[i] = !std::ranges::equal(told.values[i], told.loaded[i]);
	}
	engine_status::Track const* const kit = kitOf(status);
	page.drums = hand.hazeDrums && kit != nullptr;
	page.color = page.drums ? push_page::trackColor(kit->hue) : color::text;
	int const drums = kit != nullptr ? std::min<int>(status.drums.listed, engine_status::KitDrums::kMost) : 0;
	bool changed = page.changed[size_t(page.mode)];
	if (page.drums) {
		bool const kitOff = told.trackSends[status.currentTrack] == 0;
		changed = false;
		for (int i = 0; i < drums; i++) {
			changed = changed || told.shares[i] != told.loadedShares[i];
		}
		for (int i = 0; i < kColumns; i++) {
			int const drum = hand.firstDrum + i;
			if (drum >= drums) {
				continue;
			}
			if (told.shares[drum] == Told::kNoShare) { // It has no sound of its own
				page.noSend[size_t(i)] = true;
				continue;
			}
			int const share = told.shares[drum], loaded = told.loadedShares[drum];
			Control& c = page.columns[size_t(i)];
			c = control("SHARE", share == 0 ? "OUT" : format("%d %%", share), share / 100.0, loaded / 100.0, share != loaded);
			if (kitOff) {
				silence(c, "KIT OFF");
			}
		}
	}
	else {
		Eight(told, page);
	}
	if (told.stepHeld) { // HAZE has nothing for a step: all dim
		for (Control& c : page.columns) {
			silence(c, "");
		}
	}
	if (kit != nullptr) {
		page.drumsKey = page.drums && drums > kColumns
		                    ? format("DRUMS %d/%d", hand.firstDrum / kColumns + 1, (drums + kColumns - 1) / kColumns)
		                    : "DRUMS";
	}
	page.box = boxOf(status, hand, changed);
	if (!page.box && hand.freezeEnds) {
		page.box = Words{kEnds, color::white};
		page.frozen = false; // It says so itself
	}
	page.said = saidOf(page, status, kit);
	if (!page.drums) {
		bool const returnOff = told.values[page.mode][size_t(Its::level)] == 0;
		page.line = hand.frozen && returnOff ? "HAZE'S RETURN IS OFF: TURN RETURN UP"
		            : !hand.frozen && !told.sends ? "TO HEAR IT: PRESS MIX, THEN HAZE, AND TURN A TRACK UP"
		                                          : "";
	}
	for (int i = 0; i < kColumns; i++) {
		push_page::NameKey& key = page.keys[size_t(i)];
		if (!hand.drums) {
			key = mix.columns[size_t(i)];
			key.outlined = !hand.mute && !hand.solo; // Beside the song are the tracks: none of them is what shows
			continue;
		}
		if (int const drum = hand.firstDrum + i; drum < drums) {
			char const(&name)[15] = status.drums.names[drum];
			key = {.shown = true,
			       .name = readout::fitName(push_page::upper(std::string_view(name, strnlen(name, sizeof name))), 9),
			       .color = page.color,
			       .selected = drum == status.drums.selected};
		}
	}
	return page;
}

void render(Page const& page, OledImage oled, push_page::Pixels pixels) {
	std::ranges::fill(pixels, color::black);
	Canvas const s{pixels};
	drawStrip(s, page);
	s.fill(4, 44, 952, 4, page.color);
	device::Over const over{.popup = !page.dock && !page.popup.empty(), .dock = page.dock};
	for (int i = 0; i < kColumns; i++) {
		Control const& column = page.columns[size_t(i)];
		device::drawColumn(s, i, column, page.color, page.touched == i && !column.idle, over);
		if (page.noSend[size_t(i)]) {
			s.text(i * kColumnWidth + 10, 93, "NO SEND", 2, color::dim);
		}
		// Under a dock nothing stands in this row: it would be cut
		if (Words const& under = page.under[size_t(i)]; page.line.empty() && !column.idle && !page.dock) {
			s.text(i * kColumnWidth + 10, 118, under.text, 2, under.color);
		}
	}
	if (!page.dock) {
		s.center(0, 119, kDisplayWidth, page.line, 2, color::white);
	}
	for (int i = 0; i < kColumns; i++) {
		if (page.keys[size_t(i)].shown) {
			push_page::drawNameKey(s, i, page.keys[size_t(i)]);
		}
	}
	push_page::drawOver(s, page.dock, page.popup, oled);
}

void drawFrozenKey(Canvas const& s, bool ends) {
	if (!ends) {
		drawKeyOver(s, 6, "FROZEN", true);
		return;
	}
	s.fill(6 * kColumnWidth, 0, 2 * kColumnWidth, 20, color::black);
	s.fill(722, 0, 236, 20, color::white);
	s.center(722, 3, 236, kEnds, 2, color::black);
}

} // namespace surface::haze_page
