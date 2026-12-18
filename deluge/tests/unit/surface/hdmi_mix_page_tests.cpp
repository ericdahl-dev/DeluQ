// The HDMI screen (hdmi_mix_page.h) against its design (docs/ux/hdmi-mix-page.md): the layout's rules, what the model
// makes of the shared memory over time, where the painter puts it, and which rectangles it says changed. Expected
// values are the design's own numbers and its reference renderer's (docs/ux/hdmi_mix_page.py and its test).
#include "CppUTest/TestHarness.h"
#include "hdmi_mix_page.h"
#include <cstring>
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

// Section 5: the template goes by the places (min(gridCount, 64)): rows of one Push bank of 8 up to 32, then 16 a row.
// The reference renderer's test_plans.
TEST(HdmiMixPageLayout, TheTemplateGoesByTheNumberOfPlaces) {
	struct Case {
		int places, columns, rows;
		Template kind;
	};
	for (Case const c : {Case{1, 8, 1, Template::full}, Case{8, 8, 1, Template::full}, Case{9, 8, 2, Template::half},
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
