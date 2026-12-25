// What is round the OLED's picture on the Push 2's display (push_oled_view.h) against its design
// (docs/ux/push-everyday.md, sections 1 to 3): each of its pictures, pixel for pixel, and what no picture shows.
#include "CppUTest/TestHarness.h"
#include "page_shot.h"
#include "push_device_page_cases.h"
#include "push_oled_view.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

using namespace surface;
using oled_view::Silent;
using oled_view::View;
namespace color = push_page::color;

namespace {
struct Reference {
	char const* name;
	std::string oled; ///< One of kFrames, or empty for a blank one
	bool muted, off;
	char const* unsaved;
	std::array<bool, 8> keys;
	std::string held; ///< "MUTE", "SOLO" or empty
	bool late;        ///< Held for longer than a tap
	MasterPanel master;
	std::array<uint32_t, 20> bands; ///< The CRC-32 of every 8 rows of the picture, as RGB bytes
};
std::vector<Reference> const kReferences = {
#include "push_oled_view_reference.inc"
};
using Oled = std::array<uint8_t, 768>;
struct Frame {
	std::string name;
	Oled oled;
};
std::vector<Frame> const kFrames = {
#include "push_oled_view_frames.inc"
};

Oled oledOf(std::string const& name) {
	for (Frame const& frame : kFrames) {
		if (frame.name == name) {
			return frame.oled;
		}
	}
	CHECK_TEXT(name.empty(), name.c_str());
	return {};
}

struct Drawn {
	std::vector<uint16_t> pixels = std::vector<uint16_t>(push_page::kPixels);
	Drawn(View const& view, Oled const& oled) {
		oled_view::render(view, oled, push_page::Pixels(pixels.data(), push_page::kPixels));
	}
	/// How many pixels that aren't black are in a rectangle.
	int lit(int left, int top, int width, int height) const {
		int n = 0;
		for (int y = top; y < top + height; y++) {
			for (int x = left; x < left + width; x++) {
				n += pixels[size_t(y) * 960 + x] != color::black;
			}
		}
		return n;
	}
};

/// The design's song with its third track selected.
engine_status::Status song() {
	engine_status::Status status = device::cases::song().status;
	status.currentTrack = 2;
	return status;
}
/// The tracks' name keys, as the Mix page's model has them.
std::array<push_page::NameKey, 8> keysOf(engine_status::Status const& status) {
	mix::Input input = device::cases::song();
	input.status = status;
	mix::Model model;
	std::array<push_page::NameKey, 8> keys;
	std::ranges::copy(model.update(input, 0).columns, keys.begin());
	return keys;
}
Oled pixelAt(int x, int y) {
	Oled oled{};
	oled[size_t(y / 8 * 128 + x)] = uint8_t(1 << (y % 8));
	return oled;
}
} // namespace

TEST_GROUP(PushOledView){};

TEST(PushOledView, EachCaseIsTheDesignsPicture) {
	CHECK(kReferences.size() >= 20);
	for (Reference const& reference : kReferences) {
		engine_status::Status status = song();
		status.tracks[2].muted = reference.muted;
		status.tracks[2].off = reference.off;
		View view = oled_view::viewOf(status);
		view.unsaved = reference.unsaved;
		view.keys = reference.keys;
		view.master = reference.master;
		if (!reference.held.empty()) {
			bool const solo = reference.held == "SOLO";
			view.held = oled_view::Held{.solo = solo,
			                            .letGo = oled_view::letGoLine(status, solo, !reference.late),
			                            .tracks = keysOf(status)};
		}
		std::vector<uint8_t> const rgb = page_shot::rgbBytes(Drawn(view, oledOf(reference.oled)).pixels);
		constexpr size_t kBand = 8 * 960 * 3;
		std::string differs = reference.name;
		for (size_t b = 0; b < reference.bands.size(); b++) {
			if (page_shot::crc32(&rgb[b * kBand], kBand) != reference.bands[b]) {
				differs += " rows " + std::to_string(b * 8) + "-" + std::to_string(b * 8 + 7);
			}
		}
		STRCMP_EQUAL(reference.name, differs.c_str());
	}
}

// The strip is there while the OLED's rows 0 to 3 are black, and gives way to the whole picture with any of them lit.
TEST(PushOledView, APixelInTheOledsFirstFourRowsTakesTheKeysNamesPlace) {
	View const view = oled_view::viewOf(song());
	for (int y = 0; y < 48; y++) {
		Drawn const p(view, pixelAt(127, y));
		int const top = y < 4 ? y * 3 : 3 + (y - 4) * 3;
		CHECK_EQUAL(9, p.lit(288 + 127 * 3, top, 3, 3));
		CHECK_EQUAL(9, p.lit(288, 0, 384, 138));
		CHECK_EQUAL(y >= 4, p.lit(0, 140, 960, 20) != 0);
	}
}

TEST(PushOledView, TheTrackIsTheEnginesSelectedOne) {
	engine_status::Status status = song();
	View view = oled_view::viewOf(status);
	CHECK(view.track && view.master.shown);
	STRCMP_EQUAL("3", view.number.c_str());
	STRCMP_EQUAL("T17 SOUNDTRACK", view.name.c_str());
	CHECK_EQUAL(push_page::trackColor(128), view.color);
	CHECK(view.silent == Silent::no);
	status.tracks[2].off = true;
	CHECK(oled_view::viewOf(status).silent == Silent::clipOff);
	status.tracks[2].muted = true;
	CHECK(oled_view::viewOf(status).silent == Silent::muted);
	status = song();
	status.tracks[3].soloed = status.anySolo = true;
	CHECK(oled_view::viewOf(status).silent == Silent::otherSolo);
	status.gridCount = 2; // not in the Session grid
	STRCMP_EQUAL("", oled_view::viewOf(status).number.c_str());
}

TEST(PushOledView, WithNoTrackTheLeftIsBlackAndWithNoSongTheRightToo) {
	engine_status::Status status = song();
	for (int const track : {-1, 8, 200}) {
		status.currentTrack = track;
		Drawn const p(oled_view::viewOf(status), {});
		CHECK_EQUAL(0, p.lit(0, 0, 288, 139));
		CHECK(p.lit(690, 26, 260, 14) != 0);
	}
	View unsaved = oled_view::viewOf(status); // still no track: what a load would lose is the song's
	unsaved.unsaved = "MUTES";
	CHECK(Drawn(unsaved, {}).lit(10, 84, 260, 34) != 0);
	Drawn const none(oled_view::viewOf(engine_status::Status{}), {});
	CHECK_EQUAL(0, none.lit(0, 0, 960, 139));
	CHECK(none.lit(0, 140, 960, 20) != 0); // the keys do what they say with no song too
}

// Nothing of either side reaches the picture's place, whatever the words.
TEST(PushOledView, LongWordsStayOutOfTheOledsPlace) {
	engine_status::Status status = song();
	device::cases::put(status.tracks[2].name, "A NAME THAT GOES ON AND ON FAR PAST THE PANEL 128");
	View view = oled_view::viewOf(status);
	view.master.does = "SECTION 24";
	view.master.stops = true;
	view.master.under = "NO SECTION AFTER 24";
	Drawn const p(view, {});
	CHECK_EQUAL(0, p.lit(272, 0, 414, 139));
	CHECK_EQUAL(0, p.lit(950, 0, 10, 139));
}

TEST(PushOledView, WhatLettingGoOfMuteOrSoloDoes) {
	engine_status::Status status = song();
	auto const line = [&status](bool solo, bool tap) { return oled_view::letGoLine(status, solo, tap); };
	device::cases::put(status.tracks[2].name, "A long name of 303");
	STRCMP_EQUAL("TAP: A LONG NAME O303", line(false, true).c_str()); // 16 characters
	STRCMP_EQUAL("LET GO: NOTHING", line(false, false).c_str());
	status.tracks[2].off = true;
	STRCMP_EQUAL("TAP: START NOW", line(false, true).c_str());
	STRCMP_EQUAL("TAP: A LONG NAME O303", line(true, true).c_str());
	status.tracks[2].soloed = true; // it plays: a mute ends the solo
	STRCMP_EQUAL("TAP: A LONG NAME O303", line(false, true).c_str());
	status.currentTrack = -1;
	STRCMP_EQUAL("LET GO: NOTHING", line(false, true).c_str());
}
