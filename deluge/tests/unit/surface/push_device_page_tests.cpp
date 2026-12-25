// The Push 2's Device page (push_device_page.h) against its design (docs/ux/push-device-page.md): each of its pictures,
// pixel for pixel, and what no picture shows: texts too long, positions out of range, tracks the page can't place.
#include "CppUTest/TestHarness.h"
#include "page_shot.h"
#include "push_device_page.h"
#include "push_device_page_cases.h"
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace surface::device;
namespace cases = surface::device::cases;
namespace color = surface::push_page::color;
namespace es = engine_status;

namespace {
struct Picture {
	std::vector<uint16_t> pixels = std::vector<uint16_t>(surface::push_page::kPixels);
	explicit Picture(Page const& page) {
		render(page, surface::page_shot::swing(), Pixels(pixels.data(), surface::push_page::kPixels));
	}
	uint16_t at(int x, int y) const { return pixels[size_t(y) * 960 + x]; }
	/// How many pixels of this color are in a rectangle.
	int count(int left, int top, int width, int height, uint16_t c) const {
		int n = 0;
		for (int y = top; y < top + height; y++) {
			for (int x = left; x < left + width; x++) {
				n += at(x, y) == c;
			}
		}
		return n;
	}
	bool operator==(Picture const&) const = default;
};

/// zlib's CRC-32, as the reference's checksums are made.
uint32_t crc32(uint8_t const* data, size_t size) {
	uint32_t crc = ~0u;
	for (size_t i = 0; i < size; i++) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; bit++) {
			crc = crc & 1 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
		}
	}
	return ~crc;
}

/// The rows where a picture isn't the reference's: " rows 88-95 104-111", or nothing.
std::string differingRows(Picture const& picture, cases::Reference const& reference) {
	std::vector<uint8_t> const rgb = surface::page_shot::rgbBytes(picture.pixels);
	size_t const band = 8 * 960 * 3;
	std::string out;
	for (size_t b = 0; b < 160 / 8; b++) {
		if (crc32(&rgb[b * band], band) != reference.bands.at(b)) {
			out += (out.empty() ? " rows " : " ") + std::to_string(b * 8) + "-" + std::to_string(b * 8 + 7);
		}
	}
	return out;
}

/// FM1-8P's track with every control unset, continuous and at the middle, named C1 to C8.
cases::Case fm18p() {
	cases::Case c{cases::song()};
	c.engine.status.currentTrack = c.device.track = 2;
	c.device.shows = Shows::controls;
	cases::put(c.device.engine, "FM1-8P");
	for (int i = 0; i < 8; i++) {
		cases::put(c.device.controls[i].name, "C" + std::to_string(i + 1));
		cases::put(c.device.controls[i].text, "50 %");
		c.device.controls[i].position = c.device.controls[i].preset = 0.5f;
	}
	return c;
}
} // namespace

TEST_GROUP(DevicePagePixels){};

// Section 8: each case is its picture (docs/ux/push-device-page/*.png), compared as CRC-32s of every 8 rows
// (push_device_page_reference.inc). The stand-in SWING in the dock is one pixel off an OLED's, so it isn't compared.
TEST(DevicePagePixels, EachCaseIsTheDesignsPicture) {
	CHECK(cases::references().size() >= 26);
	for (cases::Reference const& reference : cases::references()) {
		Picture picture(cases::caseOf(reference).page());
		if (std::string(reference.name) == "menu-dock") {
			CHECK(picture.count(352, 56, 256, 14, color::white) > 0);
			surface::push_page::Canvas{Pixels(picture.pixels.data(), surface::push_page::kPixels)}.fill(352, 56, 256, 14,
			                                                                                           color::black);
		}
		STRCMP_EQUAL(reference.name, (reference.name + differingRows(picture, reference)).c_str());
	}
}

TEST_GROUP(DevicePageBar){};

TEST(DevicePageBar, APositionsPlaceIsTheDesigns) {
	// Section 2: bottom 0, center 50, top 99
	CHECK_EQUAL(0, barPlace(positionOf(INT32_MIN, false), false));
	CHECK_EQUAL(50, barPlace(positionOf(0, false), false));
	CHECK_EQUAL(99, barPlace(positionOf(INT32_MAX, false), false));
	CHECK_EQUAL(0, barPlace(positionOf(INT32_MIN, true), true));
	CHECK_EQUAL(50, barPlace(positionOf(0, true), true));
	CHECK_EQUAL(99, barPlace(positionOf(INT32_MAX, true), true));
	for (bool const bipolar : {false, true}) { // and a knob's 129 steps
		CHECK_EQUAL(0, barPlace(positionOfKnob(0, bipolar), bipolar));
		CHECK_EQUAL(50, barPlace(positionOfKnob(64, bipolar), bipolar));
		CHECK_EQUAL(99, barPlace(positionOfKnob(128, bipolar), bipolar));
	}
}

TEST(DevicePageBar, NoPositionLeavesTheBar) {
	float const inf = std::numeric_limits<float>::infinity(), most = std::numeric_limits<float>::max();
	for (bool const bipolar : {false, true}) {
		for (float const low : {-inf, -most, -1.5f, NAN}) {
			CHECK_EQUAL(0, barPlace(low, bipolar));
		}
		for (float const high : {inf, most, 1.5f}) {
			CHECK_EQUAL(99, barPlace(high, bipolar));
		}
	}
}

// Whatever a control's position, choices and state, nothing of it is outside its column.
TEST(DevicePageBar, AnyPositionDrawsInsideItsColumn) {
	float const inf = std::numeric_limits<float>::infinity();
	for (float const position : {-inf, -2.0f, -1.0f, 0.0f, 0.5f, 1.0f, 2.0f, inf, float(NAN)}) {
		for (int const choices : {0, 1, 2, 4, 13, 14, 255}) {
			for (State const state : {State::unset, State::set, State::automated, State::overridden}) {
				cases::Case c = fm18p();
				std::memset(c.device.controls, 0, sizeof c.device.controls);
				Control& control = c.device.controls[3];
				cases::put(control.name, "WAVE");
				control.position = position;
				control.preset = -position;
				control.choices = uint8_t(choices);
				control.bipolar = choices % 2 == 1;
				control.state = state;
				Picture const p(c.page());
				CHECK(p.count(362, 80, 116, 59, color::black) < 116 * 59);
				CHECK_EQUAL(362 * 91, p.count(0, 48, 362, 91, color::black));
				CHECK_EQUAL(482 * 91, p.count(478, 48, 482, 91, color::black));
			}
		}
	}
}

TEST_GROUP(DevicePageText){};

// A text with no room at the large size is drawn whole at the small one; no text reaches the next column.
TEST(DevicePageText, ATextTooLongForItsColumnStaysInIt) {
	for (char const* text : {"100.0 KHZ", "-1234567", "SQUARE PLUS SAW", "123456789012345", "1:1000000 2:10000", ""}) {
		cases::Case c = fm18p();
		std::memset(c.device.controls, 0, sizeof c.device.controls);
		Control& control = c.device.controls[2];
		cases::put(control.name, "RESONANCE X");
		cases::put(control.text, text);
		for (bool const touched : {false, true}) {
			c.hand.touched = touched ? std::optional(2) : std::nullopt;
			Picture const p(c.page());
			CHECK_EQUAL_TEXT(242 * 91, p.count(0, 48, 242, 91, color::black), text);
			CHECK_EQUAL_TEXT(602 * 91, p.count(358, 48, 602, 91, color::black), text);
			CHECK_EQUAL_TEXT(242 * 24, p.count(0, 20, 242, 24, color::black), text);
			CHECK_EQUAL_TEXT(602 * 24, p.count(358, 20, 602, 24, color::black), text);
		}
	}
}

// Section 2: the preset ends by x 341, where the readouts begin, keeping a number at its end.
TEST(DevicePageText, ALongPresetIsCutBeforeTheReadouts) {
	cases::Case c = fm18p();
	Picture const named(c.page());
	cases::put(c.device.preset, "THE LONGEST NAME OF A PRESET 12");
	Picture const p(c.page());
	CHECK_EQUAL(4 * 20, p.count(342, 0, 4, 20, color::black));
	cases::put(c.device.preset, "THE LONGEST NAME 12"); // 19 characters: x 116 to 341
	CHECK(p == Picture(c.page()));
	CHECK(!(p == named));
}

// Bytes with no 0 at the end are read no further than their array.
TEST(DevicePageText, AFullArrayIsReadToItsEndOnly) {
	cases::Case c = fm18p();
	std::memset(c.device.engine, 'W', sizeof c.device.engine);
	std::memset(c.device.preset, 'W', sizeof c.device.preset);
	std::memset(c.device.controls[0].name, 'W', sizeof c.device.controls[0].name);
	std::memset(c.device.controls[0].text, 'W', sizeof c.device.controls[0].text);
	Page const page = c.page();
	CHECK_EQUAL(sizeof c.device.engine, page.engine.size());
	CHECK_EQUAL(sizeof c.device.preset, page.preset.size());
	Picture const p(page);
	CHECK_EQUAL(4 * 20, p.count(342, 0, 4, 20, color::black));
}

TEST_GROUP(DevicePageNotice){};

// Section 2, "What stands in the preset's place": the hand comes before the track's state. Every reason at once, then
// the first taken away each time.
TEST(DevicePageNotice, TheFirstReasonInTheDesignsOrderIsSaid) {
	cases::Case c = fm18p();
	es::Track& track = c.engine.status.tracks[2];
	auto said = [&] {
		std::optional<Notice> const notice = c.page().notice;
		return notice ? std::string(notice->words) : std::string();
	};
	c.engine.status.anySolo = true;
	track.muted = track.off = true;
	c.device.step = c.hand.solo = c.hand.mute = c.hand.remove = true;
	c.device.controls[7].state = State::set;
	STRCMP_EQUAL("TOUCH A CONTROL TO RESET", said().c_str());
	c.device.controls[7].state = State::unset; // nothing to reset
	STRCMP_EQUAL("MUTE", said().c_str());
	c.hand.mute = false;
	STRCMP_EQUAL("SOLO", said().c_str());
	c.hand.solo = false;
	STRCMP_EQUAL("STEP", said().c_str());
	c.device.step = false;
	STRCMP_EQUAL("MUTED", said().c_str());
	track.muted = false;
	STRCMP_EQUAL("CLIP OFF", said().c_str());
	track.off = false;
	STRCMP_EQUAL("OTHER SOLO", said().c_str());
	track.soloed = true;
	STRCMP_EQUAL("", said().c_str());
	track.muted = true; // a soloed track always sounds
	STRCMP_EQUAL("", said().c_str());
}

TEST(DevicePageNotice, ABoxIsForTheHandAndWordsForTheTrack) {
	cases::Case c = fm18p();
	c.hand.solo = true;
	CHECK(Picture(c.page()).at(112, 0) == color::blue); // x 116, less 4
	c.hand.solo = false;
	c.engine.status.tracks[2].muted = true;
	Picture const p(c.page());
	CHECK_EQUAL(0, p.count(112, 0, 4, 20, color::amber));
	CHECK(p.count(116, 0, 226, 20, color::amber) > 0);
}

TEST_GROUP(DevicePageTrack){};

TEST(DevicePageTrack, WithNoNamesOfItsOwnThePageSaysTheTracks) {
	cases::Case c = fm18p();
	STRCMP_EQUAL("3", c.page().number.c_str());
	STRCMP_EQUAL("FM1-8P", c.page().engine.c_str());
	STRCMP_EQUAL("T17 SOUNDTRACK", c.page().preset.c_str());
	c.device.engine[0] = 0;
	STRCMP_EQUAL("SYNTH", c.page().engine.c_str());
	cases::put(c.device.preset, "Snare"); // a kit's drum with a hosted synth
	STRCMP_EQUAL("SNARE", c.page().preset.c_str());
}

// Section 8: outside the window no name key is filled, and the top strip still says which track it is.
TEST(DevicePageTrack, ATrackOutsideTheWindowIsStillNamed) {
	cases::Case c = fm18p();
	c.engine.status.gridCount = 12;
	for (int i = 0; i < 4; i++) {
		c.engine.status.grid[8 + i] = uint8_t(i);
		c.engine.status.grid[i] = es::kNotListed;
	}
	Page const page = c.page();
	STRCMP_EQUAL("11", page.number.c_str());
	for (auto const& key : page.keys) {
		CHECK(!key.selected);
	}
}

TEST(DevicePageTrack, ATrackThatIsNotInTheGridHasNoNumber) {
	cases::Case c = fm18p();
	c.engine.status.grid[2] = es::kNotListed;
	Page const page = c.page();
	CHECK(page.shown);
	CHECK(page.number.empty());
}

// Section 7: each view's line. A kit's says the way to the other; only the song's color bar is in no track's color.
TEST(DevicePageTrack, TheGoldKnobsViewsEachHaveTheirLine) {
	cases::Case c = fm18p();
	c.device.shows = Shows::goldKnobs;
	std::vector<Picture> seen;
	for (Whose const whose :
	     {Whose::none, Whose::track, Whose::kit, Whose::drum, Whose::midi, Whose::song, Whose::songOff}) {
		c.device.whose = whose;
		Picture const p(c.page());
		CHECK(p.count(240, 84, 480, 14, color::white) > 0);
		CHECK_EQUAL(whose == Whose::kit || whose == Whose::drum || whose == Whose::songOff,
		            p.count(240, 104, 480, 14, color::dim) > 0);
		CHECK_EQUAL(whose == Whose::song || whose == Whose::songOff, p.at(4, 44) == color::text);
		for (Picture const& other : seen) {
			CHECK(!(p == other));
		}
		seen.push_back(p);
	}
}

TEST(DevicePageTrack, NoTrackSaysToSelectOne) {
	for (int const track : {-1, 8, int(es::kMaxTracks), INT32_MIN, INT32_MAX}) {
		cases::Case c = fm18p();
		c.device.track = track;
		Page const page = c.page();
		CHECK(!page.shown);
		STRCMP_EQUAL("SELECT A TRACK BELOW", page.message.c_str());
	}
}

TEST(DevicePageTrack, BeforeTheEngineItSaysStarting) {
	cases::Case c = fm18p();
	c.engine.engine = false;
	Page const page = c.page();
	CHECK(!page.shown);
	STRCMP_EQUAL("STARTING", page.message.c_str());
}

// An empty name is a slot the synth doesn't use: an empty column.
TEST(DevicePageTrack, AnUnusedSlotIsAnEmptyColumn) {
	cases::Case c = fm18p();
	c.device.controls[5].name[0] = 0;
	c.hand.touched = 5;
	Picture const p(c.page());
	CHECK_EQUAL(120 * 23, p.count(600, 20, 120, 23, color::black));
	CHECK_EQUAL(120 * 91, p.count(600, 48, 120, 91, color::black));
}
