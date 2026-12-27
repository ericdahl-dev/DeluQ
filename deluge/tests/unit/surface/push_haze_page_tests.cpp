// HAZE's page on the Push 2's display and FROZEN on the others (push_haze_page.h) against their design
// (docs/ux/push-haze.md): each of its pictures, pixel for pixel, and what no picture shows.
#include "CppUTest/TestHarness.h"
#include "page_shot.h"
#include "push_haze_cases.h"
#include "push_pictures.h"
#include <memory>
#include <string>
#include <vector>

using namespace surface;
using haze_page::Page;
using haze_page::cases::Case;
using haze_page::cases::caseOf;
using haze_page::cases::Its;
namespace color = push_page::color;

namespace {
struct Drawn {
	std::vector<uint16_t> pixels = std::vector<uint16_t>(push_page::kPixels);
	Drawn() = default;
	explicit Drawn(Page const& page) { haze_page::render(page, page_shot::swing(), all()); }
	push_page::Pixels all() { return push_page::Pixels(pixels.data(), push_page::kPixels); }
	/// Whether anything that isn't black is in a rectangle.
	bool lit(int left, int top, int width, int height) const {
		for (int y = top; y < top + height; y++) {
			for (int x = left; x < left + width; x++) {
				if (pixels[size_t(y) * 960 + x] != color::black) {
					return true;
				}
			}
		}
		return false;
	}
	/// The rows that aren't the reference's.
	std::string differing(haze_page::cases::Reference const& reference) const {
		std::vector<uint8_t> const rgb = page_shot::rgbBytes(pixels);
		constexpr size_t kBand = 8 * 960 * 3;
		std::string rows;
		for (size_t b = 0; b < reference.bands.size(); b++) {
			if (page_shot::crc32(&rgb[b * kBand], kBand) != reference.bands[b]) {
				rows += " rows " + std::to_string(b * 8) + "-" + std::to_string(b * 8 + 7);
			}
		}
		return rows;
	}
};
std::string textOf(device::Control const& c) {
	return c.idle && c.why[0] != 0 ? c.why : c.text;
}
} // namespace

TEST_GROUP(HazePagePixels){};

// The design's renderer (docs/ux/push_haze.py) and the page's own code, each from its own numbers: the same pictures.
TEST(HazePagePixels, EachCaseIsTheDesignsPicture) {
	CHECK_EQUAL(45u, haze_page::cases::references().size());
	for (haze_page::cases::Reference const& reference : haze_page::cases::references()) {
		Drawn drawn;
		CHECK_TEXT(haze_page::cases::draw(reference.name, drawn.all())
		               || haze_page::cases::drawOled(reference.name, std::array<uint8_t, 768>{}, drawn.all()),
		           std::string(reference.name).c_str());
		if (reference.name.ends_with("-menu")) {
			// The stand-in OLED's SWING is at an odd x, where the design's dock has none
			push_page::Canvas{drawn.all()}.fill(352, 56, 256, 14, color::black);
		}
		STRCMP_EQUAL(std::string(reference.name).c_str(), (std::string(reference.name) + drawn.differing(reference)).c_str());
	}
}

TEST_GROUP(HazePageWords){};

// Section 10's worked values, as they are written.
TEST(HazePageWords, TheValuesAreWrittenAsTheDesignHasThem) {
	auto const column = [](Case const& c, Its which) { return textOf(c.page().columns[size_t(which)]); };
	struct Want {
		int value;
		char const* text;
	};
	for (Want const want : {Want{-24, "-24 ST"}, {-1, "-1 ST"}, {0, "0 ST"}, {24, "+24 ST"}}) {
		STRCMP_EQUAL(want.text, column(Case().set({{Its::pitch, want.value}}), Its::pitch).c_str());
	}
	for (Want const want : {Want{1, "-48 DB"}, {45, "-4 DB"}, {49, "0 DB"}, {55, "+6 DB"}, {0, "OFF"}}) {
		STRCMP_EQUAL(want.text, column(Case().set({{Its::level, want.value}}), Its::level).c_str());
	}
	struct Tone {
		int value, hz;
		char const* text;
	};
	for (Tone const want : {Tone{0, 31, "LP 31"}, {36, 2789, "LP 2.8K"}, {49, 14123, "LP 14K"}, {50, 16000, "OPEN"}, {51, 18, "HP 18"},
	                        {100, 8000, "HP 8.0K"}}) {
		Case c;
		c.delay().set({{Its::smooth, want.value}});
		c.told().toneHz = uint16_t(want.hz);
		STRCMP_EQUAL(want.text, column(c, Its::smooth).c_str());
	}
	// Under 8 BPM not even 1/32 fits: the whole memory
	Case slow;
	slow.delay();
	slow.told().timeLeast = slow.told().loopLeast = 0;
	slow.told().timeMost = slow.told().loopMost = -1;
	slow.told().timePlays = slow.told().loopPlays = -1;
	Page const page = slow.page();
	STRCMP_EQUAL("MAX", page.columns[0].text);
	STRCMP_EQUAL("FOR 1/8.", page.under[0].text.c_str());
	CHECK_EQUAL(1, page.columns[0].position);
	// So fast that not even 1/2 is long enough: the shortest there can be, at the left end
	Case fast;
	fast.delay();
	fast.told().timeLeast = fast.told().loopLeast = 12;
	fast.told().timeMost = fast.told().loopMost = 11;
	fast.told().timePlays = -2;
	fast.told().loopPlays = -3;
	Page const shortest = fast.page();
	for (int i = 0; i < 2; i++) {
		STRCMP_EQUAL("MIN", shortest.columns[size_t(i)].text);
		CHECK_EQUAL(0, shortest.columns[size_t(i)].position);
	}
	// 1/32 at 600 BPM: TIME plays 1/16, the first there is, and LOOP 1/32 itself, each at the left end of its own list
	Case between;
	between.delay().set({{Its::position, 0}, {Its::size, 0}});
	between.told().timeLeast = between.told().timePlays = 2;
	between.told().loopPlays = 0;
	Page const lists = between.page();
	STRCMP_EQUAL("1/16", lists.columns[0].text);
	STRCMP_EQUAL("FOR 1/32", lists.under[0].text.c_str());
	CHECK_EQUAL(0, lists.columns[0].position);
	DOUBLES_EQUAL(5 / 9.0, lists.columns[0].preset, 1e-9);
	STRCMP_EQUAL("1/32", lists.columns[1].text);
	DOUBLES_EQUAL(8 / 11.0, lists.columns[1].preset, 1e-9);
}

// Every value there can be is inside its column: nothing in the gap before the next, nor in the rows under it.
TEST(HazePageWords, EveryValueFitsItsColumn) {
	for (int mode = 0; mode < 2; mode++) {
		for (int i = 0; i < 8; i++) {
			hosted::haze::Range const range = hosted::haze::rangeOf(hosted::haze::Mode(mode), Its(i));
			for (int value = range.least; value <= range.most; value++) {
				Case c;
				c.told().mode = uint8_t(mode);
				c.told().positionMs = c.told().sizeMs = 982;
				c.told().toneHz = value < 50 ? 9999 : 9949;
				if (i < 2) {
					c.told().timePlays = c.told().loopPlays = int8_t(value);
				}
				c.set({{Its(i), value}});
				Drawn const drawn(c.page());
				CHECK_FALSE(drawn.lit(i * 120 + 118, 50, i < 7 ? 8 : 2, 84));
			}
		}
	}
}

TEST_GROUP(HazePageStrip){};

// Section 3: one box for what is held, the first that holds; FROZEN beside it, but where a readout is; and the words after
// the name, one thing, whole or not at all.
TEST(HazePageStrip, TheFirstThatHoldsIsSaid) {
	Case c;
	c.set({{Its::density, 9}}).frozen();
	c.hand.freezeEnds = true;
	auto const box = [&c] {
		Page const page = c.page();
		return page.box ? page.box->text : std::string();
	};
	STRCMP_EQUAL("LET GO: ENDS", box().c_str());
	CHECK_FALSE(c.page().frozen); // the box says it
	c.told().stepHeld = true;
	STRCMP_EQUAL("NOT PER STEP", box().c_str());
	CHECK_TRUE(c.page().frozen);
	c.hand.solo = true;
	STRCMP_EQUAL("SOLO A TRACK", box().c_str());
	c.hand.mute = true;
	STRCMP_EQUAL("MUTE A TRACK", box().c_str());
	c.hand.remove = true;
	STRCMP_EQUAL("TOUCH: RESET", box().c_str());
	c.set({{Its::density, 50}}); // nothing is changed
	STRCMP_EQUAL("MUTE A TRACK", box().c_str());
	// With a readout FROZEN gives way, not the box
	Case alarm = *caseOf("39");
	CHECK_TRUE(Drawn(alarm.page()).lit(516, 0, 60, 1));
	alarm.alarm = true;
	Drawn const both(alarm.page());
	CHECK_EQUAL(color::red, both.pixels[514]);
	CHECK_EQUAL(color::red, both.pixels[960 + 590]);
}

TEST(HazePageStrip, TheWordsAfterTheNameAreOneThingAndWhole) {
	struct Row {
		bool record, frozen, unsent, alarm;
		char const* said;
	};
	for (Row const& row : {Row{false, false, false, false, ""}, Row{true, false, false, false, "NO AUTO"},
	                       Row{true, false, true, false, "NO AUTO"}, Row{true, false, true, true, "NO AUTO"},
	                       Row{true, true, false, false, "NO AUTO"}, Row{true, true, false, true, ""},
	                       Row{false, false, true, false, "NO TRACK SENDS"}, Row{false, false, true, true, ""},
	                       Row{false, true, true, false, ""}}) {
		Case c;
		if (row.frozen) {
			c.frozen();
		}
		c.engine.status.device.recordOn = row.record;
		c.told().sends = !row.unsent;
		c.alarm = row.alarm;
		Page const page = c.page();
		STRCMP_EQUAL(row.said, page.said.text.c_str());
		Drawn const drawn(page);
		if (row.alarm) {
			CHECK_FALSE(drawn.lit(row.frozen ? 499 : 507, 0, row.frozen ? 13 : 5, 20)); // clear of the readout's box
		}
		else {
			CHECK_FALSE(drawn.lit(599, 0, 7, 20)); // and of the transport
		}
	}
}

// On the drums the strip says the kit and what it sends; a long name is cut, its number and the send are not.
TEST(HazePageStrip, OverTheDrumsItSaysTheKitAndItsSend) {
	Case c = *caseOf("17");
	STRCMP_EQUAL("TR-808: 12", c.page().said.text.c_str());
	device::cases::put(c.engine.status.tracks[0].name, "THE LONGEST KIT NAME 24");
	STRCMP_EQUAL("THE LONG24: 12", c.page().said.text.c_str());
	c.alarm = true;
	STRCMP_EQUAL("T24: 12", c.page().said.text.c_str());
	c.told().trackSends[0] = 0;
	STRCMP_EQUAL("TH: OFF", c.page().said.text.c_str());
	c.frozen();
	STRCMP_EQUAL("", c.page().said.text.c_str());
}

// Section 3: one line at most, and with it nothing else in its row.
TEST(HazePageStrip, TheLineUnderTheBarsHasItsRowAlone) {
	for (std::string_view const name : {"08", "31", "38"}) {
		Case c = *caseOf(name);
		c.told().timePlays = 5; // FOR would be there
		c.told().limited = true;
		Page const page = c.page();
		CHECK_FALSE(page.line.empty());
		CHECK_FALSE(Drawn(page).lit(0, 118, 150, 18));
	}
	Case drums = *caseOf("17"); // On the drums there is none
	drums.told().sends = false;
	STRCMP_EQUAL("", drums.page().line.c_str());
	// Frozen with nothing sent any more: it holds, and there is nothing to say
	Case holds;
	holds.frozen().told().sends = false;
	STRCMP_EQUAL("", holds.page().line.c_str());
}

// The kit's last button: as on the picture with sixteen, no page number with eight or fewer, and none for another track. A
// drum with no sound of its own has a key and no share.
TEST(HazePageStrip, TheDrumsKey) {
	Case c = *caseOf("17");
	STRCMP_EQUAL("DRUMS 1/2", c.page().drumsKey.c_str());
	c.hand.firstDrum = 8;
	c.told().shares[9] = 255;
	Page const second = c.page();
	STRCMP_EQUAL("DRUMS 2/2", second.drumsKey.c_str());
	STRCMP_EQUAL("SHARE", second.columns[0].name);
	STRCMP_EQUAL("", second.columns[1].name);
	Drawn const noSend(second); // NO SEND in the bar's place, and nothing else of a column
	CHECK_TRUE(noSend.lit(130, 93, 100, 14));
	CHECK_FALSE(noSend.lit(122, 49, 116, 44));
	STRCMP_EQUAL("HARD KICK", second.keys[1].name.c_str());
	c.hand.firstDrum = 0;
	c.engine.status.drums.count = c.engine.status.drums.listed = 8;
	STRCMP_EQUAL("DRUMS", c.page().drumsKey.c_str());
	CHECK_TRUE(c.page().drums);
	c.hand.hazeDrums = false;
	STRCMP_EQUAL("DRUMS", c.page().drumsKey.c_str());
	STRCMP_EQUAL("", Case().page().drumsKey.c_str());
}

// A step held: all dim, and they say no reason, a frozen delay's POSITION and the shares too.
TEST(HazePageStrip, AStepHeldDimsThemAll) {
	for (std::string_view const name : {"01", "06", "17", "18"}) {
		Case c = *caseOf(name);
		c.told().stepHeld = true;
		for (device::Control const& column : c.page().columns) {
			CHECK_TRUE(column.idle);
			STRCMP_EQUAL("", column.why);
		}
	}
}

// The menu's dock and a popup lie over it as over the other pages.
TEST(HazePageStrip, ADockAndAPopupLieOverIt) {
	Case c;
	c.engine.status.menu = true;
	Page const docked = c.page();
	CHECK_TRUE(docked.dock);
	CHECK_EQUAL(color::white, Drawn(docked).pixels[size_t(44) * 960 + 351]);
	// What stands in the row under the bars would be cut by it, and isn't drawn
	for (std::string_view const name : {"03", "08", "10", "11", "31", "32", "38"}) {
		Case under = *caseOf(name);
		under.engine.status.menu = true;
		Drawn const drawn(under.page());
		CHECK_FALSE(drawn.lit(0, 118, 351, 18));
		CHECK_FALSE(drawn.lit(609, 118, 351, 18));
	}
	c.engine.status.menu = false;
	c.engine.popup.kind = popup_text::Kind::popup;
	std::strcpy(c.engine.popup.text.data(), "Song saved");
	STRCMP_EQUAL("SONG SAVED", c.page().popup.c_str());
	CHECK_FALSE(Drawn(c.page()).lit(0, 72, 960, 8)); // no value sticks out under the banner
}

TEST_GROUP(HazePictures) {
	PushPictures pictures;
	std::unique_ptr<hdmi::EngineReadings> readings = std::make_unique<hdmi::EngineReadings>();
	std::array<uint8_t, 768> oled{};
	PushPictures::In in;
	double now = 100;
	void setup() override {
		readings->hasDashboard = readings->dashboard.statusRead = true;
		readings->dashboard.status = Case().engine.status;
		pictures.read(*readings, {}, 0, command_path::Param::volume, now);
	}
	/// What is shown after this, or nothing if it is the same as before.
	std::optional<std::vector<uint16_t>> shown() {
		now += 0.2;
		auto const picture = pictures.step(in, oled, now);
		return picture ? std::optional(std::vector<uint16_t>(picture->begin(), picture->end())) : std::nullopt;
	}
	static bool white(std::vector<uint16_t> const& p, int x, int y, int w, int h) {
		int n = 0;
		for (int row = y; row < y + h; row++) {
			for (int column = x; column < x + w; column++) {
				n += p[size_t(row) * 960 + column] == color::white;
			}
		}
		return n > w * h / 2; // a white box, with black words
	}
};

// Section 5: on every page, at once, though nothing has come from the engine; and what letting go does in its place, but where
// Master's box is.
TEST(HazePictures, FrozenIsSaidOnEveryPage) {
	for (bool const mix : {true, false}) {
		in.mix = mix;
		in.device = !mix;
		CHECK_TRUE(shown().has_value());
		CHECK_FALSE(shown().has_value());
		in.hand.frozen = true;
		auto const frozen = shown();
		CHECK_TRUE(frozen && white(*frozen, 722, 0, 116, 20) && !white(*frozen, 842, 0, 116, 20));
		in.hand.freezeEnds = true;
		auto const ends = shown();
		CHECK_TRUE(ends && white(*ends, 722, 0, 236, 20));
		in.master = {.touched = true, .volume = 64}; // the volume's box is over the bank
		auto const master = shown();
		CHECK_TRUE(master && *master != *ends);
		CHECK_EQUAL(color::black, (*master)[840]);
		CHECK_TRUE(white(*master, 722, 0, 116, 20));
		in.master = {};
		in.hand.frozen = in.hand.freezeEnds = false;
		CHECK_TRUE(shown().has_value());
	}
}

// Section 4: a step held while the sends are turned is said over FROZEN, what letting go of Convert does over that, and
// Master's box alone. Under VOLUME nothing of it.
TEST(HazePictures, AStepHeldOverTheSendsIsSaid) {
	readings->dashboard.status.haze.stepHeld = true;
	auto const read = [&](command_path::Param turns) { pictures.read(*readings, {}, 0, turns, now); };
	in.mix = true;
	in.hand.frozen = true;
	auto const volume = shown();
	CHECK_TRUE(volume && !white(*volume, 842, 0, 116, 20));
	read(command_path::Param::haze);
	auto const step = shown();
	CHECK_TRUE(step && white(*step, 722, 0, 236, 20));
	in.hand.freezeEnds = true;
	auto const ends = shown();
	CHECK_TRUE(ends && white(*ends, 722, 0, 236, 20));
	in.hand.freezeEnds = false;
	in.master = {.touched = true, .volume = 64};
	auto const master = shown();
	CHECK_TRUE(master && (*master)[840] == color::black);
	in.master = {};
	readings->dashboard.status.haze.stepHeld = false;
	readings->dashboard.status.device.recordOn = true;
	read(command_path::Param::haze);
	auto const record = shown();
	CHECK_TRUE(record && white(*record, 722, 0, 116, 20) && !white(*record, 842, 0, 116, 20));
	CHECK_EQUAL(color::amber, (*record)[size_t(3) * 960 + 956 - 82]); // the N of NO AUTO
}

TEST(HazePictures, FrozenIsSaidRoundTheOled) {
	auto const none = shown();
	CHECK_TRUE(none.has_value());
	in.hand.frozen = true;
	auto const frozen = shown();
	CHECK_TRUE(frozen && white(*frozen, 6, 121, 138, 18));
	in.hand.freezeEnds = true;
	auto const ends = shown();
	CHECK_TRUE(ends && white(*ends, 6, 121, 210, 18));
	// The OLED whole: gone with the keys' names, but with Mute held both are there
	oled[0] = 1;
	in.newOled = true;
	auto const whole = shown();
	CHECK_TRUE(whole && !white(*whole, 6, 121, 138, 18));
	in.hold.what = command_path::SwitchTrack::What::mute;
	auto const held = shown();
	CHECK_TRUE(held && white(*held, 6, 121, 138, 18));
}

// The load question and the start screen have the display to themselves; with no song the page says so.
TEST(HazePictures, NothingOfItOverTheQuestionTheStartOrNoSong) {
	in.mix = true;
	in.load.emplace();
	auto const question = shown();
	in.hand.frozen = true;
	CHECK_FALSE(shown().has_value());
	in.load.reset();
	in.start = "x";
	auto const start = shown();
	CHECK_TRUE(start && question);
	in.hand.frozen = false;
	CHECK_FALSE(shown().has_value());
	in = {};
	in.device = true;
	in.hand.haze = true;
	auto const page = shown();
	CHECK_TRUE(page && (*page)[size_t(44) * 960 + 4] == color::text);
	readings->dashboard.status = {};
	for (int i = 0; i < 2; i++) {
		now += 1;
		pictures.read(*readings, {}, 0, command_path::Param::volume, now);
	}
	auto const gone = shown();
	CHECK_TRUE(gone && (*gone)[size_t(44) * 960 + 4] == color::black);
}
