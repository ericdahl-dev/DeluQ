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

/// The rows where a picture isn't the reference's: " rows 88-95 104-111", or nothing.
std::string differingRows(Picture const& picture, cases::Reference const& reference) {
	std::vector<uint8_t> const rgb = surface::page_shot::rgbBytes(picture.pixels);
	size_t const band = 8 * 960 * 3;
	std::string out;
	for (size_t b = 0; b < 160 / 8; b++) {
		if (surface::page_shot::crc32(&rgb[b * band], band) != reference.bands.at(b)) {
			out += (out.empty() ? " rows " : " ") + std::to_string(b * 8) + "-" + std::to_string(b * 8 + 7);
		}
	}
	return out;
}

std::string differingRows(Picture const& picture, cases::PagedReference const& reference) {
	return differingRows(picture, cases::Reference{reference.name, {}, reference.bands});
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

// A synth with settings and a kit's drums on the keys (docs/ux/push-device-page-2.md section 9, the first two builds'
// cases): each is its picture (docs/ux/push-device-page-2/*.png), compared the same way
// (push_device_page_2_reference.inc).
TEST(DevicePagePixels, EachCaseOfASynthWithSettingsIsTheDesignsPicture) {
	CHECK_EQUAL(23u, cases::pagedReferences().size());
	for (cases::PagedReference const& reference : cases::pagedReferences()) {
		Picture picture(cases::pagedPageOf(reference));
		STRCMP_EQUAL(reference.name, (reference.name + differingRows(picture, reference)).c_str());
	}
}

// The song in the sound's place (docs/ux/push-song-compressor.md section 10), compared the same way
// (push_song_compressor_reference.inc). Its pictures of a sound with the key SONG are the sister pages' own cases.
TEST(DevicePagePixels, EachCaseOfTheSongIsTheDesignsPicture) {
	CHECK_EQUAL(15u, cases::songReferences().size());
	for (cases::SongReference const& reference : cases::songReferences()) {
		Picture picture(cases::songPageOf(reference));
		STRCMP_EQUAL(reference.name,
		             (reference.name + differingRows(picture, cases::Reference{reference.name, {}, reference.bands})).c_str());
	}
}

// The key EXPORT on the song's page (docs/ux/push-export-page.md section 1), where there is an exporter: the top of the design's
// picture 01-way-in-song-page.png, and nothing else of the page moves.
TEST(DevicePagePixels, TheKeyExportIsTheDesignsAndMovesNothing) {
	for (cases::SongReference const& reference : cases::songReferences()) {
		Page page = cases::songPageOf(reference);
		Picture const without(page);
		page.exportKey = true;
		Picture const with(page);
		if (std::string_view(reference.name) == "comp") {
			std::vector<uint8_t> const rgb = surface::page_shot::rgbBytes(with.pixels);
			constexpr size_t kBand = 8 * 960 * 3;
			LONGLONGS_EQUAL(0xD0D1A459u, surface::page_shot::crc32(&rgb[0], kBand));
			LONGLONGS_EQUAL(0x145680D8u, surface::page_shot::crc32(&rgb[kBand], kBand));
			LONGLONGS_EQUAL(0xC76F1F81u, surface::page_shot::crc32(&rgb[2 * kBand], kBand));
		}
		int moved = 0;
		for (int y = 0; y < 160; y++) {
			for (int x = 0; x < 960; x++) {
				moved += (y >= 20 || x < 840) && with.at(x, y) != without.at(x, y);
			}
		}
		CHECK_EQUAL_TEXT(0, moved, reference.name);
	}
}

// M24 (docs/ux/push-device-page-m24.md), compared the same way (push_device_page_m24_reference.inc).
TEST(DevicePagePixels, EachCaseOfTheMapOfModelsIsTheDesignsPicture) {
	CHECK_EQUAL(12u, cases::mapReferences().size());
	for (cases::MapReference const& reference : cases::mapReferences()) {
		Picture picture(cases::mapCaseOf(reference).page());
		STRCMP_EQUAL(reference.name,
		             (reference.name + differingRows(picture, cases::Reference{reference.name, {}, reference.bands})).c_str());
	}
}

namespace {
cases::Case mapCase(std::string_view name) {
	for (cases::MapReference const& reference : cases::mapReferences()) {
		if (name == reference.name) {
			return cases::mapCaseOf(reference);
		}
	}
	FAIL("no such case");
	return {};
}
} // namespace

TEST_GROUP(DevicePageMap){};

// Before another model is chosen the strip is the sound's: there is nothing to undo. Then it is what undo brings back.
TEST(DevicePageMap, TheStripSaysWhatUndoBringsBackOnceAnotherModelIsChosen) {
	cases::Case c = mapCase("model-turned");
	STRCMP_EQUAL("UNDO: FILTER + KNOBS", c.page().notice->words.c_str());
	c.device.map.letGo = false;
	STRCMP_EQUAL("UNDO: FILTER", c.page().notice->words.c_str());
	c.device.map.place = c.device.map.before;
	CHECK_FALSE(c.page().notice.has_value());
	CHECK_EQUAL(size_t(hosted::m24::places()), c.page().map.size());
}

// A popup hides the values, whose rows would stick out around it, and the map for the same reason.
TEST(DevicePageMap, APopupIsOverThePageWithoutTheMap) {
	cases::Case c = mapCase("model-turned");
	Page const with = [&] {
		Page page = c.page();
		page.popup = "UNDO";
		return page;
	}();
	Page without = with;
	without.map.clear();
	CHECK(Picture(with).pixels == Picture(without).pixels);
}

// On SHAPE it isn't said: its settings have no automation.
TEST(DevicePageMap, ThatAutomationStaysIsSaidOnMainAlone) {
	cases::Case c = mapCase("auto-stays");
	STRCMP_EQUAL("AUTO STAYS", c.page().notice->words.c_str());
	c.hand.page = 1;
	CHECK_FALSE(c.page().notice.has_value());
}

// Stopped, or with a step held, the knobs have the model's names though MODEL is automated.
TEST(DevicePageMap, TheKnobsAreNumbersOnlyWhileTheModelsAutomationPlays) {
	cases::Case c = mapCase("model-automated");
	STRCMP_EQUAL("KNOB 3", c.page().input.controls[2].name);
	STRCMP_EQUAL("36 %", c.page().input.controls[2].text);
	STRCMP_EQUAL("ENV AMT", c.page().input.controls[4].name);
	c.device.step = true;
	STRCMP_EQUAL("CUTOFF", c.page().input.controls[2].name);
	c.device.step = false;
	c.engine.status.playing = false;
	STRCMP_EQUAL("CUTOFF", c.page().input.controls[2].name);
	c.engine.status.playing = true;
	c.device.controls[0].state = State::overridden; // the hand's, until the automation takes it back: it stands still
	STRCMP_EQUAL("CUTOFF", c.page().input.controls[2].name);
	// a model without a second output: its place stays, so that nothing comes and goes with the models
	c.device.controls[0].state = State::automated;
	c.device.controls[7].name[0] = 0;
	STRCMP_EQUAL("KNOB 8", c.page().input.controls[7].name);
}

// Section 8: each case is its picture (docs/ux/push-device-page/*.png), compared as CRC-32s of every 8 rows
// (push_device_page_reference.inc). The stand-in SWING in the dock is one pixel off an OLED's, so it isn't compared.
TEST(DevicePagePixels, EachCaseIsTheDesignsPicture) {
	CHECK(cases::references().size() >= 24);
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
		CHECK(p.at(4, 44) != color::text); // the track's: the song has a page of its own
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

// --- A synth with settings (docs/ux/push-device-page-2.md) ---
namespace {
/// DRUM's KICK on the kit's drum, SHAPE shown, as the design's first-build picture has it.
cases::Case shapeOfAKick() {
	return cases::pagedCaseOf(cases::pagedReferences().at(0));
}
std::string wordsOf(cases::Case const& c) {
	Page const page = c.page();
	return page.notice ? std::string(page.notice->words) : std::string();
}
} // namespace

TEST_GROUP(DevicePageSettings){};

// Section 3: what is said in the name's place, the first of these that is so. Every reason at once, then the first taken
// away each time. A notice of the hand's is in a box and takes the synth's place too; a lasting one stays beside the
// drum's name.
TEST(DevicePageSettings, TheNoticeIsTheFirstReasonThatHolds) {
	cases::Case c = shapeOfAKick();
	c.hand = {.mute = true, .solo = true, .remove = true, .shift = true, .page = 1, .whose = true};
	c.device.step = true;
	c.device.clips = 2;
	c.device.recordOn = true;
	c.engine.status.tracks[0].muted = true;
	STRCMP_EQUAL("TOUCH: RESET", wordsOf(c).c_str());
	CHECK(c.page().notice->box);
	c.hand.remove = false;
	STRCMP_EQUAL("MUTE A TRACK", wordsOf(c).c_str());
	c.hand.mute = false;
	STRCMP_EQUAL("SOLO A TRACK", wordsOf(c).c_str());
	c.hand.solo = false;
	STRCMP_EQUAL("DEVICE: KIT", wordsOf(c).c_str());
	c.hand.shift = false;
	STRCMP_EQUAL("NOT PER STEP", wordsOf(c).c_str());
	CHECK(c.page().notice->box);
	c.device.step = false;
	STRCMP_EQUAL("ALL CLIPS", wordsOf(c).c_str());
	CHECK_FALSE(c.page().notice->box);
	CHECK_FALSE(c.page().notice->lasting);
	c.hand.whose = false;
	STRCMP_EQUAL("NO AUTO", wordsOf(c).c_str());
	CHECK(c.page().notice->lasting);
	c.device.recordOn = false;
	STRCMP_EQUAL("MUTED", wordsOf(c).c_str());
	CHECK(c.page().notice->lasting);
	c.engine.status.tracks[0].muted = false;
	STRCMP_EQUAL("", wordsOf(c).c_str());

	// MAIN: a step's turn is the step's, this clip's own, and Record records it
	c.hand = {.page = 0, .whose = true};
	c.device.step = true;
	c.device.recordOn = true;
	STRCMP_EQUAL("STEP", wordsOf(c).c_str());
	c.device.step = false;
	STRCMP_EQUAL("THIS CLIP", wordsOf(c).c_str());
	c.device.clips = 1; // one clip: nothing to tell apart
	STRCMP_EQUAL("", wordsOf(c).c_str());
	// Delete with nothing changed on the page shown: nothing to reset, so nothing said
	c.hand = {.remove = true, .page = 2};
	c.device.recordOn = false;
	STRCMP_EQUAL("", wordsOf(c).c_str());
	// Shift on a synth's own track: Shift + Device is the kit's only for a drum
	c.hand = {.shift = true, .page = 1};
	c.device.drum = false;
	STRCMP_EQUAL("", wordsOf(c).c_str());
}

// Section 2: the keys are MAIN and the synth's own pages, the one shown chosen; a square after a key's word says that
// something on its page isn't the sound's own, on the pages not shown too. A synth with one page has two keys, and its
// name begins after them.
TEST(DevicePageSettings, TheKeysAreThePagesAndASquareMarksAChangedOne) {
	cases::Case c = shapeOfAKick(); // SHAPE shown, and changed
	Page page = c.page();
	CHECK_EQUAL(3u, page.pageKeys.size());
	STRCMP_EQUAL("MAIN", page.pageKeys[0].name.c_str());
	STRCMP_EQUAL("SHAPE", page.pageKeys[1].name.c_str());
	STRCMP_EQUAL("TRIM", page.pageKeys[2].name.c_str());
	CHECK_EQUAL(1, page.pageShown);
	CHECK_FALSE(page.pageKeys[0].changed);
	CHECK(page.pageKeys[1].changed);
	CHECK_FALSE(page.pageKeys[2].changed);
	Picture const shape(page);
	CHECK_EQUAL(36, shape.count(224, 7, 6, 6, color::black)); // in the filled key
	CHECK_EQUAL(0, shape.count(104, 7, 6, 6, color::text));
	// From MAIN one sees that SHAPE was changed; and a control set on MAIN marks MAIN
	c.hand.page = 0;
	cases::put(c.device.controls[1].name, "DROP");
	cases::put(c.device.controls[1].text, "45.0 st");
	c.device.controls[1].state = State::set;
	Picture const main(c.page());
	CHECK_EQUAL(0, c.page().pageShown);
	CHECK_EQUAL(36, main.count(104, 7, 6, 6, color::black));
	CHECK_EQUAL(36, main.count(224, 7, 6, 6, color::text));
	CHECK_EQUAL(0, main.count(344, 7, 6, 6, color::text));
	CHECK(main.count(120, 21, 120, 20, color::white) > 0); // MAIN's columns: DROP's name
	// A page the synth doesn't have: MAIN
	c.hand.page = 3;
	CHECK_EQUAL(0, c.page().pageShown);
	// One page of settings: two keys, and the synth's name from x 244
	c.device.pages = 1;
	c.hand.page = 1;
	Page const one = c.page();
	CHECK_EQUAL(2u, one.pageKeys.size());
	Picture const two(one);
	CHECK_EQUAL(0, two.count(240, 0, 4, 20, color::white));
	CHECK(two.count(244, 0, 60, 20, color::white) > 0);
	CHECK_EQUAL(0, two.count(242, 0, 118, 1, color::dim)); // no third key's frame
}

// Sections 4 and 5: an idle setting is dim, with why in its bar's place; with a step held every setting is dim, with no
// bar and no reason, and a touched one isn't lit, since a turn then does nothing.
TEST(DevicePageSettings, AnIdleSettingSaysWhyAndAHeldStepDimsThemAll) {
	cases::Case c = shapeOfAKick();
	Control& wave = c.device.settings[0][0];
	uint16_t const ink = surface::push_page::trackColor(0);
	Picture const live(c.page());
	CHECK(live.count(0, 86, 120, 30, ink) > 0); // WAVE's cells
	wave.idle = true;
	cases::put(wave.why, "MIX NOISE");
	Picture const idle(c.page());
	CHECK_EQUAL(0, idle.count(0, 86, 120, 30, ink));
	CHECK(idle.count(10, 93, 108, 14, color::dim) > 0);    // the reason
	CHECK_EQUAL(0, idle.count(0, 21, 120, 20, color::white)); // its name is dim
	CHECK(idle.count(0, 50, 120, 30, color::dim) > 0);      // and its value stays, dim
	wave.idle = false;
	c.device.step = true;
	c.hand.touched = 4;
	Picture const held(c.page());
	CHECK_EQUAL(0, held.count(0, 86, 960, 30, ink));
	CHECK_EQUAL(0, held.count(0, 21, 960, 20, color::white));
	CHECK_EQUAL(0, held.count(0, 93, 960, 14, color::dim)); // nothing in the bars' place
	// on MAIN a held step is the controls' own business: they stay lit
	c.hand.page = 0;
	cases::put(c.device.controls[0].name, "PITCH");
	cases::put(c.device.controls[0].text, "49 Hz");
	CHECK(Picture(c.page()).count(0, 21, 120, 20, color::white) > 0);
}

// Section 3: the health readouts give way while they are quiet; one that isn't shows at x 512, the most serious if there
// are several (an underrun, then the output, then the load), and the drum's name is cut before it.
TEST(DevicePageSettings, OnlyAReadoutThatIsntQuietShowsAndTheNameIsCutForIt) {
	cases::Case c = shapeOfAKick();
	c.hand = {.page = 1};
	cases::put(c.device.preset, "THE LONGEST DRUM NAME 12");
	Page page = c.page();
	Picture const quiet(page);
	CHECK(quiet.count(512, 0, 81, 20, color::text) > 0); // the name runs through
	CHECK_EQUAL(0, quiet.count(594, 0, 10, 20, color::text));
	page.load = {"93%", surface::push_page::Alert::alarm};
	Picture const loud(page);
	CHECK(loud.count(512, 0, 81, 20, color::red) > 0);
	CHECK_EQUAL(0, loud.count(504, 0, 8, 20, color::text));
	page.underruns = {"3", surface::push_page::Alert::warning};
	Picture const under(page);
	CHECK(under.count(512, 0, 81, 20, color::amber) > 0);
	CHECK_EQUAL(0, under.count(512, 0, 81, 20, color::red));
}

// --- The song (docs/ux/push-song-compressor.md) ---
namespace {
/// The song's compressor at work, five of its controls turned, as the design's picture has it.
cases::Case turnedSong() {
	for (cases::SongReference const& reference : cases::songReferences()) {
		if (std::string_view(reference.name) == "turned") {
			return cases::songCaseOf(reference);
		}
	}
	return {};
}
} // namespace

TEST_GROUP(DevicePageSong){};

// Section 5: 20 pixels a dB to 8 dB, then 5 to 20 dB, where it is full; to a pixel, halves up.
TEST(DevicePageSong, TheMeterIsWideWhereGlueIs) {
	CHECK_EQUAL(0, reductionPlace(0));
	CHECK_EQUAL(0, reductionPlace(-3));
	CHECK_EQUAL(20, reductionPlace(10));
	CHECK_EQUAL(68, reductionPlace(34));
	CHECK_EQUAL(160, reductionPlace(80));
	CHECK_EQUAL(161, reductionPlace(81)); // 160.5
	CHECK_EQUAL(206, reductionPlace(172));
	CHECK_EQUAL(220, reductionPlace(200));
	CHECK_EQUAL(220, reductionPlace(690));
}

// Section 6: what is said in the song's name's place, by the settings' pages' order. KNOBS is the Deluge's own: its params
// are recorded and a step has them, so neither is said there.
TEST(DevicePageSong, TheNoticeIsTheFirstReasonThatHolds) {
	cases::Case c = turnedSong();
	c.hand = {.mute = true, .solo = true, .remove = true, .song = true};
	c.device.song.step = c.device.recordOn = true;
	auto const words = [&] {
		Page const page = c.page();
		return page.notice ? std::string(page.notice->words) : std::string();
	};
	STRCMP_EQUAL("TOUCH: RESET", words().c_str());
	c.hand.remove = false;
	STRCMP_EQUAL("MUTE A TRACK", words().c_str());
	c.hand.mute = false;
	STRCMP_EQUAL("SOLO A TRACK", words().c_str());
	c.hand.solo = false;
	STRCMP_EQUAL("NOT PER STEP", words().c_str());
	c.device.song.step = false;
	STRCMP_EQUAL("NO AUTO", words().c_str());
	c.hand.songPage = 1;
	STRCMP_EQUAL("", words().c_str());
	c.hand.remove = true;
	STRCMP_EQUAL("", words().c_str());
	c.hand.songPage = 0;
	for (Control& control : c.device.song.controls) {
		control.state = State::unset;
	}
	STRCMP_EQUAL("NO AUTO", words().c_str()); // Delete held, and nothing to put back
}

// The song needs no track, and a song never saved says so. Without a song there is neither page nor key.
TEST(DevicePageSong, TheSongIsShownWithoutATrackAndHasTheKeysPlace) {
	cases::Case c = turnedSong();
	c.device.track = -1;
	c.engine.status.currentTrack = -1;
	c.engine.status.songName[0] = 0;
	Page const page = c.page();
	CHECK(page.shown);
	STRCMP_EQUAL("UNSAVED SONG", page.preset.c_str());
	CHECK(Picture(page).at(724, 2) == color::white); // SONG, filled
	c.hand.song = false;
	Page const none = c.page();
	STRCMP_EQUAL("SELECT A TRACK BELOW", none.message.c_str());
	CHECK(Picture(none).at(722, 2) == color::dim); // its frame
	c.engine.status = {};
	Picture const noSong(c.page());
	CHECK_EQUAL(0, noSong.count(720, 0, 120, 20, color::dim));
}
