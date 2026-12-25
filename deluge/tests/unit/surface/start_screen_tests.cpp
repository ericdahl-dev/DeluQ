// The start screen (start_screen.h): when it shows, and its picture on the Push 2's display against the design's
// (docs/ux/push-everyday.md, section 8), pixel for pixel. The HDMI screen's are hdmi_mix_page_tests.cpp's.
#include "CppUTest/TestHarness.h"
#include "page_shot.h"
#include "start_screen.h"
#include <iterator>
#include <string>
#include <vector>

namespace start_screen = surface::start_screen;

namespace {
/// The rows (every 8) where the picture isn't the design's.
std::string differing(std::string_view build) {
	uint32_t const bands[] = {
#include "push_start_screen_reference.inc"
	};
	CHECK_EQUAL(20, std::size(bands));
	std::vector<uint16_t> pixels(surface::push_page::kPixels, 0x1234);
	start_screen::render(build, surface::push_page::Pixels(pixels.data(), surface::push_page::kPixels));
	std::vector<uint8_t> const rgb = surface::page_shot::rgbBytes(pixels);
	constexpr size_t kBand = 8 * 960 * 3;
	std::string rows;
	for (size_t b = 0; b < std::size(bands); b++) {
		if (surface::page_shot::crc32(&rgb[b * kBand], kBand) != bands[b]) {
			rows += " " + std::to_string(b * 8);
		}
	}
	return rows;
}
} // namespace

TEST_GROUP(StartScreen){};

TEST(StartScreen, ItIsTheDesignsPicture) {
	STRCMP_EQUAL("", differing("1a2b3c4d").c_str());
}

// A build that isn't known is left out, not made up: the BUILD line, y 62 to 75, is all that differs.
TEST(StartScreen, WithNoBuildKnownThereIsNoBuildLine) {
	STRCMP_EQUAL(" 56 64 72", differing("").c_str());
	STRCMP_EQUAL("", start_screen::buildLine("").c_str());
}

// The terms RXL's source comes with (deluge/hosted/rxl/NOTICE.md): it says that this is modified, and has nobody else's name.
TEST(StartScreen, ItSaysModifiedAndHasNobodyElsesName) {
	std::string const all = std::string(start_screen::kName) + "|" + std::string(start_screen::kModified) + "|"
	                        + std::string(start_screen::kVoices);
	CHECK(all.find("FIRMWARE, MODIFIED") != std::string::npos);
	for (char const* const name : {"ERICA", "LXR"}) {
		CHECK(all.find(name) == std::string::npos);
	}
}

TEST(StartScreen, ItShowsUntilTheSongIsUpAndForThreeSecondsAtLeast) {
	start_screen::Watch watch;
	CHECK_FALSE(watch.step(0, true, false)); // not begun
	watch.begin(10);
	CHECK(watch.step(10, true, false));
	CHECK(watch.step(12.9, false, false));
	CHECK_FALSE(watch.step(13, false, false));
	CHECK_FALSE(watch.step(13.1, true, false)); // over
	watch.begin(20);
	CHECK(watch.step(60, true, false)); // the song still loads
	CHECK_FALSE(watch.step(60.1, false, false));
	watch.begin(70);
	CHECK_FALSE(watch.step(70.1, true, true)); // a press
	CHECK_FALSE(watch.step(70.2, true, false));
}
