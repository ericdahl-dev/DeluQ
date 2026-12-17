// The HDMI mirror's pure parts (hdmi_mirror.h): the Push 2 display frames as pixels, scaled for HDMI, and the status
// line. Source for the frame format: displayFrame() (surface_core.cpp) and the Push 2 doc's Display Interface Protocol:
// 960x160, lines of 2048 bytes (1920 pixel bytes, 128 filler), RGB565 little-endian, XORed with E7 F3 E7 FF repeating.
#include "CppUTest/TestHarness.h"
#include "hdmi_mirror.h"
#include "surface_core.h"
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hdmi = surface::hdmi;

TEST_GROUP(HdmiFramePixels){};

// The OLED's top-left pixel, lit, is a 3x3 white block at (288, 8) of the 960x160 frame (the 128x48 OLED at 3x,
// centered: (960 - 384) / 2 = 288, (160 - 144) / 2 = 8); everything else is black.
TEST(HdmiFramePixels, AnOledPixelIsAWhiteBlockAndTheRestBlack) {
	std::array<uint8_t, 768> image{};
	image[0] = 1;
	auto const pixels = hdmi::framePixels(surface::displayFrame(image));
	CHECK_EQUAL(960 * 160, pixels.size());
	int white = 0;
	for (int y = 0; y < 160; y++) {
		for (int x = 0; x < 960; x++) {
			uint16_t const p = pixels[y * 960 + x];
			bool const inBlock = x >= 288 && x < 291 && y >= 8 && y < 11;
			CHECK_EQUAL(inBlock ? 0xFFFF : 0x0000, p);
			white += p == 0xFFFF;
		}
	}
	CHECK_EQUAL(9, white);
}

// A frame of any other size has no pixels.
TEST(HdmiFramePixels, AFrameOfAnyOtherSizeHasNone) {
	std::vector<uint8_t> const shortFrame(1000, 0);
	CHECK(hdmi::framePixels(shortFrame).empty());
}

TEST_GROUP(HdmiLayout){};

// The UNO Q's monitor, 1920x1080: the frame at 2x fills the width (1920x320); text at 4x (6x8 cells, so 24x32: 80
// characters across); the status band is 32 high, 32 below the frame; the block (320 + 32 + 32 = 384) is centered:
// top (1080 - 384) / 2 = 348.
TEST(HdmiLayout, At1080pTheFrameIsDoubledAndCenteredWithTheStatusLineUnderIt) {
	auto const layout = hdmi::layoutFor(1920, 1080);
	CHECK_EQUAL(2, layout.scale);
	CHECK((hdmi::Rect{0, 348, 1920, 320}) == layout.frame);
	CHECK_EQUAL(4, layout.textScale);
	CHECK((hdmi::Rect{0, 700, 1920, 32}) == layout.status);
	CHECK_EQUAL(0, layout.frameLeft);
	CHECK_EQUAL(0, layout.frameTop);
}

// An 800x600 screen (a monitor that gives no mode list): the frame at 1x is 160 wider than the screen, so its middle 800
// show (80 cropped each side). Text at 1x (800 / 480), the band 8 high, 8 below; the block (160 + 16 = 176) centered:
// top (600 - 176) / 2 = 212.
TEST(HdmiLayout, OnAScreenNarrowerThanTheFrameItsMiddleShows) {
	auto const layout = hdmi::layoutFor(800, 600);
	CHECK_EQUAL(1, layout.scale);
	CHECK((hdmi::Rect{0, 212, 800, 160}) == layout.frame);
	CHECK_EQUAL(80, layout.frameLeft);
	CHECK_EQUAL(0, layout.frameTop);
	CHECK((hdmi::Rect{0, 380, 800, 8}) == layout.status);
}

// A 1920x300 screen: the 2x frame (320 high) and its band don't fit, so the block starts at the top, the frame's middle
// 300 lines show (10 cropped top and bottom) and the band, below the screen, is empty.
TEST(HdmiLayout, OnAScreenShorterThanTheBlockEverythingStaysOnTheScreen) {
	auto const layout = hdmi::layoutFor(1920, 300);
	CHECK_EQUAL(2, layout.scale);
	CHECK((hdmi::Rect{0, 0, 1920, 300}) == layout.frame);
	CHECK_EQUAL(0, layout.frameLeft);
	CHECK_EQUAL(10, layout.frameTop);
	CHECK_EQUAL(0, layout.status.height);
}

TEST_GROUP(HdmiScaleFrame){};

namespace {
std::vector<uint16_t> blackFrame() {
	return std::vector<uint16_t>(960 * 160, 0);
}
} // namespace

// At 2x, frame pixel (1, 0) is the 2x2 block at (2, 0) of a 1920-wide image. 0x001F is full red: spike 01's rgb565()
// packs red into the bottom 5 bits (((b >> 3) << 11) | ((g >> 2) << 5) | (r >> 3)).
TEST(HdmiScaleFrame, APixelBecomesAScaleByScaleBlock) {
	auto frame = blackFrame();
	frame[1] = 0x001F;
	std::vector<uint32_t> out(1920 * 320, 0x12345678);
	hdmi::scaleFrame(frame, 2, out, 1920);
	for (int y = 0; y < 320; y++) {
		for (int x = 0; x < 1920; x++) {
			bool const inBlock = (x == 2 || x == 3) && y < 2;
			CHECK_EQUAL(inBlock ? 0xFF0000u : 0u, out[y * 1920 + x]);
		}
	}
}

// Spike 01's rgb565(): green in the middle 6 bits, blue in the top 5. Each channel's top bits repeat into its bottom
// ones, so full is 0xFF and 0x8410 (r 16, g 32, b 16 of 31, 63, 31) is 0x84 0x82 0x84.
TEST(HdmiScaleFrame, EachChannelGoesToItsPlaceInXrgb) {
	auto frame = blackFrame();
	frame[0] = 0x07E0;
	frame[1] = 0xF800;
	frame[2] = 0x8410;
	std::vector<uint32_t> out(960 * 160, 0);
	hdmi::scaleFrame(frame, 1, out, 960);
	CHECK_EQUAL(0x00FF00u, out[0]);
	CHECK_EQUAL(0x0000FFu, out[1]);
	CHECK_EQUAL(0x848284u, out[2]);
}

TEST_GROUP(HdmiStatusLine){};

// While the engine runs: the audio routine's load (its share of real time, the headroom figure) and the board's CPU
// (whole percents), underruns, the output peak in dBFS to a tenth (2^31 - 1 is 0 dBFS; a quarter of it is
// 20 log10(1/4) = -12.04 dBFS), and the HDMI redraw rate to a tenth.
TEST(HdmiStatusLine, WhileTheEngineRunsItShowsAudioLoadCpuUnderrunsLevelAndFps) {
	hdmi::Readings const readings{.engineRunning = true, .audioLoad = 5.4, .boardCpu = 23.6, .underruns = 0,
	                          .outputPeak = 2147483647 / 4, .fps = 4.04};
	STRCMP_EQUAL("AUDIO LOAD 5%  BOARD CPU 24%  UNDERRUNS 0  OUT -12.0 DBFS  HDMI 4.0 FPS",
	             hdmi::statusLine(readings).c_str());
}

// A peak of 0 has no dBFS (log of 0): the line says SILENT.
TEST(HdmiStatusLine, SilenceSaysSilent) {
	hdmi::Readings const readings{.engineRunning = true, .audioLoad = 12, .boardCpu = 5, .underruns = 3,
	                          .outputPeak = 0, .fps = 30};
	STRCMP_EQUAL("AUDIO LOAD 12%  BOARD CPU 5%  UNDERRUNS 3  OUT SILENT  HDMI 30.0 FPS",
	             hdmi::statusLine(readings).c_str());
}

// With no engine publishing, there's no audio load, underruns or level to show: the line says so, and keeps the
// board's CPU and the redraw rate.
TEST(HdmiStatusLine, WithNoEngineItSaysSo) {
	hdmi::Readings const readings{.engineRunning = false, .audioLoad = 0, .boardCpu = 3.2, .underruns = 0,
	                          .outputPeak = 0, .fps = 1};
	STRCMP_EQUAL("ENGINE NOT RUNNING  BOARD CPU 3%  HDMI 1.0 FPS", hdmi::statusLine(readings).c_str());
}

TEST_GROUP(HdmiText){};

namespace {
// The lit pixels of a 40x20 image, as (x, y) pairs.
std::vector<std::pair<int, int>> lit(std::vector<uint32_t> const& image) {
	std::vector<std::pair<int, int>> pixels;
	for (int y = 0; y < 20; y++) {
		for (int x = 0; x < 40; x++) {
			if (image[y * 40 + x] != 0) {
				pixels.emplace_back(x, y);
			}
		}
	}
	return pixels;
}
} // namespace

// A dash in a 5x7 font is the middle row (row 3) of its 5 columns. At 2x, "--" is two 10x2 bars at y 6-7, the second a
// 12-pixel cell (6 x 2) on.
TEST(HdmiText, CharactersAdvanceACellAtATimeAtTheScale) {
	std::vector<uint32_t> image(40 * 20, 0);
	hdmi::drawText("--", 2, 0xFFFFFF, image, 40, 0, 0);
	std::vector<std::pair<int, int>> expected;
	for (int y = 6; y < 8; y++) {
		for (int x = 0; x < 10; x++) {
			expected.emplace_back(x, y);
		}
		for (int x = 12; x < 22; x++) {
			expected.emplace_back(x, y);
		}
	}
	CHECK(expected == lit(image));
}

// Every character the status line uses, and the others names on the dashboard have, has a glyph: none of them comes out a blank cell. Lower case has none.
TEST(HdmiText, EveryCharacterTheKioskUsesHasAGlyph) {
	for (char const c : std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.%-:/_+#&',!()")) {
		std::vector<uint32_t> image(40 * 20, 0);
		hdmi::drawText(std::string_view(&c, 1), 1, 0xFFFFFF, image, 40, 0, 0);
		CHECK_TEXT(!lit(image).empty(), std::string(1, c).c_str());
	}
	std::vector<uint32_t> image(40 * 20, 0);
	hdmi::drawText("a", 1, 0xFFFFFF, image, 40, 0, 0);
	CHECK(lit(image).empty());
}

TEST_GROUP(HdmiCpu){};

// proc(5): /proc/stat's first line is "cpu" then user nice system idle iowait irq softirq steal guest guest_nice, in
// clock ticks. guest and guest_nice are already in user and nice, so they aren't added again. Busy is all but idle
// (40) and iowait (5): 10 + 1 + 4 + 2 + 3 + 0 = 20 of 65.
TEST(HdmiCpu, TheBoardsBusyAndTotalTicksComeFromProcStatsFirstLine) {
	auto const times = hdmi::boardCpuTimes("cpu  10 1 4 40 5 2 3 0 7 0\ncpu0 1 0 0 10 0 0 0 0 0 0\n");
	CHECK(times.has_value());
	CHECK_EQUAL(20, times->busy);
	CHECK_EQUAL(65, times->total);
	CHECK_FALSE(hdmi::boardCpuTimes("intr 1 2 3\n").has_value());
}

// The whole screen's picture: the border just outside the frame, the frame scaled where the layout puts it. On a screen
// too small for the frame, its middle shows.
TEST_GROUP(HdmiScreen){};

TEST(HdmiScreen, AFrameGoesWhereTheLayoutPutsIt) {
	std::vector<uint16_t> pixels(960 * 160);
	pixels[0] = 0xFFFF;             // the top-left corner
	pixels[80 * 960 + 480] = 0xFFFF; // the middle
	std::vector<uint32_t> scaled;

	hdmi::Layout const board = hdmi::layoutFor(1920, 1080);
	std::vector<uint32_t> screen(1920 * 1080);
	hdmi::drawBorder(board, screen, 1920);
	hdmi::drawFrame(pixels, board, scaled, screen, 1920);
	int const top = board.frame.y;
	CHECK_EQUAL(0x303030, screen[size_t(top - 1) * 1920]);
	CHECK_EQUAL(0xFFFFFF, screen[size_t(top) * 1920]);
	CHECK_EQUAL(0xFFFFFF, screen[size_t(top + 1) * 1920 + 1]);
	CHECK_EQUAL(0, screen[size_t(top + 2) * 1920 + 2]);
	CHECK_EQUAL(0x303030, screen[size_t(top + 320) * 1920]);

	hdmi::Layout const small = hdmi::layoutFor(640, 480);
	std::vector<uint32_t> smallScreen(640 * 480);
	hdmi::drawFrame(pixels, small, scaled, smallScreen, 640);
	CHECK_EQUAL(0, smallScreen[size_t(small.frame.y) * 640]); // the corner is off the screen
	CHECK_EQUAL(0xFFFFFF, smallScreen[size_t(small.frame.y + 80) * 640 + 320]);
}
