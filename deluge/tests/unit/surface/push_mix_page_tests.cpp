// The Push 2's Mix page (push_mix_page.h) against its design (docs/ux/push-mix-page.md): what the model makes of the
// engine's state over time, and where render() puts it. Expected values are the design's own numbers.
#include "CppUTest/TestHarness.h"
#include "push_mix_page.h"
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

using namespace surface::mix;
namespace es = engine_status;

namespace {
/// A song with this many tracks, all synths, all in the Session grid in the song's order reversed (as the engine lists
/// them), named T1, T2, ... by grid column.
Input song(int tracks) {
	Input in;
	in.engine = true;
	es::Status& s = in.status;
	s.song = true;
	std::strcpy(s.songName, "Night bus");
	s.bpm = 100;
	s.trackCount = tracks;
	s.gridCount = tracks;
	s.currentTrack = -1;
	for (int g = 0; g < tracks && g < es::kMaxTracks; g++) {
		int const t = tracks - 1 - g;
		if (t >= es::kMaxTracks) {
			s.grid[g] = es::kNotListed;
			continue;
		}
		s.grid[g] = uint8_t(t);
		std::snprintf(s.tracks[t].name, sizeof s.tracks[t].name, "T%d", g + 1);
		s.tracks[t].kind = es::Kind::synth;
		s.tracks[t].hue = 64;
	}
	return in;
}
es::Track& trackAt(Input& in, int column) {
	return in.status.tracks[in.status.grid[column]];
}
/// A magnitude this many dB from the meters' 0 dB.
int32_t mixAt(double db) {
	return int32_t(readout::kMixFullScale * std::pow(10, db / 20));
}

struct Picture {
	std::vector<uint16_t> pixels = std::vector<uint16_t>(kPixels);
	std::array<uint8_t, 768> oled{};
	explicit Picture(Page const& page) { render(page, oled, Pixels(pixels.data(), kPixels)); }
	uint16_t at(int x, int y) const { return pixels[size_t(y) * 960 + x]; }
	/// Whether anything but black is in this band of rows.
	bool anyIn(int top, int bottom) const {
		for (int y = top; y < bottom; y++) {
			for (int x = 0; x < 960; x++) {
				if (at(x, y) != color::black) {
					return true;
				}
			}
		}
		return false;
	}
};

Column metered(uint16_t c = trackColor(64)) {
	Column col;
	col.shown = true;
	col.heading = "1 SYNTH";
	col.name = "BASS";
	col.color = c;
	col.metered = true;
	return col;
}
} // namespace

TEST_GROUP(MixPageLook){};

// Design, section 4: the track colors' worked examples, and their dimmed form.
TEST(MixPageLook, TrackColorsAreTheHueLightenedToSevenToOne) {
	CHECK_EQUAL(0xFB0C, trackColor(0));
	CHECK_EQUAL(0xFFE0, trackColor(32));
	CHECK_EQUAL(0x47E0, trackColor(45));
	CHECK_EQUAL(0x07E0, trackColor(64));
	CHECK_EQUAL(0xAC1F, trackColor(150));
	CHECK_EQUAL(trackColor(10), trackColor(202));
	CHECK_EQUAL(0x9800, dimmed(0xF800)); // 255 * 3/5 = 153, 0x98 in red's top 5 bits
}

// Design, section 5: 1.5 pixels a dB from -48, so 0 dB is 72 pixels up.
TEST(MixPageLook, MetersAreEvenInDecibels) {
	CHECK_EQUAL(72, meterHeight(0));
	CHECK_EQUAL(63, meterHeight(-6));
	CHECK_EQUAL(54, meterHeight(-12));
	CHECK_EQUAL(36, meterHeight(-24));
	CHECK_EQUAL(18, meterHeight(-36));
	CHECK_EQUAL(0, meterHeight(-60));
	CHECK_EQUAL(81, meterHeight(20));
}

// Design, section 1: the status line in y 0-19, numbers and types in 20-43, meters and boxes in 44-139, names in
// 140-159.
TEST(MixPageLook, EachPartKeepsToItsBand) {
	Page status;
	status.play = Play::playing;
	status.position = "12.3";
	status.bpm = "100.0";
	status.load = {"95%", Alert::alarm};
	status.bank = "9-16/24";
	CHECK_TRUE(Picture(status).anyIn(0, 20));
	CHECK_FALSE(Picture(status).anyIn(20, 160));

	Page heading;
	heading.columns[2] = metered();
	heading.columns[2].name.clear();
	heading.columns[2].color = color::black;
	heading.columns[2].metered = false;
	Picture const h(heading);
	CHECK_TRUE(h.anyIn(25, 39));
	CHECK_FALSE(h.anyIn(20, 25)); // above it, only the status line's labels (always drawn)
	CHECK_FALSE(h.anyIn(39, 86));

	Page names;
	names.columns[0] = metered();
	names.columns[0].heading.clear();
	names.columns[0].metered = false;
	Picture const n(names);
	CHECK_EQUAL(trackColor(64), n.at(4, 44)); // the color bar, 4 high
	CHECK_EQUAL(trackColor(64), n.at(115, 47));
	CHECK_EQUAL(color::black, n.at(4, 48));
	CHECK_EQUAL(trackColor(64), n.at(2, 140)); // the name key's outline
	CHECK_EQUAL(trackColor(64), n.at(117, 159));
	CHECK_EQUAL(color::black, n.at(1, 140));
}

// Design, section 5: green to -6 dB, amber to 0, red over it, whatever the level; the ticks cut through.
TEST(MixPageLook, AMetersColorsGoByHeight) {
	Page page;
	page.columns[1] = metered();
	page.columns[1].level = 81;
	Picture const full(page);
	int const x = 120 + 80;
	CHECK_EQUAL(color::green, full.at(x, 134));
	CHECK_EQUAL(color::green, full.at(x, 135 - 62));
	CHECK_EQUAL(color::amber, full.at(x, 135 - 64));
	CHECK_EQUAL(color::red, full.at(x, 135 - 73));
	CHECK_EQUAL(color::black, full.at(x, 63)); // the 0 dB tick, cut through the level
	CHECK_EQUAL(color::dim, full.at(120 + 70, 63));
	page.columns[1].level = 10;
	Picture const low(page);
	CHECK_EQUAL(color::trough, low.at(x, 135 - 11));
	CHECK_EQUAL(color::green, low.at(x, 135 - 10));
}

// Design, section 2: SOLO on a blue box, MUTE on an amber one, only when on; a dimmed track's outline is its dimmed
// color.
TEST(MixPageLook, MuteAndSoloAreWordsOnBoxes) {
	Page page;
	page.columns[0] = metered();
	page.columns[0].soloed = true;
	page.columns[1] = metered();
	page.columns[1].muted = true;
	page.columns[1].dimmed = true;
	Picture const p(page);
	CHECK_EQUAL(color::blue, p.at(6, 94));
	CHECK_EQUAL(color::black, p.at(6, 117));
	CHECK_EQUAL(color::amber, p.at(126, 117));
	CHECK_EQUAL(color::black, p.at(126, 94));
	CHECK_EQUAL(dimmed(trackColor(64)), p.at(122, 140));
	CHECK_EQUAL(dimmed(trackColor(64)), p.at(124, 44));
}

// Design, section 2: the selected track's key is filled with its color; selected but dimmed, a 2-pixel outline.
TEST(MixPageLook, TheSelectedTracksKeyIsFilled) {
	Page page;
	page.columns[0] = metered();
	page.columns[0].selected = true;
	page.columns[1] = metered();
	page.columns[1].selected = true;
	page.columns[1].dimmed = true;
	Picture const p(page);
	CHECK_EQUAL(trackColor(64), p.at(10, 150));
	CHECK_EQUAL(trackColor(64), p.at(123, 141)); // full color, 2 pixels
	CHECK_EQUAL(color::black, p.at(130, 150));
}

// Design, section 12: a track's volume under its encoder, the Deluge's 0 to 50 with its right edge at X+75 (as the
// reference draws it), WHITE; DIM for a dimmed track. No bar: X+80 to X+119, y 20 to 43, stays black, whatever the
// volume. The track number is always DIM, selected or not.
TEST(MixPageLook, AVolumeIsANumberUnderItsEncoderWithNoBar) {
	Page page;
	page.columns[0] = metered();
	page.columns[0].heading = "1";
	page.columns[0].volume = 64;
	page.columns[0].selected = true;
	page.columns[1] = metered();
	page.columns[1].heading = "2";
	page.columns[1].volume = 0;
	page.columns[1].dimmed = true;
	page.columns[2] = metered();
	page.columns[2].heading = "3";
	page.columns[2].volume = 128;
	page.columns[2].dimmed = true;
	Picture const p(page);
	for (int column = 0; column < 3; column++) { // 64, 0 and 128: where the bar was is black
		for (int y = 20; y < 44; y++) {
			for (int x = 80; x < 120; x++) {
				CHECK_EQUAL(color::black, p.at(column * 120 + x, y));
			}
		}
	}
	// The number in DIM for a dimmed track: "50" at 128 ends at X+74
	bool dimNumber = false;
	for (int y = 25; y < 39; y++) {
		dimNumber = dimNumber || p.at(240 + 74, y) == color::dim;
	}
	CHECK_TRUE(dimNumber);
	// "25" right-aligned at X+75, 2x: its last column of pixels is X+74, its first X+53
	bool lastColumn = false, beforeFirst = false, white = false, number = false;
	for (int y = 25; y < 39; y++) {
		lastColumn = lastColumn || p.at(74, y) != color::black;
		beforeFirst = beforeFirst || p.at(52, y) != color::black;
		white = white || p.at(74, y) == color::white;
		for (int x = 10; x < 21; x++) {
			number = number || p.at(x, y) == color::dim;
		}
	}
	CHECK_TRUE(lastColumn);
	CHECK_FALSE(beforeFirst);
	CHECK_TRUE(white);
	CHECK_TRUE(number); // the track number, DIM though selected
}

// Design, section 13: the fader mark, a left-pointing triangle 9 rows by 5 px beside the meter, its tip at X+109 on its
// middle row, flat right edge at X+113; row middle + d spans X+109+|d| to X+113. Position 102 (the Deluge's 40) is
// mark height 72, middle row y 63: the 0 dB tick's row. WHITE.
TEST(MixPageLook, TheFaderMarkPointsAtTheZeroTickAtTheDelugesForty) {
	Page page;
	page.columns[0] = metered();
	page.columns[0].heading = "1";
	page.columns[0].volume = 102;
	Picture const p(page);
	// Rows 59 to 67, from the design's "Rows, listed": first lit x and last lit x
	struct Row {
		int y, first;
	};
	for (Row const r : {Row{59, 113}, Row{60, 112}, Row{61, 111}, Row{62, 110}, Row{63, 109}, Row{64, 110},
	                    Row{65, 111}, Row{66, 112}, Row{67, 113}}) {
		for (int x = 108; x <= 115; x++) {
			uint16_t const expected = x >= r.first && x <= 113 ? color::white : color::black;
			CHECK_EQUAL_TEXT(expected, p.at(x, r.y), ("x " + std::to_string(x) + ", y " + std::to_string(r.y)).c_str());
		}
	}
	for (int x = 108; x <= 115; x++) {
		CHECK_EQUAL(color::black, p.at(x, 58));
		CHECK_EQUAL(color::black, p.at(x, 68));
	}
}

// Design, section 13, worked examples: a position's mark middle row (y = 135 - mark height), the tip at X+109 on that
// row only. Positions 0 to 6 are under -48 dB, height 0: the mark sits beside the meter's bottom row, at y 134.
TEST(MixPageLook, TheFaderMarksRowFollowsTheWorkedExamples) {
	struct Example {
		int position, middle;
	};
	for (Example const e : {Example{0, 134}, Example{1, 134}, Example{6, 134}, Example{7, 133}, Example{16, 111},
	                        Example{32, 93}, Example{48, 83}, Example{64, 75}, Example{96, 65}, Example{100, 64},
	                        Example{101, 63}, Example{102, 63}, Example{104, 62}, Example{115, 60}, Example{126, 57},
	                        Example{127, 57}, Example{128, 57}}) {
		Page page;
		page.columns[2] = metered();
		page.columns[2].heading = "3";
		page.columns[2].volume = e.position;
		Picture const p(page);
		std::string const where = "position " + std::to_string(e.position);
		CHECK_EQUAL_TEXT(color::white, p.at(240 + 109, e.middle), where.c_str());
		CHECK_EQUAL_TEXT(color::black, p.at(240 + 109, e.middle - 1), where.c_str());
		CHECK_EQUAL_TEXT(color::black, p.at(240 + 109, e.middle + 1), where.c_str());
		CHECK_EQUAL_TEXT(color::white, p.at(240 + 113, e.middle - 4), where.c_str()); // the top row
		CHECK_EQUAL_TEXT(color::white, p.at(240 + 113, e.middle + 4), where.c_str()); // the bottom row
		CHECK_EQUAL_TEXT(color::black, p.at(240 + 113, e.middle - 5), where.c_str());
		if (e.middle + 5 < 140) { // y 140 on is the name key
			CHECK_EQUAL_TEXT(color::black, p.at(240 + 113, e.middle + 5), where.c_str());
		}
	}
}

// Design, section 13: at height 0 the mark's rows are y 130 to 138, so y 139 stays black between it and a selected
// track's filled name key, which starts at y 140.
TEST(MixPageLook, ASilentFaderMarkLeavesABlackRowAboveASelectedNameKey) {
	Page page;
	page.columns[2] = metered();
	page.columns[2].heading = "3";
	page.columns[2].volume = 0;
	page.columns[2].selected = true;
	Picture const p(page);
	CHECK_EQUAL(color::white, p.at(240 + 109, 134));
	CHECK_EQUAL(color::white, p.at(240 + 113, 130));
	CHECK_EQUAL(color::white, p.at(240 + 113, 138));
	CHECK_EQUAL(color::black, p.at(240 + 113, 129));
	for (int x = 108; x < 120; x++) {
		CHECK_EQUAL(color::black, p.at(240 + x, 139));
	}
	CHECK_EQUAL(trackColor(64), p.at(240 + 113, 140)); // the filled key
}

// Design, section 13, the whole map as its step table gives it ("from this position on, this height"), copied from the
// design: every position 0 to 128 has the height of the last step at or under it. Run on PC and armhf alike, this
// pins the claim that no position comes near a rounding edge.
TEST(MixPageLook, FaderMarkHeightsFollowTheStepTable) {
	struct Step {
		int from, height;
	};
	constexpr Step kSteps[] = {
	    {0, 0},   {7, 2},   {8, 6},   {9, 9},   {10, 11}, {11, 14}, {12, 16}, {13, 18}, {14, 20}, {15, 22},
	    {16, 24}, {17, 25}, {18, 27}, {19, 28}, {20, 30}, {21, 31}, {22, 32}, {23, 33}, {24, 34}, {25, 35},
	    {26, 36}, {27, 37}, {28, 38}, {29, 39}, {30, 40}, {31, 41}, {32, 42}, {33, 43}, {35, 44}, {36, 45},
	    {37, 46}, {39, 47}, {40, 48}, {42, 49}, {44, 50}, {45, 51}, {47, 52}, {49, 53}, {51, 54}, {53, 55},
	    {55, 56}, {57, 57}, {59, 58}, {61, 59}, {64, 60}, {66, 61}, {69, 62}, {71, 63}, {74, 64}, {77, 65},
	    {80, 66}, {83, 67}, {86, 68}, {90, 69}, {93, 70}, {97, 71}, {101, 72}, {104, 73}, {109, 74}, {113, 75},
	    {117, 76}, {122, 77}, {126, 78}};
	size_t step = 0;
	for (int position = 0; position <= 128; position++) {
		while (step + 1 < std::size(kSteps) && kSteps[step + 1].from <= position) {
			step++;
		}
		CHECK_EQUAL_TEXT(kSteps[step].height, faderMarkHeight(position),
		                 ("position " + std::to_string(position)).c_str());
	}
}

// Design, section 13: DIM when the track is dimmed (muted, clip off, silenced by another's solo), as its number.
TEST(MixPageLook, ADimmedTracksFaderMarkIsDim) {
	Page page;
	page.columns[1] = metered();
	page.columns[1].heading = "2";
	page.columns[1].volume = 64; // middle row y 75
	page.columns[1].dimmed = true;
	Picture const p(page);
	CHECK_EQUAL(color::dim, p.at(120 + 109, 75));
	CHECK_EQUAL(color::dim, p.at(120 + 113, 71));
	CHECK_EQUAL(color::dim, p.at(120 + 113, 79));
}

// Design, section 13: MIDI and CV have no volume, so no mark: X+108 to X+119 stays black down the whole meter.
TEST(MixPageLook, NoVolumeNoFaderMark) {
	Page page;
	page.columns[0] = metered();
	page.columns[0].heading = "6 MIDI";
	page.columns[0].metered = false;
	page.columns[1] = metered();
	page.columns[1].heading = "8 CV";
	page.columns[1].metered = false;
	Picture const p(page);
	for (int column = 0; column < 2; column++) {
		for (int y = 48; y < 140; y++) {
			for (int x = 108; x < 120; x++) {
				CHECK_EQUAL(color::black, p.at(column * 120 + x, y));
			}
		}
	}
}

// MIDI and CV have no volume: the header keeps "6 MIDI" and draws nothing after it, through X+115 at the number's rows.
TEST(MixPageLook, NoVolumeDrawsNothingAfterTheType) {
	Page page;
	page.columns[0] = metered();
	page.columns[0].heading = "6 MIDI";
	page.columns[0].metered = false;
	Picture const p(page);
	for (int y = 28; y < 36; y++) {
		for (int x = 80; x < 116; x++) {
			CHECK_EQUAL(color::black, p.at(x, y));
		}
	}
}

// Design, section 6: quiet DIM text, a warning on amber, an alarm on red, an old underrun in amber text alone; each
// box in its fixed place.
TEST(MixPageLook, ReadoutsLightOnlyWhenSomethingIsWrong) {
	Page page;
	page.load = {"75%", Alert::warning};
	page.underruns = {"2", Alert::past};
	page.output = {"CLIP", Alert::alarm};
	Picture const p(page);
	CHECK_EQUAL(color::amber, p.at(346, 0));
	CHECK_EQUAL(color::amber, p.at(430, 19));
	CHECK_EQUAL(color::black, p.at(434, 0));
	CHECK_EQUAL(color::red, p.at(512, 0));
	CHECK_EQUAL(color::red, p.at(592, 19));
	bool amberText = false;
	for (int x = 437; x < 509; x++) {
		for (int y = 2; y < 18; y++) {
			amberText |= p.at(x, y) == color::amber;
		}
	}
	CHECK_TRUE(amberText);
	Page quiet;
	quiet.load = {"5%", Alert::quiet};
	Picture const q(quiet);
	CHECK_EQUAL(color::black, q.at(346, 0));
	CHECK_EQUAL(color::dim, q.at(349 + 1, 2)); // the A of AUDIO
}

// Design, section 9: a popup is a framed banner over y 44-71; the OLED dock wins over it, and covers the middle.
TEST(MixPageLook, APopupIsABannerAndTheDockWinsOverIt) {
	Page page;
	page.columns[0] = metered();
	page.popup = "FILTER FREQ: 32";
	Picture const banner(page);
	CHECK_EQUAL(color::white, banner.at(0, 44));
	CHECK_EQUAL(color::white, banner.at(959, 71));
	CHECK_EQUAL(color::black, banner.at(4, 46)); // over the color bar
	page.dock = true;
	Picture const dock(page);
	CHECK_EQUAL(color::white, dock.at(351, 44));
	CHECK_EQUAL(color::white, dock.at(608, 139));
	CHECK(dock.at(0, 44) != color::white);
	CHECK_EQUAL(trackColor(64), dock.at(4, 44)); // no banner
}

TEST_GROUP(MixPageModel){};

// Before the engine says anything: STARTING, and -- for the values.
TEST(MixPageModel, BeforeTheEngineItSaysStarting) {
	Model model;
	Page const& page = model.update(Input{}, 0);
	STRCMP_EQUAL("STARTING", page.message.c_str());
	STRCMP_EQUAL("--", page.load.value.c_str());
	STRCMP_EQUAL("--", page.output.value.c_str());
	CHECK_FALSE(page.columns[0].shown);
}

// The window's 8 grid columns, numbered from the grid's first; the bank only when not every track shows.
TEST(MixPageModel, TheColumnsAreThePushsWindowOnTheGrid) {
	Model model;
	Input in = song(24);
	in.window = 8;
	Page const& page = model.update(in, 0);
	STRCMP_EQUAL("9 SYNTH", page.columns[0].heading.c_str());
	STRCMP_EQUAL("T9", page.columns[0].name.c_str());
	STRCMP_EQUAL("T16", page.columns[7].name.c_str());
	STRCMP_EQUAL("9-16/24", page.bank.c_str());

	Input few = song(3);
	Page const& small = model.update(few, 0.1);
	CHECK_TRUE(small.columns[2].shown);
	CHECK_FALSE(small.columns[3].shown);
	STRCMP_EQUAL("", small.bank.c_str());

	Input many = song(108);
	many.status.gridScroll = 96;
	many.window = 3;
	Page const& far = model.update(many, 0.2);
	STRCMP_EQUAL("100/108", far.bank.c_str());
	CHECK_FALSE(far.columns[0].shown); // past the 64 tracks listed
}

// Design, section 4: muted (Arranger), off (Session) and silenced by another's solo are dimmed; a soloed track never
// is, even muted; MUTE only for a mute.
TEST(MixPageModel, SoloWinsOverMuteAndOff) {
	Model model;
	Input in = song(4);
	trackAt(in, 0).muted = true;
	trackAt(in, 1).off = true;
	Page page = model.update(in, 0);
	CHECK_TRUE(page.columns[0].dimmed);
	CHECK_TRUE(page.columns[0].muted);
	CHECK_TRUE(page.columns[1].dimmed);
	CHECK_FALSE(page.columns[1].muted);
	CHECK_FALSE(page.columns[2].dimmed);
	in.status.anySolo = true;
	trackAt(in, 0).soloed = true;
	page = model.update(in, 0.1);
	CHECK_FALSE(page.columns[0].dimmed);
	CHECK_TRUE(page.columns[0].muted);
	CHECK_TRUE(page.columns[0].soloed);
	CHECK_TRUE(page.columns[2].dimmed);
}

// The current clip's track is selected; MIDI and CV have no meter.
TEST(MixPageModel, SelectionAndMeters) {
	Model model;
	Input in = song(3);
	in.status.currentTrack = in.status.grid[1];
	trackAt(in, 2).kind = es::Kind::midi;
	Page const& page = model.update(in, 0);
	CHECK_FALSE(page.columns[0].selected);
	CHECK_TRUE(page.columns[1].selected);
	CHECK_TRUE(page.columns[0].metered);
	CHECK_FALSE(page.columns[2].metered);
	STRCMP_EQUAL("3 MIDI", page.columns[2].heading.c_str());
}

// Design, section 12: each track's volume from the engine, its knob position 0 to 128; then the heading is its number
// alone. MIDI and CV have none, and keep their type in the heading.
TEST(MixPageModel, EachTracksVolumeComesFromTheEngine) {
	Model model;
	Input in = song(3);
	trackAt(in, 0).hasVolume = true;
	trackAt(in, 0).volume = 102;
	trackAt(in, 1).hasVolume = true;
	trackAt(in, 1).volume = 0;
	trackAt(in, 2).kind = es::Kind::midi;
	Page const& page = model.update(in, 0);
	CHECK(page.columns[0].volume == 102);
	STRCMP_EQUAL("1", page.columns[0].heading.c_str());
	CHECK(page.columns[1].volume == 0);
	CHECK_FALSE(page.columns[2].volume.has_value());
	STRCMP_EQUAL("3 MIDI", page.columns[2].heading.c_str());
	trackAt(in, 0).volume = 96; // turned: the next input has it
	CHECK(model.update(in, 0.1).columns[0].volume == 96);
}

// Design, sections 8 and 12: the mark shows the engine's parameter, never a value of the page's own. When the volume
// alone changes (the levels the same), the next update and render move the mark: from 102 (middle row y 63) to 64
// (y 75), and nothing is left at the old place. Whatever changed the parameter (an encoder, the gold knob, automation,
// undo) arrives the same way, as the next input's volume.
TEST(MixPageModel, AVolumeChangeAloneMovesTheFaderMark) {
	Model model;
	Input in = song(1);
	trackAt(in, 0).hasVolume = true;
	trackAt(in, 0).volume = 102;
	in.peaks[in.status.grid[0]] = mixAt(-12);
	Picture const before(model.update(in, 0));
	CHECK_EQUAL(color::white, before.at(109, 63));
	CHECK_EQUAL(color::black, before.at(109, 75));
	trackAt(in, 0).volume = 64;
	Picture const after(model.update(in, 0.1));
	CHECK_EQUAL(color::white, after.at(109, 75));
	for (int y = 59; y <= 67; y++) { // the old 5 x 9 box is all black: the new one starts at y 71
		for (int x = 109; x <= 113; x++) {
			CHECK_EQUAL(color::black, after.at(x, y));
		}
	}
}

// Design, section 6: audio load amber from 70%, back to quiet under 65; red from 90%, back to amber under 85. It
// changes at most four times a second.
TEST(MixPageModel, AudioLoadWarnsWithHysteresis) {
	Model model;
	Input in = song(1);
	double t = 0;
	model.update(in, t);
	auto at = [&](double percent) {
		t += 0.25;
		in.audioSeconds = 0.25 * percent / 100;
		in.seconds = 0.25;
		return model.update(in, t).load;
	};
	CHECK(Alert::quiet == at(69).alert);
	Readout const seventy = at(70);
	CHECK(Alert::warning == seventy.alert);
	STRCMP_EQUAL("70%", seventy.value.c_str());
	CHECK(Alert::warning == at(66).alert);
	CHECK(Alert::quiet == at(64).alert);
	CHECK(Alert::alarm == at(90).alert);
	CHECK(Alert::alarm == at(86).alert);
	CHECK(Alert::warning == at(84).alert);
	// Between readouts nothing changes.
	in.audioSeconds = 0.1;
	in.seconds = 0.1;
	t += 0.1;
	STRCMP_EQUAL("84%", model.update(in, t).load.value.c_str());
}

// Design, section 6: underruns a red box for 10 s after the count rose, then amber text to 60 s, then quiet; the count
// stays. The first count seen is old.
TEST(MixPageModel, AnUnderrunIsAnAlarmThenAMemory) {
	Model model;
	Input in = song(1);
	in.underruns = 5;
	CHECK(Alert::quiet == model.update(in, 0).underruns.alert);
	in.underruns = 6;
	CHECK(Alert::alarm == model.update(in, 1).underruns.alert);
	CHECK(Alert::alarm == model.update(in, 10.9).underruns.alert);
	CHECK(Alert::past == model.update(in, 11.1).underruns.alert);
	CHECK(Alert::past == model.update(in, 60.9).underruns.alert);
	Readout const old = model.update(in, 61.1).underruns;
	CHECK(Alert::quiet == old.alert);
	STRCMP_EQUAL("6", old.value.c_str());
	in.underruns = 1000;
	STRCMP_EQUAL("1K+", model.update(in, 62).underruns.value.c_str());
}

// Design, section 6: CLIP for 3 s after a sample at 0.999 of full scale; otherwise the output's peak in whole dB, held,
// -INF under -60.
TEST(MixPageModel, TheOutputSaysClipForThreeSeconds) {
	Model model;
	Input in = song(1);
	STRCMP_EQUAL("-INF", model.update(in, 0).output.value.c_str());
	in.outputPeak = int32_t(2147483647.0 * std::pow(10, -12.0 / 20));
	STRCMP_EQUAL("-12", model.update(in, 0.3).output.value.c_str());
	in.outputPeak = readout::kClippedPeak;
	Readout const clip = model.update(in, 0.4).output;
	STRCMP_EQUAL("CLIP", clip.value.c_str());
	CHECK(Alert::alarm == clip.alert);
	in.outputPeak = 0;
	STRCMP_EQUAL("CLIP", model.update(in, 3.3).output.value.c_str());
	Readout const after = model.update(in, 3.5).output;
	CHECK(Alert::quiet == after.alert);
}

// Design, section 5: up at once, down 20 dB a second; the peak held 1.5 s then falling; its number falling at most
// twice a second.
TEST(MixPageModel, MetersRiseAtOnceAndFallSlowly) {
	Model model;
	Input in = song(1);
	in.peaks[0] = mixAt(-12);
	Column c = model.update(in, 0).columns[0];
	CHECK_EQUAL(54, c.level);
	CHECK_EQUAL(54, c.hold);
	STRCMP_EQUAL("-12", c.peak.c_str());
	in.peaks[0] = 0;
	c = model.update(in, 0.1).columns[0];
	CHECK_EQUAL(meterHeight(-14), c.level); // 2 dB, 3 px an update
	CHECK_EQUAL(54, c.hold);
	c = model.update(in, 1.5).columns[0];
	CHECK_EQUAL(54, c.hold);
	c = model.update(in, 1.6).columns[0];
	CHECK_EQUAL(meterHeight(-14), c.hold);
	STRCMP_EQUAL("-14", c.peak.c_str());
	c = model.update(in, 1.7).columns[0];
	STRCMP_EQUAL("-14", c.peak.c_str()); // the number waits half a second to fall again
	c = model.update(in, 2.1).columns[0];
	STRCMP_EQUAL("-24", c.peak.c_str());
	c = model.update(in, 5).columns[0];
	STRCMP_EQUAL("", c.peak.c_str()); // nothing under -48
	CHECK_EQUAL(0, c.level);
}

// Design, section 5: over 0 dB, the peak on a red box, with its sign, for 3 s after the last over; a popup covering it
// makes it wait, so it is seen afterward.
TEST(MixPageModel, AnOverShowsThreeSecondsUncovered) {
	Model model;
	Input in = song(1);
	in.peaks[0] = mixAt(0.3);
	Column c = model.update(in, 0).columns[0];
	CHECK_TRUE(c.over);
	STRCMP_EQUAL("+0", c.peak.c_str());
	in.peaks[0] = 0;
	in.popup.kind = popup_text::Kind::popup;
	std::strcpy(in.popup.text.data(), "Saving");
	for (double t = 0.1; t < 5; t += 0.1) {
		model.update(in, t);
	}
	in.popup.kind = popup_text::Kind::none;
	CHECK_TRUE(model.update(in, 5).columns[0].over);
	CHECK_TRUE(model.update(in, 7.8).columns[0].over);
	CHECK_FALSE(model.update(in, 8.1).columns[0].over);
}

// Design, section 9: popup text upper-cased on the banner, at most 52 characters; a popup with no text, or a menu,
// docks the OLED instead.
TEST(MixPageModel, APopupWithoutTextDocksTheOled) {
	Model model;
	Input in = song(2);
	in.popup.kind = popup_text::Kind::notification;
	std::strcpy(in.popup.text.data(), "Filter freq: 32");
	Page page = model.update(in, 0);
	STRCMP_EQUAL("FILTER FREQ: 32", page.popup.c_str());
	CHECK_FALSE(page.dock);
	std::memset(in.popup.text.data(), 'A', 60);
	CHECK_EQUAL(52u, model.update(in, 0.1).popup.size());
	in.popup.text.fill(0);
	page = model.update(in, 0.2);
	CHECK_TRUE(page.dock);
	CHECK_TRUE(page.popup.empty());
	in.popup.kind = popup_text::Kind::none;
	in.status.menu = true;
	CHECK_TRUE(model.update(in, 0.3).dock);
	in.status.menu = false;
	CHECK_FALSE(model.update(in, 0.4).dock);
}

// Design, section 9: a song gone for under 0.5 s still shows (loading doesn't flash); then NO SONG.
TEST(MixPageModel, NoSongOnlyAfterHalfASecond) {
	Model model;
	Input in = song(2);
	model.update(in, 0);
	Input none;
	none.engine = true;
	Page page = model.update(none, 0.1);
	CHECK_TRUE(page.columns[0].shown);
	page = model.update(none, 0.4);
	page = model.update(none, 0.65);
	STRCMP_EQUAL("NO SONG", page.message.c_str());
	CHECK_FALSE(page.columns[0].shown);
	CHECK(Play::none == page.play);
	in.status.songName[0] = '\0';
	page = model.update(in, 0.7);
	STRCMP_EQUAL("", page.message.c_str());
	CHECK_TRUE(page.columns[0].shown);
}

// The transport: playing, recording, counting in, stopped; BPM with a decimal under 999.95.
TEST(MixPageModel, TheTransport) {
	Model model;
	Input in = song(1);
	Page page = model.update(in, 0);
	CHECK(Play::stopped == page.play);
	STRCMP_EQUAL("STOP", page.position.c_str());
	STRCMP_EQUAL("100.0", page.bpm.c_str());
	in.status.playing = true;
	in.status.bar = 12;
	in.status.beat = 3;
	in.status.externalClock = true;
	page = model.update(in, 0.1);
	CHECK(Play::playing == page.play);
	STRCMP_EQUAL("12.3", page.position.c_str());
	CHECK_TRUE(page.external);
	in.status.recording = true;
	in.status.countIn = true;
	in.status.bpm = 999.96f;
	page = model.update(in, 0.2);
	CHECK(Play::recording == page.play);
	STRCMP_EQUAL("COUNT", page.position.c_str());
	STRCMP_EQUAL("1000", page.bpm.c_str());
}


// Design, section 9: the engine up with no song yet (the start-up song still loading) says STARTING, not NO SONG, for
// half a second: a song that comes in time never flashes NO SONG.
TEST(MixPageModel, NoSongAtStartOnlyAfterHalfASecond) {
	Model model;
	Input none;
	none.engine = true;
	STRCMP_EQUAL("STARTING", model.update(none, 0).message.c_str());
	STRCMP_EQUAL("STARTING", model.update(none, 0.4).message.c_str());
	STRCMP_EQUAL("NO SONG", model.update(none, 0.65).message.c_str());
}

TEST_GROUP(MixPagePans){};

// Design, section 14: the keys over the first two encoders, 116 wide and 20 high, the one chosen filled white and the other
// a frame.
TEST(MixPagePans, TheKeySaysWhatTheEncodersTurn) {
	Page page;
	Picture const volumes(page);
	CHECK_EQUAL(color::white, volumes.at(3, 1));
	CHECK_EQUAL(color::dim, volumes.at(122, 0));
	CHECK_EQUAL(color::black, volumes.at(123, 1));
	page.turns = command_path::Param::pan;
	Picture const pans(page);
	CHECK_EQUAL(color::black, pans.at(3, 1));
	CHECK_EQUAL(color::dim, pans.at(2, 0));
	CHECK_EQUAL(color::white, pans.at(123, 1));
}

// docs/ux/push-haze.md section 4: the third key, 100 wide, off the audio load's box (x 346).
TEST(MixPagePans, TheThirdKeyIsTheSendsToHaze) {
	Page page;
	Picture const volumes(page);
	CHECK_EQUAL(color::dim, volumes.at(242, 0));
	CHECK_EQUAL(color::black, volumes.at(243, 1));
	CHECK_EQUAL(color::black, volumes.at(342, 0));
	page.turns = command_path::Param::haze;
	Picture const sends(page);
	CHECK_EQUAL(color::white, sends.at(243, 1));
	CHECK_EQUAL(color::black, sends.at(3, 1));
	CHECK_EQUAL(color::black, sends.at(342, 1));
}

// A send is numbered as a volume is, and only 0 says OFF.
TEST(MixPagePans, ASendThatIsntOffNeverSaysSo) {
	STRCMP_EQUAL("OFF", sendText(0).c_str());
	STRCMP_EQUAL("1", sendText(1).c_str());
	STRCMP_EQUAL("1", sendText(3).c_str());
	STRCMP_EQUAL("25", sendText(64).c_str());
	STRCMP_EQUAL("50", sendText(128).c_str());
}

// docs/ux/push-haze.md section 4: with Record on the page says that the sends aren't recorded, in the bank's place; with a
// step held that none of them turns. Under VOLUME and PAN, which are recorded and are a step's, neither.
TEST(MixPagePans, WhatTheSendsDontDoIsSaid) {
	for (auto const turns : {command_path::Param::volume, command_path::Param::pan, command_path::Param::haze}) {
		bool const sends = turns == command_path::Param::haze;
		Model model;
		Input in = song(24);
		in.turns = turns;
		CHECK(model.update(in, 0).sends == Page::Sends::plain);
		in.status.device.recordOn = true;
		CHECK(model.update(in, 0.1).sends == (sends ? Page::Sends::notRecorded : Page::Sends::plain));
		in.status.haze.stepHeld = true;
		CHECK(model.update(in, 0.2).sends == (sends ? Page::Sends::notPerStep : Page::Sends::plain));
	}
}

// They come from the engine, by the track; a MIDI track has none.
TEST(MixPagePans, TheModelShowsTheSendsWhileTheEncodersTurnThem) {
	Model model;
	Input in = song(3);
	in.status.tracks[in.status.grid[1]].hasVolume = true;
	in.status.haze.trackSends[in.status.grid[1]] = 77;
	CHECK_FALSE(model.update(in, 0).columns[1].send.has_value());
	in.turns = command_path::Param::haze;
	Page const& page = model.update(in, 0.1);
	CHECK_EQUAL(77, page.columns[1].send.value_or(-1));
	CHECK_FALSE(page.columns[1].pan.has_value());
	CHECK_FALSE(page.columns[0].send.has_value());
}

// Tracks 100 and up: beside the widest pan the track's number is small, clear of the pan's letter.
TEST(MixPagePans, AThreeDigitTrackNumberIsClearOfItsPan) {
	Page page;
	page.turns = command_path::Param::pan;
	page.columns[1] = metered();
	page.columns[1].heading = "108";
	page.columns[1].volume = 102;
	page.columns[1].pan = 0; // L25
	Picture const p(page);
	int numberEnds = 0, panStarts = 1000;
	for (int y = 22; y < 42; y++) {
		for (int x = 120 + 10; x < 120 + 78; x++) {
			if (p.at(x, y) == color::dim) {
				numberEnds = std::max(numberEnds, x);
			}
			else if (p.at(x, y) == color::white) {
				panStarts = std::min(panStarts, x);
			}
		}
	}
	CHECK(numberEnds > 0);
	CHECK(panStarts - numberEnds >= 9);
}

// The pan takes the volume's place under its encoder, with a bar from the center (X+96) over a line from X+80 to X+112: 16
// px left at the far left, one at the center. The fader mark stays: it is the volume's.
TEST(MixPagePans, APanIsABarFromTheCenter) {
	Page page;
	page.turns = command_path::Param::pan;
	page.columns[1] = metered();
	page.columns[1].volume = 102;
	page.columns[1].pan = 64;
	auto const barAt = [&page](int pan) {
		page.columns[1].pan = pan;
		Picture const p(page);
		int from = -1, to = -1;
		for (int x = 200; x < 240; x++) {
			if (p.at(x, 29) == color::white) {
				from = from < 0 ? x : from;
				to = x;
			}
		}
		return std::pair(from - 120, to - 120);
	};
	CHECK((barAt(64) == std::pair(96, 96)));
	CHECK((barAt(0) == std::pair(80, 96)));
	CHECK((barAt(128) == std::pair(96, 112)));
	CHECK((barAt(96) == std::pair(96, 104)));
	// Off the center by however little, it shows: 2 px at least
	CHECK((barAt(65) == std::pair(96, 98)));
	CHECK((barAt(63) == std::pair(94, 96)));
	CHECK((barAt(69) == std::pair(96, 98)));
	CHECK((barAt(76) == std::pair(96, 99)));
	Picture const p(page);
	CHECK_EQUAL(color::dim, p.at(120 + 80, 31));
	CHECK_EQUAL(color::white, p.at(120 + 109, 63)); // the mark's tip, 102 at the 0 dB tick
}

// The pans come from the engine only while the encoders turn them; a track without a volume has none.
TEST(MixPagePans, TheModelShowsThePansWhileTheEncodersTurnThem) {
	Model model;
	Input in = song(2);
	trackAt(in, 0).hasVolume = true;
	trackAt(in, 0).volume = 102;
	trackAt(in, 0).pan = 32;
	CHECK(model.update(in, 0).turns == command_path::Param::volume);
	CHECK_FALSE(model.page().columns[0].pan.has_value());
	in.turns = command_path::Param::pan;
	CHECK(model.update(in, 0.1).turns == command_path::Param::pan);
	CHECK(model.page().columns[0].pan == 32);
	CHECK(model.page().columns[0].volume == 102);
	CHECK_FALSE(model.page().columns[1].pan.has_value());
}

// The number is the Deluge's own for a pan, -25 to 25 (View::calculateKnobPosForDisplay()).
TEST(MixPagePans, ThePansNumberIsTheDeluges) {
	CHECK_EQUAL(-25, es::panForDisplay(0));
	CHECK_EQUAL(-13, es::panForDisplay(32)); // -12.5, away from zero
	CHECK_EQUAL(0, es::panForDisplay(64));
	CHECK_EQUAL(0, es::panForDisplay(65));
	CHECK_EQUAL(25, es::panForDisplay(128));
}

// The keys under the display: the grid's tracks from the Deluge's left edge on, in their colors, the current clip's marked.
TEST(MixPagePans, TheTracksKeysAreTheGridsColumns) {
	Input in = song(12);
	in.status.currentTrack = in.status.grid[3];
	trackAt(in, 1).hue = 0;
	auto keys = trackKeys(in.status);
	CHECK((keys[0].color == front_panel::Rgb{0, 255, 0}));
	CHECK_EQUAL(255, keys[1].color.r);
	CHECK_TRUE(keys[3].selected);
	trackAt(in, 4).off = true; // Session's mute: its clip off
	trackAt(in, 5).muted = true;
	trackAt(in, 6).soloed = true;
	keys = trackKeys(in.status);
	CHECK_FALSE(keys[3].muted);
	CHECK_TRUE(keys[4].muted);
	CHECK_TRUE(keys[5].muted);
	CHECK_TRUE(keys[6].soloed);
	CHECK_FALSE(keys[2].selected);
	CHECK_TRUE(keys[11].there);
	CHECK_FALSE(keys[12].there);
	in.status.gridScroll = 2;
	keys = trackKeys(in.status);
	CHECK_TRUE(keys[1].selected);
	CHECK_FALSE(keys[10].there);
	in.status.song = false;
	CHECK_FALSE(trackKeys(in.status)[0].there);
}
