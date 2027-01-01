// The HDMI screen (hdmi_mix_page.h) against its design (docs/ux/hdmi-mix-page.md): the layout's rules, what the model
// makes of the shared memory over time, where the painter puts it, and which rectangles it says changed. Expected
// values are the design's own numbers and its reference renderer's (docs/ux/hdmi_mix_page.py and its test).
#include "CppUTest/TestHarness.h"
#include "font5x7.h"
#include "page_shot.h"
#include "hdmi_mix_page.h"
#include "hdmi_mix_page_cases.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <iterator>
#include <string>
#include <vector>

namespace page = surface::hdmi::mixpage;
namespace hdmi = surface::hdmi;
namespace mix = surface::mix;
using page::Template;

TEST_GROUP(HdmiMixPageLayout){};

// Section 4: the kiosk's 32-bit pixels widen an RGB565 color by repeating its top bits; the design's "Shown as" column.
TEST(HdmiMixPageLayout, ColorsWidenAsTheDesignShowsThem) {
	CHECK_EQUAL(0xFFFFFFu, hdmi::xrgb(mix::color::white));
	CHECK_EQUAL(0xCECBCEu, hdmi::xrgb(mix::color::text));
	CHECK_EQUAL(0x8C8E8Cu, hdmi::xrgb(mix::color::dim));
	CHECK_EQUAL(0x4AC76Bu, hdmi::xrgb(mix::color::green));
	CHECK_EQUAL(0xFFA200u, hdmi::xrgb(mix::color::amber));
	CHECK_EQUAL(0xFF5952u, hdmi::xrgb(mix::color::red));
	CHECK_EQUAL(0x5AAEFFu, hdmi::xrgb(mix::color::blue));
	CHECK_EQUAL(0x212421u, hdmi::xrgb(mix::color::trough));
	CHECK_EQUAL(0x424142u, hdmi::xrgb(mix::color::line));
}

// Section 5: the template goes by the places (min(gridCount, 64)): wide strips to 4, then rows of one Push bank of 8
// up to 32, then 16 a row. The reference renderer's test_plans.
TEST(HdmiMixPageLayout, TheTemplateGoesByTheNumberOfPlaces) {
	struct Case {
		int places, columns, rows;
		Template kind;
	};
	for (Case const c : {Case{0, 4, 1, Template::wide}, Case{1, 4, 1, Template::wide}, Case{2, 4, 1, Template::wide},
	                     Case{4, 4, 1, Template::wide}, Case{5, 8, 1, Template::full},
	                     Case{8, 8, 1, Template::full}, Case{9, 8, 2, Template::half},
	                     Case{16, 8, 2, Template::half}, Case{17, 8, 4, Template::quarter},
	                     Case{32, 8, 4, Template::quarter}, Case{33, 16, 4, Template::mini},
	                     Case{64, 16, 4, Template::mini}, Case{200, 16, 4, Template::mini}}) {
		page::Plan const plan = page::planFor(c.places);
		CHECK_EQUAL(c.columns, plan.columns);
		CHECK_EQUAL(c.rows, plan.rows);
		CHECK(c.kind == plan.kind);
	}
}

// Section 5's table: strip sizes 224 x 896, 224 x 444, 224 x 218, 112 x 218; boxes left to right, then the next row,
// 8 px between rows.
TEST(HdmiMixPageLayout, StripsSitInRowsOfTheirTemplate) {
	CHECK((hdmi::Rect{104, 176, 224, 896} == page::stripRect(0, page::planFor(8))));
	CHECK((hdmi::Rect{104 + 7 * 224, 176, 224, 896} == page::stripRect(7, page::planFor(8))));
	CHECK((hdmi::Rect{104 + 224, 176 + 452, 224, 444} == page::stripRect(9, page::planFor(16))));
	CHECK((hdmi::Rect{104, 176 + 3 * 226, 224, 218} == page::stripRect(24, page::planFor(32))));
	CHECK((hdmi::Rect{104 + 15 * 112, 176 + 3 * 226, 112, 218} == page::stripRect(63, page::planFor(64))));
}

// Section 5: one row with fewer places than columns is centered, wide strips 448 px, full 224. The reference's
// test_one_row_is_centered.
TEST(HdmiMixPageLayout, OneRowIsCentered) {
	struct Case {
		int places;
		std::vector<hdmi::Rect> boxes;
	};
	Case const all[] = {
	    {1, {{776, 176, 448, 896}}},
	    {2, {{552, 176, 448, 896}, {1000, 176, 448, 896}}},
	    {3, {{328, 176, 448, 896}, {776, 176, 448, 896}, {1224, 176, 448, 896}}},
	    {4, {{104, 176, 448, 896}, {552, 176, 448, 896}, {1000, 176, 448, 896}, {1448, 176, 448, 896}}},
	    {5, {{440, 176, 224, 896}, {664, 176, 224, 896}}},
	    {8, {{104, 176, 224, 896}, {328, 176, 224, 896}}},
	    {9, {{104, 176, 224, 444}, {328, 176, 224, 444}}},
	};
	for (Case const& c : all) {
		page::Plan const plan = page::planFor(c.places);
		for (size_t i = 0; i < c.boxes.size(); i++) {
			CHECK_TEXT((c.boxes[i] == page::stripRect(int(i), plan)), std::to_string(c.places).c_str());
		}
	}
}

// Section 5: a wide strip's key, at scale 5, takes 14 characters a line. The reference's
// test_wide_names_fit_14_characters_a_line.
TEST(HdmiMixPageLayout, WideNamesFitFourteenCharactersALine) {
	CHECK((std::vector<std::string>{"RHODES MK2", "STAGE"} == page::nameLines("RHODES MK2 STAGE", 2, 14)));
	CHECK((std::vector<std::string>{"FIELD", "RECORDING 128"} == page::nameLines("FIELD RECORDING 128", 2, 14)));
	page::cases::Case c = page::cases::straight("two-tracks");
	c.view.strips[0].name = "FIELD RECORDING 128";
	std::vector<page::Drawn> texts;
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	painter.log(&texts);
	painter.draw(c.view, c.push, px);
	bool first = false, second = false;
	for (page::Drawn const& d : texts) {
		first = first || (d.text == "FIELD" && d.scale == 5);
		second = second || (d.text == "RECORDING 128" && d.scale == 5);
	}
	CHECK(first);
	CHECK(second);
}

// Section 5, "Heading": the grid column and the type, or TRACK n when the name's first whole word (capitals) is the
// type, so a number over a number (1 SYNTH over SYNTH 0) never reads as swapped. The reference's
// test_heading_says_track_when_the_name_starts_with_the_type.
TEST(HdmiMixPageLayout, HeadingSaysTrackWhenTheNameStartsWithTheType) {
	using K = engine_status::Kind;
	struct Case {
		int number;
		K kind;
		char const* name;
		char const* heading;
	};
	for (Case const c : {Case{1, K::synth, "SYNTH 1", "TRACK 1"}, Case{2, K::synth, "SYNTH 0", "TRACK 2"},
	                     Case{6, K::midi, "MIDI 3", "TRACK 6"}, Case{8, K::cv, "CV 1", "TRACK 8"},
	                     Case{1, K::kit, "TR-808", "1 KIT"}, Case{2, K::synth, "SUB BASS", "2 SYNTH"},
	                     Case{3, K::synth, "SYNTHWAVE", "3 SYNTH"}, Case{16, K::synth, "synth 4", "TRACK 16"}}) {
		STRCMP_EQUAL_TEXT(c.heading, page::heading(c.number, c.kind, c.name).c_str(), c.name);
	}
}

// Section 5: 64 strips fit on the screen without overlapping, inside the mix area (x 104-1895, y 176-1071).
TEST(HdmiMixPageLayout, SixtyFourStripsFitWithoutOverlapping) {
	page::Plan const plan = page::planFor(64);
	std::vector<hdmi::Rect> rects;
	for (int i = 0; i < 64; i++) {
		hdmi::Rect const r = page::stripRect(i, plan);
		CHECK(r.x >= 104 && r.x + r.width <= 1896 && r.y >= 176 && r.y + r.height <= 1072);
		for (hdmi::Rect const& o : rects) {
			bool const apart = r.x + r.width <= o.x || o.x + o.width <= r.x || r.y + r.height <= o.y
			                   || o.y + o.height <= r.y;
			CHECK(apart);
		}
		rects.push_back(r);
	}
}

// Section 5, "Meter": even in dB from -48 to +6: floor((dB + 48) x pixels / 54 + 0.5). The reference's
// test_meter_heights.
TEST(HdmiMixPageLayout, MeterHeightsAreEvenInDecibels) {
	CHECK_EQUAL(0, page::meterHeight(readout::kSilent, 702));
	CHECK_EQUAL(0, page::meterHeight(-60, 702));
	CHECK_EQUAL(0, page::meterHeight(-48, 702));
	CHECK_EQUAL(624, page::meterHeight(0, 702));
	CHECK_EQUAL(702, page::meterHeight(6, 702));
	CHECK_EQUAL(702, page::meterHeight(20, 702));
	CHECK_EQUAL(216, page::meterHeight(-12, 324));
	CHECK_EQUAL(144, page::meterHeight(0, 162));
	CHECK_EQUAL(56, page::meterHeight(-24, 126));
}

// Section 5, "Fader mark": the volume knob's gain on the meter's scale, as push-mix-page.md section 13 lists it.
TEST(HdmiMixPageLayout, FaderHeightsAreTheKnobsGainOnTheMetersScale) {
	CHECK_EQUAL(624, page::faderHeight(102, 702)); // the 0 dB tick
	CHECK_EQUAL(675, page::faderHeight(128, 702)); // +3.9 dB
	CHECK_EQUAL(519, page::faderHeight(64, 702));  // -8.1 dB
	CHECK_EQUAL(144, page::faderHeight(102, 162));
	CHECK_EQUAL(0, page::faderHeight(6, 702)); // under -48 dB
	CHECK_EQUAL(0, page::faderHeight(0, 702));
	for (int n = 0; n <= 128; n++) { // the Push's marks point at the same dB: its meter has 81 px
		CHECK_EQUAL(surface::mix::faderMarkHeight(n), page::faderHeight(n, 81));
	}
}

// Section 5, "Name key": 8 characters a line; in full strips a long name wraps at a space, whole words on the second
// line unless it ends in a number, which is kept. The reference's test_long_names_wrap_in_full_strips_and_keep_their_
// number, and a first word longer than 8 cut at 8.
TEST(HdmiMixPageLayout, LongNamesWrapInFullStripsAndKeepTheirNumber) {
	using Lines = std::vector<std::string>;
	CHECK(Lines({"RHODES", "MK2"}) == page::nameLines("RHODES MK2 STAGE", 2, 8));
	CHECK(Lines({"FIELD", "RECOR128"}) == page::nameLines("FIELD RECORDING 128", 2, 8));
	CHECK(Lines({"SUB BASS"}) == page::nameLines("SUB BASS", 2, 8));
	CHECK(Lines({"FIELD128"}) == page::nameLines("FIELD REC 128", 1, 8));
	CHECK(Lines({"SUPERSAW", "LEAD"}) == page::nameLines("SUPERSAWLEAD", 2, 8));
	CHECK(Lines({"RHODES"}) == page::nameLines("rhodes", 2, 8));
}

// Section 8: the banner's text, made in this order: capitals, each newline a space, trailing spaces dropped; scale 10
// up to 30 characters, else 8 and cut to 38, trailing spaces dropped again. A popup with no text is the menu panel's.
TEST(HdmiMixPageLayout, TheBannersTextFollowsTheOrderOfSteps) {
	popup_text::State popup;
	CHECK_FALSE(page::bannerFor(popup));
	popup.kind = popup_text::Kind::popup;
	CHECK_FALSE(page::bannerFor(popup)); // no text: the panel
	std::strcpy(popup.text.data(), "Filter freq:\n32  ");
	auto banner = page::bannerFor(popup);
	CHECK(banner.has_value());
	STRCMP_EQUAL("FILTER FREQ: 32", banner->text.c_str());
	CHECK_EQUAL(10, banner->scale);
	std::strcpy(popup.text.data(), "123456789 123456789 123456789 "); // 30 with its space: dropped first, still 10
	CHECK_EQUAL(10, page::bannerFor(popup)->scale);
	std::strcpy(popup.text.data(), "Saving song 'a much longer name than fits there'");
	banner = page::bannerFor(popup);
	CHECK_EQUAL(8, banner->scale);
	STRCMP_EQUAL("SAVING SONG 'A MUCH LONGER NAME THAN F", banner->text.c_str());
	std::strcpy(popup.text.data(), "1234567890123456789012345678901234567 abc");
	STRCMP_EQUAL("1234567890123456789012345678901234567", page::bannerFor(popup)->text.c_str());
}

// Section 2: the panel shows while a menu is open, or a popup shows with no text the host can read.
TEST(HdmiMixPageLayout, ThePanelShowsForAMenuOrATextlessPopup) {
	popup_text::State popup;
	CHECK_FALSE(page::panelFor(popup, false));
	CHECK(page::panelFor(popup, true));
	popup.kind = popup_text::Kind::working;
	CHECK(page::panelFor(popup, false));
	std::strcpy(popup.text.data(), "Loading");
	CHECK_FALSE(page::panelFor(popup, false));
}

namespace {
namespace es = engine_status;

/// A magnitude this many dB from the meters' 0 dB.
int32_t mixAt(double db) {
	return int32_t(readout::kMixFullScale * std::pow(10, db / 20));
}

/// What the kiosk reads of an engine playing a song with this many tracks, all synths, grid column g being track g,
/// named T1, T2, ...; published once (dashboards 1, heartbeat 1).
hdmi::MirrorSnapshot song(int tracks) {
	hdmi::MirrorSnapshot s;
	s.heartbeat = 1;
	s.dashboards = 1;
	s.dashboard.statusRead = true;
	es::Status& st = s.dashboard.status;
	st.song = st.playing = true;
	std::strcpy(st.songName, "Night bus");
	st.bpm = 100;
	st.bar = 12;
	st.beat = 3;
	st.trackCount = st.gridCount = tracks;
	st.currentTrack = -1;
	for (int g = 0; g < tracks && g < es::kMaxTracks; g++) {
		st.grid[g] = uint8_t(g);
		std::snprintf(st.tracks[g].name, sizeof st.tracks[g].name, "T%d", g + 1);
		st.tracks[g].kind = es::Kind::synth;
		st.tracks[g].hue = 64;
	}
	return s;
}

/// The next publish of everything: a new heartbeat and dashboard.
void publish(hdmi::MirrorSnapshot& s) {
	s.heartbeat += 0.25;
	s.dashboards++;
}
} // namespace

TEST_GROUP(HdmiMixPageModel){};

// Section 10: with no engine, ENGINE STARTING for 20 s (the engine restarts, or the kiosk is up first), then ENGINE NOT
// RUNNING; nothing in the header's left and middle, "--" for every engine value, the board's CPU still shown.
TEST(HdmiMixPageModel, WithoutAnEngineStartingThenNotRunningAfterTwentySeconds) {
	page::Model model;
	hdmi::MirrorSnapshot none;
	page::View v = model.update(none, false, 19.4, 100);
	CHECK(page::Message::starting == v.message);
	STRCMP_EQUAL("", v.song.c_str());
	CHECK(mix::Play::none == v.play);
	STRCMP_EQUAL("--", v.load.value.c_str());
	STRCMP_EQUAL("--", v.underruns.value.c_str());
	STRCMP_EQUAL("--", v.output.value.c_str());
	STRCMP_EQUAL("19%", v.cpu.value.c_str());
	CHECK(page::Message::starting == model.update(none, false, 19, 119.9).message);
	CHECK(page::Message::notRunning == model.update(none, false, 19, 120).message);
	CHECK_FALSE(model.view().banner.has_value());
	CHECK_FALSE(model.view().panel);
}

// Section 10, the start screen: while the engine starts, and as the kiosk starts, for 3 s at least, with the header live;
// not over a menu, a banner or a WAV take, nor in place of ENGINE NOT RUNNING.
TEST(HdmiMixPageModel, TheStartScreenShowsAsTheKioskOrTheEngineStarts) {
	page::Model model(std::string("1a2b3c4d"));
	hdmi::MirrorSnapshot s = song(8);
	auto const starts = [&](bool running, double now) {
		publish(s);
		return model.update(s, running, 5, now).start.has_value();
	};
	CHECK_TRUE(starts(true, 100)); // the kiosk comes after the engine, as at boot
	STRCMP_EQUAL("1a2b3c4d", model.view().start->c_str());
	CHECK(page::Message::none == model.view().message);
	CHECK_FALSE(model.view().song.empty());
	CHECK_TRUE(starts(true, 102.9));
	CHECK_FALSE(starts(true, 103));
	CHECK_FALSE(starts(true, 200));
	CHECK_TRUE(starts(false, 201)); // the engine starts again
	CHECK_TRUE(starts(false, 208));
	CHECK_FALSE(starts(true, 209)); // its song is up, and 3 s are over
	CHECK_TRUE(starts(false, 300));
	CHECK_FALSE(starts(false, 320));
	CHECK(page::Message::notRunning == model.view().message);

	page::Model covered(std::string("1a2b3c4d"));
	s.dashboard.status.menu = true;
	CHECK_FALSE(covered.update(s, true, 5, 0).start.has_value());
	page::Model none;
	s.dashboard.status.menu = false;
	CHECK_FALSE(none.update(s, true, 5, 0).start.has_value());
}

// Section 10: an engine whose state hasn't been read yet (statusRead false, or no dashboard published) is starting, for
// as long as that lasts.
TEST(HdmiMixPageModel, AnEngineWhoseStateIsntReadYetIsStarting) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.statusRead = false;
	CHECK(page::Message::starting == model.update(s, true, 5, 0).message);
	CHECK(page::Message::starting == model.update(s, true, 5, 60).message);
	STRCMP_EQUAL("--", model.view().load.value.c_str());
	s.dashboard.statusRead = true;
	CHECK(page::Message::none == model.update(s, true, 5, 60.1).message);
}

// Section 5, the header: the song cut keeping its number, Session or Arranger with the strips drawn and the tracks,
// the selected track's name cut to 10, the transport as on the Push.
TEST(HdmiMixPageModel, TheHeaderSaysTheSongModeCountAndSelection) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	es::Status& st = s.dashboard.status;
	std::strcpy(st.songName, "The very long name of a song 1");
	std::strcpy(st.tracks[3].name, "Rhodes MK2 Stage");
	st.current = st.tracks[3];
	st.currentTrack = 3;
	page::View v = model.update(s, true, 5, 0);
	STRCMP_EQUAL("THE VERY LONG N1", v.song.c_str());
	STRCMP_EQUAL("SESSION - 8 TRACKS", v.mode.c_str());
	STRCMP_EQUAL("RHODES MK2", v.selected.c_str());
	CHECK(mix::Play::playing == v.play);
	STRCMP_EQUAL("12.3", v.position.c_str());
	STRCMP_EQUAL("100.0", v.bpm.c_str());
	CHECK(v.strips[3].selected);
	CHECK_FALSE(v.strips[2].selected);

	st.songName[0] = '\0';
	st.arranger = true;
	st.trackCount = 1;
	st.gridCount = 1;
	st.current.kind = es::Kind::none;
	st.recording = st.externalClock = true;
	st.bpm = 174.5f;
	publish(s);
	v = model.update(s, true, 5, 0.1);
	STRCMP_EQUAL("UNSAVED SONG", v.song.c_str());
	STRCMP_EQUAL("ARRANGER - 1 TRACK", v.mode.c_str());
	STRCMP_EQUAL("", v.selected.c_str());
	CHECK(mix::Play::recording == v.play);
	CHECK(v.external);
	STRCMP_EQUAL("174.5", v.bpm.c_str());

	st.playing = st.recording = false;
	st.trackCount = 50;
	st.gridCount = 48;
	publish(s);
	v = model.update(s, true, 5, 0.2);
	STRCMP_EQUAL("ARRANGER - 48/50 TRACKS", v.mode.c_str());
	CHECK(mix::Play::stopped == v.play);
	STRCMP_EQUAL("STOP", v.position.c_str());
	CHECK_EQUAL(48, v.places);

	st.playing = st.countIn = true;
	publish(s);
	STRCMP_EQUAL("COUNT", model.update(s, true, 5, 0.3).position.c_str());
}

// Section 5: the tempo shown is held to 0 - 99999 (five digits: at scale 8, 232 px of BPM's 240), whatever the engine
// says; a bar past 9999 is shown as it is (the Painter shrinks it).
TEST(HdmiMixPageModel, TheTempoShownStaysInItsPlace) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	es::Status& st = s.dashboard.status;
	st.bar = 12345;
	st.beat = 1;
	st.bpm = 1e9f;
	page::View v = model.update(s, true, 5, 0);
	STRCMP_EQUAL("12345.1", v.position.c_str());
	STRCMP_EQUAL("99999", v.bpm.c_str());
	st.bpm = -5;
	publish(s);
	STRCMP_EQUAL("0.0", model.update(s, true, 5, 0.1).bpm.c_str());
	st.bpm = std::nanf("");
	publish(s);
	STRCMP_EQUAL("0.0", model.update(s, true, 5, 0.2).bpm.c_str());
	st.bpm = 999.94f;
	publish(s);
	STRCMP_EQUAL("999.9", model.update(s, true, 5, 0.3).bpm.c_str());
}

// Section 6: strip i is grid column i (at most 64); an output past the 64 listed has no strip, its place black; a
// dimmed track is one the engine wouldn't play: !soloed && (muted || off || anySolo).
TEST(HdmiMixPageModel, StripsAreTheGridsColumns) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(70);
	es::Status& st = s.dashboard.status;
	st.grid[0] = 5;
	st.grid[5] = 0;
	st.grid[2] = es::kNotListed;
	st.tracks[1].muted = true;
	st.tracks[3].off = true;
	st.tracks[6].kind = es::Kind::midi;
	page::View v = model.update(s, true, 5, 0);
	CHECK_EQUAL(64, v.places);
	CHECK(v.strips[0].shown);
	CHECK_EQUAL(1, v.strips[0].number);
	STRCMP_EQUAL("T6", v.strips[0].name.c_str());
	CHECK_FALSE(v.strips[2].shown);
	CHECK(v.strips[63].shown);
	CHECK(v.strips[1].dimmed);
	CHECK(v.strips[3].dimmed);
	CHECK(v.strips[3].off);
	CHECK_FALSE(v.strips[4].dimmed);
	CHECK_FALSE(v.strips[6].metered);
	CHECK(v.strips[4].metered);
	CHECK_EQUAL(mix::trackColor(64), v.strips[4].color);

	st.tracks[4].soloed = true;
	st.tracks[1].soloed = true;
	st.anySolo = true;
	publish(s);
	v = model.update(s, true, 5, 0.1);
	CHECK(v.strips[4].soloed);
	CHECK_FALSE(v.strips[4].dimmed);
	CHECK_FALSE(v.strips[1].dimmed); // soloed wins over muted
	CHECK(v.strips[7].dimmed);
}

// Section 5: the volume is the engine's (engine_status::Track::volume); a track without one has no mark.
TEST(HdmiMixPageModel, AFaderMarkOnlyForATrackWithAVolume) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(3);
	es::Track* const tracks = s.dashboard.status.tracks;
	tracks[0].hasVolume = true;
	tracks[0].volume = 87;
	tracks[2].kind = es::Kind::midi;
	page::View const& v = model.update(s, true, 5, 0);
	CHECK(v.strips[0].volume == std::optional<int>(87));
	CHECK_FALSE(v.strips[1].volume.has_value()); // a synth with no active clip
	CHECK_FALSE(v.strips[2].volume.has_value());
}

// Section 5: the peak is Ballistics' held number; the level is where the meter stands, in whole dB, changing at most
// every 0.25 s, up or down. Silence (or under -48 dB) is no number ("--").
TEST(HdmiMixPageModel, TheLevelNumberChangesAtMostFourTimesASecond) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(1);
	s.dashboard.peaks[0] = mixAt(-10);
	page::View v = model.update(s, true, 5, 0);
	STRCMP_EQUAL("-10", v.strips[0].levelText.c_str());
	STRCMP_EQUAL("-10", v.strips[0].peakText.c_str());
	DOUBLES_EQUAL(-10, v.strips[0].level, 0.01);
	s.dashboard.peaks[0] = mixAt(-4);
	publish(s);
	v = model.update(s, true, 5, 0.1);
	STRCMP_EQUAL("-10", v.strips[0].levelText.c_str()); // 0.1 s since it changed
	STRCMP_EQUAL("-4", v.strips[0].peakText.c_str());    // a peak rises at once
	DOUBLES_EQUAL(-4, v.strips[0].level, 0.01);           // the meter too
	publish(s);
	v = model.update(s, true, 5, 0.25);
	STRCMP_EQUAL("-4", v.strips[0].levelText.c_str());
	s.dashboard.peaks[0] = mixAt(2.4);
	publish(s);
	v = model.update(s, true, 5, 0.3);
	STRCMP_EQUAL("-4", v.strips[0].levelText.c_str());
	STRCMP_EQUAL("+2", v.strips[0].peakText.c_str());
	CHECK(v.strips[0].over);
	s.dashboard.peaks[0] = 0;
	publish(s);
	v = model.update(s, true, 5, 3.0);
	STRCMP_EQUAL("", v.strips[0].levelText.c_str()); // fallen to silence
	model.update(s, true, 5, 3.1);                   // no new publish: the meters wait for one
	CHECK(model.view().strips[0].level < -48);
}

// Section 7: LOAD warns from 70% (quiet again under 65) and alarms from 90% (a warning again under 85), the readout's
// rules; the value as on the Push, at most 999%.
TEST(HdmiMixPageModel, LoadWarnsAndAlarmsWithHysteresis) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(1);
	struct Step {
		double load;
		char const* value;
		readout::Alert alert;
	};
	double now = 0;
	for (Step const step : {Step{69, "69%", page::Alert::quiet}, Step{70, "70%", page::Alert::warning},
	                        Step{66, "66%", page::Alert::warning}, Step{64, "64%", page::Alert::quiet},
	                        Step{90, "90%", page::Alert::alarm}, Step{86, "86%", page::Alert::alarm},
	                        Step{84, "84%", page::Alert::warning}, Step{1500, "999%", page::Alert::alarm}}) {
		s.audioLoad = step.load;
		publish(s);
		page::View const& v = model.update(s, true, 5, now += 0.25);
		STRCMP_EQUAL(step.value, v.load.value.c_str());
		CHECK(step.alert == v.load.alert);
	}
}

// Section 7: an underrun is an alarm for 30 s after the count last rose, then AMBER ("past") until 60 s, then quiet;
// the count stays. The first count seen is old.
TEST(HdmiMixPageModel, AnUnderrunIsAnAlarmForThirtySecondsThenPastUntilSixty) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(1);
	s.underruns = 2;
	CHECK(page::Alert::quiet == model.update(s, true, 5, 0).underruns.alert);
	STRCMP_EQUAL("2", model.view().underruns.value.c_str());
	s.underruns = 3;
	publish(s);
	CHECK(page::Alert::alarm == model.update(s, true, 5, 10).underruns.alert);
	CHECK(page::Alert::alarm == model.update(s, true, 5, 39.9).underruns.alert);
	CHECK(page::Alert::past == model.update(s, true, 5, 40).underruns.alert);
	CHECK(page::Alert::past == model.update(s, true, 5, 69.9).underruns.alert);
	CHECK(page::Alert::quiet == model.update(s, true, 5, 70).underruns.alert);
	STRCMP_EQUAL("3", model.view().underruns.value.c_str());
	s.underruns = 1000;
	publish(s);
	STRCMP_EQUAL("1K+", model.update(s, true, 5, 71).underruns.value.c_str());
}

// Section 7: OUTPUT is the output's peak in whole dBFS, falling as a meter's does, -INF under -60; CLIP, an alarm, for
// 10 s after the last sample at 0.999 of full scale.
TEST(HdmiMixPageModel, TheOutputSaysClipForTenSeconds) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(1);
	s.outputPeak = int32_t(readout::kOutputFullScale * std::pow(10, -12 / 20.0));
	STRCMP_EQUAL("-12", model.update(s, true, 5, 0).output.value.c_str());
	CHECK(page::Alert::quiet == model.view().output.alert);
	s.outputPeak = readout::kClippedPeak;
	publish(s);
	model.update(s, true, 5, 1);
	STRCMP_EQUAL("CLIP", model.view().output.value.c_str());
	CHECK(page::Alert::alarm == model.view().output.alert);
	s.outputPeak = 0;
	publish(s);
	STRCMP_EQUAL("CLIP", model.update(s, true, 5, 10.9).output.value.c_str());
	publish(s);
	STRCMP_EQUAL("-INF", model.update(s, true, 5, 11).output.value.c_str());
}

// Section 10: a song gone shows NO SONG only after 0.5 s (a load doesn't flash), the last song staying until then; at
// the engine's start, with no song yet, it is starting meanwhile.
TEST(HdmiMixPageModel, NoSongOnlyAfterHalfASecond) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	model.update(s, true, 5, 0);
	s.dashboard.status = {};
	publish(s);
	page::View v = model.update(s, true, 5, 1);
	CHECK(page::Message::none == v.message);
	STRCMP_EQUAL("NIGHT BUS", v.song.c_str());
	v = model.update(s, true, 5, 1.5);
	CHECK(page::Message::noSong == v.message);
	STRCMP_EQUAL("NO SONG", v.song.c_str());
	CHECK(v.songDim);
	STRCMP_EQUAL("", v.mode.c_str());
	CHECK(mix::Play::none == v.play);
	CHECK_FALSE(v.strips[0].shown);

	page::Model fresh;
	CHECK(page::Message::starting == fresh.update(s, true, 5, 0).message);
	CHECK(page::Message::starting == fresh.update(s, true, 5, 0.4).message);
	CHECK(page::Message::noSong == fresh.update(s, true, 5, 0.5).message);
}

// Section 10: an engine that restarts starts with no song shown: the song before it went isn't shown again while the
// new engine has none (it is starting for 0.5 s, then NO SONG), nor does an old song's going count toward the 0.5 s.
TEST(HdmiMixPageModel, AnEngineRestartForgetsTheSongShown) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	CHECK(page::Message::none == model.update(s, true, 5, 0).message);
	model.update(s, false, 5, 1);
	s.dashboard.status = {};
	publish(s);
	page::View v = model.update(s, true, 5, 2);
	CHECK(page::Message::starting == v.message);
	STRCMP_EQUAL("", v.song.c_str());
	CHECK(page::Message::starting == model.update(s, true, 5, 2.4).message);
	CHECK(page::Message::noSong == model.update(s, true, 5, 2.5).message);

	page::Model gone; // a song gone just before the engine went: its time doesn't carry over
	hdmi::MirrorSnapshot t = song(8);
	gone.update(t, true, 5, 0);
	t.dashboard.status = {};
	publish(t);
	gone.update(t, true, 5, 0.1);
	gone.update(t, false, 5, 0.2);
	publish(t);
	CHECK(page::Message::starting == gone.update(t, true, 5, 30).message);
}

// Section 8: the popup's text in the shared memory is the banner; a menu, or a popup with no text, is the panel, which
// wins over a banner; neither shows while the engine is starting or not running (the popup is then stale). With no
// song they still show.
TEST(HdmiMixPageModel, OverlaysComeFromThePopupAndTheMenu) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.popup.kind = popup_text::Kind::notification;
	std::strcpy(s.dashboard.popup.text.data(), "Filter freq: 32");
	page::View v = model.update(s, true, 5, 0);
	CHECK(v.banner.has_value());
	STRCMP_EQUAL("FILTER FREQ: 32", v.banner->text.c_str());
	CHECK_FALSE(v.panel);
	s.dashboard.status.menu = true;
	s.frames = 9;
	publish(s);
	v = model.update(s, true, 5, 0.1);
	CHECK(v.panel);
	CHECK_EQUAL(9, v.frames);
	CHECK_FALSE(v.banner.has_value());
	s.dashboard.status = {};
	s.dashboard.status.menu = true; // a menu with no song: the browser, loading one
	publish(s);
	model.update(s, true, 5, 1);
	v = model.update(s, true, 5, 1.6);
	CHECK(page::Message::noSong == v.message);
	CHECK(v.panel);
	v = model.update(s, false, 5, 1.7);
	CHECK(page::Message::starting == v.message);
	CHECK_FALSE(v.panel);
	CHECK_FALSE(v.banner.has_value());
}

// Sections 5 and 8: while the banner or the panel shows, overs wait: no box, the peak number plain, and the over's
// 3 s don't run; seen afterward.
TEST(HdmiMixPageModel, OversWaitWhileCovered) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.popup.kind = popup_text::Kind::popup;
	std::strcpy(s.dashboard.popup.text.data(), "Saving");
	s.dashboard.peaks[0] = mixAt(3);
	page::View v = model.update(s, true, 5, 0);
	CHECK_FALSE(v.strips[0].over);
	STRCMP_EQUAL("+3", v.strips[0].peakText.c_str());
	s.dashboard.peaks[0] = 0;
	for (double t = 0.1; t < 5; t += 0.1) {
		publish(s);
		model.update(s, true, 5, t);
	}
	s.dashboard.popup = {};
	publish(s);
	v = model.update(s, true, 5, 5);
	CHECK(v.strips[0].over);
	STRCMP_EQUAL("+3", v.strips[0].peakText.c_str());
}

// --- The painter (seams 2 and 4) ---
namespace {
namespace cases = page::cases;

struct Reference {
	char const* name;
	uint32_t bands[1080 / 8];
};
Reference const kReferences[] = {
#include "hdmi_mix_page_bands.inc"
};
Reference const kSongReferences[] = {
#include "hdmi_song_compressor_reference.inc"
};
Reference const kHazeReferences[] = {
#include "hdmi_haze_reference.inc"
};

/// zlib's CRC-32, as the reference's checksums are made.
uint32_t crc32(uint32_t crc, uint8_t const* data, size_t size) {
	static auto const table = [] {
		std::array<uint32_t, 256> t{};
		for (uint32_t n = 0; n < 256; n++) {
			uint32_t c = n;
			for (int k = 0; k < 8; k++) {
				c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			}
			t[n] = c;
		}
		return t;
	}();
	crc = ~crc;
	for (size_t i = 0; i < size; i++) {
		crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	}
	return ~crc;
}

struct Picture {
	std::vector<uint32_t> px = std::vector<uint32_t>(size_t(page::kWidth) * page::kHeight);
	std::vector<page::Drawn> texts;
	std::vector<hdmi::Rect> meters;
	/// A fresh painter's whole picture of a case.
	explicit Picture(cases::Case const& c) {
		page::Painter painter;
		painter.log(&texts);
		painter.draw(c.view, c.push, px);
		meters = painter.meters();
	}
	Picture() = default;
	uint32_t band(int b) const {
		std::vector<uint8_t> rgb;
		rgb.reserve(8 * 1920 * 3);
		for (size_t i = size_t(b) * 8 * 1920; i < size_t(b + 1) * 8 * 1920; i++) {
			rgb.push_back(uint8_t(px[i] >> 16));
			rgb.push_back(uint8_t(px[i] >> 8));
			rgb.push_back(uint8_t(px[i]));
		}
		return crc32(0, rgb.data(), rgb.size());
	}
};

/// The bands of the reference picture this case's picture differs in, but those excluded: in the menu's panel (menu,
/// no-song-menu) the
/// reference's stand-in OLED word SWING sits at an odd x (451) the Push's 2x OLED grid can't reach (rows 296-327: bands
/// 37 to 40).
std::string differingBands(std::string const& name, Picture const& p) {
	for (Reference const& r : kReferences) {
		if (name != r.name) {
			continue;
		}
		std::string out;
		for (int b = 0; b < 1080 / 8; b++) {
			bool const excluded = (name == "menu" || name == "no-song-menu") && b >= 37 && b <= 40;
			if (!excluded && p.band(b) != r.bands[b]) {
				out += " y" + std::to_string(b * 8);
			}
		}
		return out;
	}
	return "no reference";
}

double luminance(uint16_t c) {
	uint32_t const rgb = hdmi::xrgb(c);
	auto linear = [](uint32_t v) {
		double const s = v / 255.0;
		return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
	};
	return 0.2126 * linear(rgb >> 16 & 0xFF) + 0.7152 * linear(rgb >> 8 & 0xFF) + 0.0722 * linear(rgb & 0xFF);
}
double contrast(uint16_t a, uint16_t b) {
	double const la = luminance(a), lb = luminance(b);
	return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
} // namespace

TEST_GROUP(HdmiMixPagePixels){};

// Seam 2: each state of section 10, drawn from the reference's numbers, is the reference picture
// (docs/ux/hdmi-mix-page/*.png) pixel for pixel, compared as CRC-32s of every 8 rows (hdmi_mix_page_bands.inc, made by
// hdmi_mix_page.py --bands). In the menu's panel, the rows of the OLED stand-in's SWING are excluded.
TEST(HdmiMixPagePixels, EachStateIsTheReferencePicture) {
	CHECK_EQUAL(22, cases::names().size());
	for (std::string const& name : cases::names()) {
		STRCMP_EQUAL(("" + name).c_str(), (name + differingBands(name, Picture(cases::straight(name)))).c_str());
	}
}

// Seam 2, through the kiosk's model: shared memory fed over made-up time (HdmiPageShot's states) draws the same
// pictures.
TEST(HdmiMixPagePixels, TheModelOverTimeDrawsTheReferencePictures) {
	for (std::string const& name : cases::names()) {
		STRCMP_EQUAL(("" + name).c_str(), (name + differingBands(name, Picture(cases::throughModel(name)))).c_str());
	}
}

// The song's compressor in the left margin (docs/ux/push-song-compressor.md section 5, hdmi_song_compressor_reference.inc):
// its two pictures, drawn whole, and drawn over the picture before it with nothing but its own place touched. Off, nothing.
TEST(HdmiMixPagePixels, TheSongsCompressorHasASmallCellInTheMargin) {
	for (Reference const& r : kSongReferences) {
		cases::Case c = cases::straight(std::string_view(r.name) == "hdmi" ? "normal" : "tracks-32");
		page::Painter painter;
		Picture p;
		painter.draw(c.view, c.push, p.px);
		std::vector<uint32_t> const without = p.px;
		c.view.reduction = "-3";
		std::vector<hdmi::Rect> const changed = painter.draw(c.view, c.push, p.px);
		CHECK_EQUAL(1u, changed.size());
		CHECK((changed.at(0) == hdmi::Rect{8, 996, 92, 64}));
		Picture const whole(c);
		CHECK(whole.px == p.px);
		for (int b = 0; b < 1080 / 8; b++) {
			CHECK_EQUAL(r.bands[b], p.band(b));
		}
		c.view.reduction.clear();
		painter.draw(c.view, c.push, p.px);
		CHECK(p.px == without);
	}
}

// Through the model: the most of the last 1.5 s in whole dB, only while the engine says the compressor is on.
TEST(HdmiMixPagePixels, TheCellSaysTheMostOfLately) {
	page::Model model;
	hdmi::MirrorSnapshot snap;
	snap.dashboard.statusRead = true;
	es::Status& status = snap.dashboard.status;
	status.song = true;
	auto const at = [&](double now) {
		snap.dashboards++;
		return model.update(snap, true, 10, now).reduction;
	};
	STRCMP_EQUAL("", at(0).c_str()); // an engine that says nothing of it
	std::snprintf(status.songPage.controls[0].name, sizeof status.songPage.controls[0].name, "THRESH");
	STRCMP_EQUAL("0", at(0.1).c_str());
	status.songPage.reduction = 34;
	STRCMP_EQUAL("-3", at(0.2).c_str());
	status.songPage.reduction = 0;
	STRCMP_EQUAL("-3", at(1.6).c_str());
	STRCMP_EQUAL("0", at(1.8).c_str());
	std::snprintf(status.songPage.off, sizeof status.songPage.off, "NO THRESH");
	STRCMP_EQUAL("", at(1.9).c_str());
}

// HAZE frozen (docs/ux/push-haze.md section 6, hdmi_haze_reference.inc): its box in SELECTED's place, whole and over the
// picture before it with nothing but that part of the header touched; and gone with the freeze.
TEST(HdmiMixPagePixels, HazeFrozenTakesTheSelectedLinesPlace) {
	cases::Case c = cases::straight("normal");
	page::Painter painter;
	Picture p;
	painter.draw(c.view, c.push, p.px);
	std::vector<uint32_t> const without = p.px;
	c.view.frozen = true;
	std::vector<hdmi::Rect> const changed = painter.draw(c.view, c.push, p.px);
	CHECK_EQUAL(1u, changed.size());
	CHECK((changed.at(0) == hdmi::Rect{16, 62, 596, 97}));
	Picture const whole(c);
	CHECK(whole.px == p.px);
	for (int b = 0; b < 1080 / 8; b++) {
		CHECK_EQUAL(kHazeReferences[0].bands[b], p.band(b));
	}
	c.view.frozen = false;
	painter.draw(c.view, c.push, p.px);
	CHECK(p.px == without);
}

// A low disk (docs/ux/disk-low.md, hdmi_disk_low_reference.inc): the header's left block in each of the design's pictures,
// pixel for pixel, with nothing else of the screen changed but the rule under it.
TEST(HdmiMixPagePixels, TheHeaderOfALowDiskIsTheDesigns) {
	struct {
		char const* name;
		uint32_t crc;
	} constexpr references[] = {
#include "hdmi_disk_low_reference.inc"
	};
	std::map<std::string, page::WavBlock> const blocks = {
	    {"01-idle-word", {.low = 2, .left = 599}},
	    {"02-idle-after", {.low = 1, .left = 552}},
	    {"03-idle-full", {.low = 1, .left = 0}},
	    {"04-low-during-word", {.state = 2, .time = "12:34", .low = 2, .left = 600}},
	    {"05-low-during", {.state = 2, .time = "12:53", .low = 1, .left = 581}},
	    {"06-last-minute", {.state = 2, .time = "21:52", .low = 1, .left = 42}},
	    {"07-low-with-gap", {.state = 2, .gap = true, .time = "18:22", .low = 1, .left = 252}},
	    {"08-low-haze-frozen", {.state = 2, .time = "12:53", .low = 1, .left = 581}},
	    {"09-full-during", {.state = 4, .error = 5, .detail = "WAV SAVED 22:34", .low = 1}},
	    {"10-full-before", {.state = 4, .error = 5, .detail = "NO WAV STARTED", .low = 1}},
	    {"11-room-again", {.state = 2, .time = "22:34", .name = "DELUQ-20261221-213405"}}};
	Picture const plain(cases::straight("normal"));
	CHECK_EQUAL(blocks.size(), std::size(references));
	for (auto const& r : references) {
		cases::Case c = cases::straight("normal");
		c.view.wav = blocks.at(r.name);
		c.view.frozen = std::string_view(r.name) == "08-low-haze-frozen";
		Picture const p(c);
		std::vector<uint8_t> rgb;
		for (int y = 0; y < page::kHeight; y++) {
			for (int x = 0; x < page::kWidth; x++) {
				uint32_t const pixel = p.px[size_t(y) * page::kWidth + x];
				if (x >= 16 && x < 612 && y >= 62 && y < 159) {
					rgb.insert(rgb.end(), {uint8_t(pixel >> 16), uint8_t(pixel >> 8), uint8_t(pixel)});
				}
				else if (y != 160 && y != 161 && pixel != plain.px[size_t(y) * page::kWidth + x]) {
					FAIL(r.name);
				}
			}
		}
		LONGS_EQUAL_TEXT(r.crc, surface::page_shot::crc32(rgb.data(), rgb.size()), r.name);
	}
}

// An export (docs/ux/push-export-page.md section 5, hdmi_export_reference.inc): its line and bar in the place of the mode, the take and
// HAZE FROZEN, with nothing else touched.
TEST(HdmiMixPagePixels, AnExportHasTheModesPlace) {
	using Kind = page::ExportBlock::Kind;
	struct {
		char const* name;
		std::array<uint32_t, 13> bands; ///< The CRC-32 of every 8 rows of x 16 to 611, y 62 to 158, as RGB bytes
	} const references[] = {
#include "hdmi_export_reference.inc"
	};
	std::map<std::string, page::ExportBlock> const blocks{
	    {"working", {Kind::working, 31}}, {"most", {Kind::working, 100}}, {"done", {Kind::done}}, {"check", {Kind::done, 0, 5}}, {"many", {Kind::done, 0, 120}}, {"failed", {Kind::failed}}};
	LONGS_EQUAL(blocks.size(), std::size(references));
	for (auto const& reference : references) {
		cases::Case c = cases::straight("normal");
		page::Painter painter;
		Picture p;
		painter.draw(c.view, c.push, p.px);
		std::vector<uint32_t> const without = p.px;
		c.view.exporting = blocks.at(reference.name);
		c.view.frozen = true;
		std::vector<hdmi::Rect> const changed = painter.draw(c.view, c.push, p.px);
		CHECK_EQUAL(1u, changed.size());
		CHECK((changed.at(0) == hdmi::Rect{16, 62, 596, 97}));
		for (size_t band = 0; band < reference.bands.size(); band++) {
			std::vector<uint8_t> rgb;
			for (size_t y = 62 + band * 8; y < std::min<size_t>(159, 70 + band * 8); y++) {
				for (size_t x = 16; x < 612; x++) {
					uint32_t const pixel = p.px[y * page::kWidth + x];
					rgb.insert(rgb.end(), {uint8_t(pixel >> 16), uint8_t(pixel >> 8), uint8_t(pixel)});
				}
			}
			CHECK_EQUAL_TEXT(reference.bands[band], surface::page_shot::crc32(rgb.data(), rgb.size()), reference.name);
		}
		c.view.exporting = {};
		c.view.frozen = false;
		painter.draw(c.view, c.push, p.px);
		CHECK(p.px == without);
	}
}

TEST_GROUP(HdmiMixPageText){};

// Section 3: nothing under scale 4 (28 px), and every character drawn has a glyph; section 4: every string reads on
// what it is drawn on, at least 4.5:1. The reference's tests, over every state and 64 tracks.
TEST(HdmiMixPageText, TextIsLargeEnoughHasGlyphsAndReads) {
	std::vector<cases::Case> all;
	for (std::string const& name : cases::names()) {
		all.push_back(cases::straight(name));
	}
	all.push_back(cases::straight("normal", 64, 63, 70));
	for (cases::Case const& c : all) {
		Picture const p(c);
		CHECK(!p.texts.empty());
		for (page::Drawn const& d : p.texts) {
			CHECK_TEXT(d.scale >= page::kMinScale, d.text.c_str());
			for (char const ch : d.text) {
				CHECK_TEXT(ch == ' ' || hdmi::hasGlyph(ch), d.text.c_str());
			}
			CHECK_TEXT(contrast(d.color, d.on) >= 4.5, d.text.c_str());
		}
	}
}

// Section 5: no string in a strip runs into a meter (CLIP OFF at scale 4 would), and every one is inside its strip.
TEST(HdmiMixPageText, NoStripTextRunsIntoAMeterOrOutOfItsStrip) {
	std::vector<cases::Case> all;
	for (std::string const& name : cases::names()) {
		all.push_back(cases::straight(name));
	}
	all.push_back(cases::straight("normal", 64, 63, 70));
	all.push_back(cases::straight("tracks-48", 33, 0, 33));
	for (cases::Case const& c : all) {
		Picture const p(c);
		page::Plan const plan = page::planFor(c.view.places);
		for (page::Drawn const& d : p.texts) {
			if (!d.inStrip) {
				continue;
			}
			int const w = surface::font::width(d.text.size(), d.scale), h = 7 * d.scale;
			for (hdmi::Rect const& m : p.meters) {
				bool const apart = d.x + w <= m.x || m.x + m.width <= d.x || d.y + h <= m.y || m.y + m.height <= d.y;
				CHECK_TEXT(apart, d.text.c_str());
			}
			bool inside = false;
			for (int i = 0; i < c.view.places; i++) {
				hdmi::Rect const r = page::stripRect(i, plan);
				inside = inside || (d.x >= r.x + 4 && d.y >= r.y && d.x + w <= r.x + r.width - 4 && d.y + h <= r.y + r.height);
			}
			CHECK_TEXT(inside, d.text.c_str());
		}
	}
}

// Section 5, "Heading": the normal state's headings as drawn, TRACK n over its three default names.
TEST(HdmiMixPageText, TheHeadingsOverDefaultNamesSayTrack) {
	Picture const p(cases::straight("normal"));
	std::vector<std::string> drawn;
	for (page::Drawn const& d : p.texts) {
		if (d.inStrip && d.y == 176 + 4) {
			drawn.push_back(d.text);
		}
	}
	std::vector<std::string> const expected = {"1 KIT",   "2 SYNTH", "TRACK 3", "4 SYNTH",
	                                           "5 SYNTH", "TRACK 6", "7 AUDIO", "TRACK 8"};
	CHECK(expected == drawn);
}

// Section 5, the wide column: two tracks (the first live grab), strip 1's box at x 552, its parts from x 556. The
// reference's test_wide_strip_parts.
TEST(HdmiMixPageText, WideStripPartsSitWhereTheTemplateSays) {
	Picture const p(cases::straight("two-tracks"));
	auto drawn = [&](int x, int y, char const* text, int scale) {
		return std::any_of(p.texts.begin(), p.texts.end(), [&](page::Drawn const& d) {
			return d.inStrip && d.x == x && d.y == y && d.text == text && d.scale == scale;
		});
	};
	CHECK(drawn(562, 272, "-15", 10));      // peak: 6, 96; scale 10, never above bar.beat
	CHECK(drawn(562, 236, "PEAK", 4));      // 6, 60
	CHECK(drawn(562, 376, "LEVEL", 4));     // 6, 200
	CHECK(drawn(562, 412, "-16", 9));       // level: 6, 236; scale 9
	CHECK(drawn(673, 1004, "SYNTH 1", 5));  // key at 0, 800, 440 x 92: one line, scale 5, centered
	CHECK(drawn(562, 180, "TRACK 1", 5));   // heading, scale 5
	CHECK(std::find(p.meters.begin(), p.meters.end(), hdmi::Rect{764, 236, 200, 702}) != p.meters.end()); // 208, 60
}

// Section 5: in a wide strip CLIP OFF is one line, at x 6, centered in the MUTE box's place (402, 60).
TEST(HdmiMixPageText, ClipOffIsOneLineInAWideStrip) {
	cases::Case c = cases::straight("two-tracks");
	c.view.strips[0].off = true;
	Picture const p(c);
	bool seen = false;
	for (page::Drawn const& d : p.texts) {
		seen = seen || (d.text == "CLIP OFF" && d.x == 562 && d.y == 176 + 402 + 16 && d.scale == 4);
		CHECK(d.text != "CLIP");
	}
	CHECK(seen);
}

// Section 5: the dB labels are right-aligned 12 px left of the first strip's box, on the tick rows; wide rows leave
// out -12, which would sit in the wide level number's row. The reference's test_db_labels_follow_the_first_strip.
TEST(HdmiMixPageText, TheDbLabelsFollowTheFirstStrip) {
	struct Case {
		int tracks, right;
		std::vector<int> rows;
	};
	Case const all[] = {{1, 764, {612, 768}},      {2, 540, {612, 768}},      {3, 316, {612, 768}},
	                    {4, 92, {612, 768}},       {6, 316, {456, 612, 768}}, {8, 92, {456, 612, 768}}};
	for (Case const& c : all) {
		Picture const p(cases::straight("normal", c.tracks, 0));
		std::vector<int> rows;
		for (page::Drawn const& d : p.texts) {
			if (!d.inStrip && d.y >= 176 && (d.text == "-12" || d.text == "-24" || d.text == "-36")) { // not OUT's
				CHECK_EQUAL_TEXT(c.right, d.x + surface::font::width(d.text.size(), d.scale), d.text.c_str());
				rows.push_back(d.y);
			}
		}
		std::sort(rows.begin(), rows.end());
		CHECK_TEXT(c.rows == rows, std::to_string(c.tracks).c_str());
	}
}

// Section 5: CLIP OFF beside a meter is two lines, CLIP at the MUTE box's top (y 176 + 320) and OFF 36 px under it.
TEST(HdmiMixPageText, ClipOffReadsBesideAMeter) {
	Picture const p(cases::straight("clips-off-session"));
	bool clip = false, off = false;
	for (page::Drawn const& d : p.texts) {
		clip = clip || (d.text == "CLIP" && d.y == 176 + 320);
		off = off || (d.text == "OFF" && d.y == 176 + 356);
	}
	CHECK(clip);
	CHECK(off);
}

TEST_GROUP(HdmiMixPageRedraws){};

// Section 12 (ADR 0007): a page drawn again unchanged draws nothing and sends nothing.
TEST(HdmiMixPageRedraws, AnUnchangedPageDrawsNothing) {
	for (std::string const& name : cases::names()) {
		cases::Case const c = cases::straight(name);
		std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
		page::Painter painter;
		CHECK(!painter.draw(c.view, c.push, px).empty());
		std::vector<uint32_t> const before = px;
		CHECK_TEXT(painter.draw(c.view, c.push, px).empty(), name.c_str());
		CHECK(before == px);
	}
}

// Section 12: a meter that moves touches only its own rectangle, and only the rows between its old and new heights
// and the peak line's old and new rows; a peak number only its own place.
TEST(HdmiMixPageRedraws, AMeterChangeTouchesOnlyItsRows) {
	cases::Case c = cases::straight("normal");
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	painter.draw(c.view, c.push, px);
	c.view.strips[1].level = -20; // was -11: 117 rows lower
	std::vector<hdmi::Rect> rects = painter.draw(c.view, c.push, px);
	hdmi::Rect const meter{104 + 224 + 4 + 140, 176 + 60, 68, 702};
	CHECK_EQUAL(1, rects.size());
	CHECK((hdmi::Rect{meter.x, 938 - page::meterHeight(-11, 702), 68, 117} == rects[0]));
	c.view.strips[1].peak = -10;
	c.view.strips[1].peakText = "-10";
	rects = painter.draw(c.view, c.push, px);
	CHECK_EQUAL(3, rects.size()); // the line's old rows, its new ones, and the number
	for (size_t i = 0; i < 2; i++) {
		CHECK(rects[i].x == meter.x && rects[i].width == 68 && rects[i].height == 3);
	}
	CHECK((hdmi::Rect{104 + 224 + 4, 176 + 92, 132, 57} == rects[2]));
}

// Section 12: a volume turned moves its fader mark alone: two rectangles of 10 x 19, 380 of the screen's 2 million
// pixels, however many strips there are; a turn that doesn't move the mark's row, and a page drawn again, nothing.
TEST(HdmiMixPageRedraws, AVolumeTurnTouchesOnlyItsFaderMark) {
	cases::Case c = cases::straight("normal");
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	painter.draw(c.view, c.push, px);
	int const x = 104 + 224 + 4 + 140 + 68 + 2;
	auto const place = [&](int volume) {
		return hdmi::Rect{x, 938 - page::faderHeight(volume, 702) - 9, 10, 19};
	};
	c.view.strips[1].volume = 64; // was 96
	std::vector<hdmi::Rect> rects = painter.draw(c.view, c.push, px);
	CHECK_EQUAL(2, rects.size());
	CHECK(rects[0] == place(96));
	CHECK(rects[1] == place(64));
	CHECK(Picture(c).px == px);
	c.view.strips[1].volume = 5; // both under the scale's bottom
	painter.draw(c.view, c.push, px);
	c.view.strips[1].volume = 0;
	CHECK(painter.draw(c.view, c.push, px).empty());
	c.view.strips[1].volume.reset(); // its clip gone: no volume
	CHECK_EQUAL(1, painter.draw(c.view, c.push, px).size());
	CHECK(Picture(c).px == px);
	// All of 64 strips' volumes at once (another song): what one frame costs at the most
	c = cases::straight("normal", 64, 63, 64);
	page::Painter many;
	many.draw(c.view, c.push, px);
	for (page::Strip& s : c.view.strips) {
		if (s.volume) {
			s.volume = *s.volume < 64 ? 128 : 20;
		}
	}
	int pixels = 0;
	for (hdmi::Rect const& r : many.draw(c.view, c.push, px)) {
		pixels += r.width * r.height;
	}
	CHECK(pixels > 0 && pixels <= 64 * 2 * 6 * 11); // 0.4 % of the screen
	CHECK(Picture(c).px == px);
}

// Section 12: drawn change by change, the picture is what a fresh draw makes of the last page: the banner and panel
// coming and going, a layout change, the engine going and coming back.
TEST(HdmiMixPageRedraws, DrawingChangeByChangeEndsAsAFreshDraw) {
	char const* const sequence[] = {"normal",         "popup",          "normal",           "menu",
	                                "popup",          "tracks-16",      "engine-starting",  "tracks-48",
	                                "clipping",       "no-song",        "menu",             "solo-mute-arranger",
	                                "engine-not-running", "recording-long-names", "stopped", "few-tracks",
	                                "no-song",        "no-song-menu",   "no-song",          "no-song-menu",
	                                "menu",           "no-song-menu",   "engine-starting",  "no-song-menu",
	                                "popup",          "no-song-menu",   "normal",           "one-track",
	                                "two-tracks",     "few-tracks",     "four-tracks",      "normal",
	                                "two-tracks",     "menu",           "one-track"};
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	for (char const* name : sequence) {
		cases::Case const c = cases::straight(name);
		painter.draw(c.view, c.push, px);
		Picture const fresh(c);
		CHECK_TEXT(fresh.px == px, name);
	}
}

// Section 12: with one row (1 to 8 places) the row is centered, so a change of the places moves every strip: the
// whole mix area is drawn again and sent, as one rectangle.
TEST(HdmiMixPageRedraws, PlacesChangingInOneRowRedrawTheWholeMix) {
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	cases::Case const two = cases::straight("normal", 2, 0), three = cases::straight("normal", 3, 0);
	cases::Case const six = cases::straight("normal", 6, 0), seven = cases::straight("normal", 7, 0);
	painter.draw(two.view, two.push, px);
	for (cases::Case const* c : {&three, &two, &six, &seven}) {
		std::vector<hdmi::Rect> const rects = painter.draw(c->view, c->push, px);
		CHECK(std::find(rects.begin(), rects.end(), hdmi::Rect{0, 162, 1920, 1080 - 162}) != rects.end());
		CHECK(Picture(*c).px == px);
	}
}

// Section 5: a position or a tempo too wide for its place at its scale is drawn at the largest scale that fits, on the
// same bottom line, so nothing runs past its place and nothing is left behind when it narrows again.
TEST(HdmiMixPageRedraws, ALongPositionOrTempoShrinksToItsPlace) {
	cases::Case c = cases::straight("normal");
	c.view.position = "12345.1"; // at scale 11, 451 px: past the 356 px place, into BPM's
	c.view.bpm = "120000";       // at scale 8, 280 px: past the 240 px place
	std::vector<page::Drawn> texts;
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	painter.log(&texts);
	painter.draw(c.view, c.push, px);
	auto find = [&](std::string const& text) {
		for (page::Drawn const& d : texts) {
			if (d.text == text) {
				return d;
			}
		}
		FAIL(text.c_str());
		return page::Drawn{};
	};
	page::Drawn const position = find("12345.1"), bpm = find("120000");
	CHECK_EQUAL(8, position.scale);
	CHECK_EQUAL(700, position.x);
	CHECK_EQUAL(71, position.y);
	CHECK_EQUAL(6, bpm.scale);
	CHECK_EQUAL(1104, bpm.x);
	CHECK_EQUAL(50 + 56 - 7 * 6, bpm.y);
	CHECK(surface::font::width(6, 6) <= 240);

	c.view.position = "1070.1"; // the first bar too wide at 11: drawn at 10, then back to 12.3 at 11
	painter.draw(c.view, c.push, px);
	c.view.position = "12.3";
	c.view.bpm = "100.0";
	painter.draw(c.view, c.push, px);
	CHECK(Picture(c).px == px);
}

// Section 5: the position's place is x 700-1055, ending 48 px short of the BPM at x 1104, so the two never read as
// one number: bar 1000 on shrinks, on the same bottom line (y 127), whatever the tempo. The reference's
// test_position_keeps_its_gap_to_the_bpm and test_words_in_the_position_keep_scale_11.
TEST(HdmiMixPageText, ThePositionKeepsItsGapToTheBpm) {
	struct Case {
		int bar, scale;
	};
	for (Case const c : {Case{1, 11}, Case{999, 11}, Case{1070, 10}, Case{9999, 10}, Case{10000, 8}, Case{99999, 8},
	                     Case{100000, 7}}) {
		for (char const* bpm : {"100.0", "999.9"}) {
			cases::Case k = cases::straight("normal");
			std::string const position = std::to_string(c.bar) + ".1";
			k.view.position = position;
			k.view.bpm = bpm;
			Picture const p(k);
			int found = 0, bpmX = -1;
			for (page::Drawn const& d : p.texts) {
				if (d.text == position) {
					found++;
					CHECK_EQUAL_TEXT(700, d.x, position.c_str());
					CHECK_EQUAL_TEXT(c.scale, d.scale, position.c_str());
					CHECK_EQUAL_TEXT(127, d.y + 7 * d.scale, position.c_str());
					CHECK_TEXT(1104 - (d.x + surface::font::width(position.size(), d.scale)) >= 48, position.c_str());
				}
				if (d.text == bpm) {
					bpmX = d.x;
				}
			}
			CHECK_EQUAL_TEXT(1, found, position.c_str());
			CHECK_EQUAL(1104, bpmX);
		}
	}
	for (auto const& [word, play] : {std::pair{"COUNT", mix::Play::playing}, std::pair{"STOP", mix::Play::stopped}}) {
		cases::Case k = cases::straight("normal");
		k.view.position = word;
		k.view.play = play;
		Picture const p(k);
		bool seen = false;
		for (page::Drawn const& d : p.texts) {
			seen = seen || (d.text == word && d.x == 700 && d.y == 50 && d.scale == 11);
		}
		CHECK_TEXT(seen, word);
	}
}

// Section 8: with no song, the banner and the panel still come and go over NO SONG, which stays whole.
TEST(HdmiMixPageRedraws, OverlaysComeAndGoOverNoSong) {
	cases::Case const quiet = cases::straight("no-song");
	cases::Case banner = quiet;
	banner.view.banner = page::Banner{"FILTER FREQ: 32", 10};
	cases::Case const panel = cases::straight("no-song-menu");
	cases::Case const sequence[] = {quiet, banner, quiet, panel, banner, panel, quiet};
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	int step = 0;
	for (cases::Case const& c : sequence) {
		std::vector<uint32_t> const before = px;
		std::vector<hdmi::Rect> const rects = painter.draw(c.view, c.push, px);
		Picture const fresh(c);
		CHECK_TEXT(fresh.px == px, std::to_string(step).c_str());
		for (size_t i = 0; i < px.size(); i++) {
			if (px[i] == before[i]) {
				continue;
			}
			int const x = int(i % page::kWidth), y = int(i / page::kWidth);
			bool const covered = std::any_of(rects.begin(), rects.end(), [&](hdmi::Rect const& r) {
				return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
			});
			CHECK_TEXT(covered, std::to_string(step).c_str());
			if (!covered) {
				break;
			}
		}
		step++;
	}
	Picture const withBanner(banner);
	bool sawBanner = false;
	for (page::Drawn const& d : withBanner.texts) {
		sawBanner = sawBanner || d.text == "FILTER FREQ: 32";
	}
	CHECK(sawBanner);
}

// Section 12: what changed is sent, and only that: after each change the rectangles given cover every pixel that
// differs from the picture before.
TEST(HdmiMixPageRedraws, TheRectanglesGivenCoverEveryPixelChanged) {
	char const* const sequence[] = {"normal",     "popup",     "normal",      "menu",       "normal",
	                                "clipping",   "stopped",   "tracks-16",   "tracks-32",  "one-track",
	                                "two-tracks", "few-tracks", "four-tracks", "few-tracks", "normal"};
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	for (char const* name : sequence) {
		cases::Case const c = cases::straight(name);
		std::vector<uint32_t> const before = px;
		std::vector<hdmi::Rect> const rects = painter.draw(c.view, c.push, px);
		int uncovered = 0;
		for (int y = 0; y < page::kHeight; y++) {
			for (int x = 0; x < page::kWidth; x++) {
				size_t const i = size_t(y) * page::kWidth + x;
				if (before[i] == px[i]) {
					continue;
				}
				bool const sent = std::any_of(rects.begin(), rects.end(), [&](hdmi::Rect const& r) {
					return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
				});
				uncovered += !sent;
			}
		}
		CHECK_EQUAL_TEXT(0, uncovered, name);
	}
}

// The meters a draw lists are that draw's only: the kiosk draws for as long as it runs, so nothing piles up.
TEST(HdmiMixPageRedraws, TheMetersListedAreThoseOfTheLastDraw) {
	cases::Case const c = cases::straight("normal");
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	painter.draw(c.view, c.push, px);
	CHECK_EQUAL(6, painter.meters().size());
	painter.draw(c.view, c.push, px);
	CHECK_EQUAL(0, painter.meters().size());
}

TEST_GROUP(HdmiMixPageWav){};

namespace {
/// The strings a fresh painter draws for a view.
std::vector<page::Drawn> drawnFor(page::View const& view) {
	std::vector<page::Drawn> texts;
	std::vector<uint32_t> px(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	painter.log(&texts);
	painter.draw(view, {}, px);
	return texts;
}
bool hasText(std::vector<page::Drawn> const& texts, page::Drawn const& want) {
	return std::ranges::any_of(texts, [&](page::Drawn const& d) {
		return d.x == want.x && d.y == want.y && d.text == want.text && d.scale == want.scale && d.color == want.color;
	});
}
} // namespace

// docs/ux/master-record.md section 5.1: the take in the shared memory becomes the view's WAV block.
TEST(HdmiMixPageWav, TheTakeFromTheSharedMemory) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.wav = {.state = 2, .gap = 0, .error = 0, .frames = 754ull * 44100};
	std::strcpy(s.dashboard.wav.name, "DELUQ-20261221-213405");
	page::View const& v = model.update(s, true, 5, 0);
	LONGS_EQUAL(2, v.wav.state);
	STRCMP_EQUAL("12:34", v.wav.time.c_str());
	STRCMP_EQUAL("DELUQ-20261221-213405", v.wav.name.c_str());
}

// Section 5: recording, WAV red and the time white at scale 6 (x 24 and 162, y 67), the name under them at scale 4;
// the mode and SELECTED lines give way.
TEST(HdmiMixPageWav, RecordingTakesTheModeLinesPlace) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.wav = {.state = 2, .frames = 754ull * 44100};
	std::strcpy(s.dashboard.wav.name, "DELUQ-20261221-213405");
	auto const texts = drawnFor(model.update(s, true, 5, 0));
	CHECK(hasText(texts, {24, 67, "WAV", 6, mix::color::red, 0, false}));
	CHECK(hasText(texts, {162, 67, "12:34", 6, mix::color::white, 0, false}));
	CHECK(hasText(texts, {24, 122, "DELUQ-20261221-213405", 4, mix::color::text, 0, false}));
	CHECK_FALSE(std::ranges::any_of(texts, [](page::Drawn const& d) { return d.text == "SESSION - 8 TRACKS"; }));
	for (page::Drawn const& d : texts) {
		if (d.y >= 62 && d.y < 160 && d.x < 620) {
			CHECK(d.x + int(d.text.size()) * 6 * d.scale <= 604 + 6 * d.scale); // nothing past x 604
		}
	}
}

TEST(HdmiMixPageWav, AnErrorSaysWhy) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.wav = {.state = 4, .error = 2, .frames = 70ull * 44100};
	std::strcpy(s.dashboard.wav.detail, "WAV SAVED 1:10");
	auto const texts = drawnFor(model.update(s, true, 5, 0));
	CHECK(hasText(texts, {24, 67, "WAV DISK FULL", 6, mix::color::black, 0, false}));
	CHECK(hasText(texts, {24, 122, "WAV SAVED 1:10", 4, mix::color::text, 0, false}));
}

// An export's block goes before the line of a low disk (docs/ux/disk-low.md section 5), which is back once the export's is gone.
TEST(HdmiMixPageWav, AnExportGoesBeforeALowDisk) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.wav = {.low = 1, .left = 552};
	page::View v = model.update(s, true, 5, 0);
	auto const says = [](std::vector<page::Drawn> const& texts, std::string_view text) {
		return std::ranges::any_of(texts, [&](page::Drawn const& d) { return d.text == text; });
	};
	v.exporting = {page::ExportBlock::Kind::working, 31};
	auto const during = drawnFor(v);
	CHECK(says(during, "EXPORT"));
	CHECK_FALSE(says(during, "DISK LOW: 9 MIN OF WAV"));
	v.exporting = {};
	auto const after = drawnFor(v);
	CHECK(says(after, "DISK LOW: 9 MIN OF WAV"));
}

// With no take the shared memory's low disk still reaches the header.
TEST(HdmiMixPageWav, ALowDiskIsSaidWithNoTake) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.wav = {.low = 2, .left = 42};
	auto const texts = drawnFor(model.update(s, true, 5, 0));
	CHECK(hasText(texts, {24, 76, "DISK LOW: 42 S OF WAV", 4, mix::color::black, 0, false}));
	CHECK_FALSE(std::ranges::any_of(texts, [](page::Drawn const& d) { return d.text == "SESSION - 8 TRACKS"; }));
}

TEST(HdmiMixPageWav, AFailedFinishShowsThePart) {
	page::Model model;
	hdmi::MirrorSnapshot s = song(8);
	s.dashboard.wav = {.state = 4, .error = 4};
	std::strcpy(s.dashboard.wav.detail, "NOT SAVED WHOLE");
	auto const texts = drawnFor(model.update(s, true, 5, 0));
	CHECK(hasText(texts, {24, 67, "WAV PART", 6, mix::color::black, 0, false}));
	CHECK(hasText(texts, {24, 122, "NOT SAVED WHOLE", 4, mix::color::text, 0, false}));
}

TEST(HdmiMixPageWav, IdleShowsTheModeLines) {
	page::Model model;
	auto const texts = drawnFor(model.update(song(8), true, 5, 0));
	CHECK(hasText(texts, {24, 76, "SESSION - 8 TRACKS", 4, mix::color::dim, 0, false}));
}

// HAZE frozen while a WAV file records: the file's name gives way, the time stays, whatever that line's color; and under a
// menu it stays, which is lower.
TEST(HdmiMixPageWav, HazeFrozenTakesTheNamesLine) {
	for (auto const& [state, gap, line] : {std::tuple{2, 0, "WAV"}, {2, 1, "WAV"}, {3, 0, "WAV SAVING"}, {4, 0, "WAV FAILED"}}) {
		page::Model model;
		hdmi::MirrorSnapshot s = song(8);
		s.dashboard.wav = {.state = uint8_t(state), .gap = uint8_t(gap), .frames = 754ull * 44100};
		std::strcpy(s.dashboard.wav.name, "DELUQ-20261221-213405");
		std::strcpy(s.dashboard.wav.detail, "NO FILE");
		s.dashboard.status.haze.frozen = true;
		s.dashboard.status.menu = true;
		auto const texts = drawnFor(model.update(s, true, 5, 0));
		CHECK(hasText(texts, {24, 115, "HAZE FROZEN", 5, mix::color::black, 0, false}));
		CHECK(std::ranges::any_of(texts, [&](page::Drawn const& d) { return d.y == 67 && d.text == line; }));
		CHECK_FALSE(std::ranges::any_of(texts, [](page::Drawn const& d) { return d.y == 122; }));
	}
}
