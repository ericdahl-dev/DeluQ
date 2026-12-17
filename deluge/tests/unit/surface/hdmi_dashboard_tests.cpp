// The HDMI kiosk's dashboard (hdmi_dashboard.h): where it goes on the screen, what it says, and which parts of the
// picture it touches.
#include "CppUTest/TestHarness.h"
#include "hdmi_dashboard.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace hdmi = surface::hdmi;
using engine_status::Kind;

namespace {
void setTrack(engine_status::Track& track, char const* name, Kind kind) {
	std::snprintf(track.name, sizeof track.name, "%s", name);
	track.kind = kind;
}

// An engine playing at bar 3, beat 2, with this many tracks, all silent.
hdmi::DashboardReadings playing(int tracks) {
	hdmi::DashboardReadings r;
	r.engine = {.engineRunning = true, .audioLoad = 5.2, .boardCpu = 29.4, .underruns = 0, .outputPeak = 1 << 29, .fps = 0};
	r.published = 1;
	auto& status = r.data.status;
	status.song = status.playing = true;
	std::snprintf(status.songName, sizeof status.songName, "Night Bus");
	setTrack(status.current, "TR-808", Kind::kit);
	status.bpm = 100;
	status.bar = 3;
	status.beat = 2;
	status.trackCount = tracks;
	for (int i = 0; i < std::min(tracks, engine_status::kMaxTracks); i++) {
		setTrack(status.tracks[i], ("T" + std::to_string(i + 1)).c_str(), Kind::synth);
	}
	return r;
}

struct Screen {
	static constexpr int width = 1920, height = 1080;
	std::vector<uint32_t> pixels = std::vector<uint32_t>(size_t(width) * height);
	hdmi::Page page = hdmi::pageFor(width, height);
	hdmi::Dashboard dashboard{page.dashboard};
	std::vector<hdmi::Rect> draw(hdmi::DashboardReadings const& readings) {
		return dashboard.draw(readings, pixels, width);
	}
	int count(uint32_t color) const { return int(std::count(pixels.begin(), pixels.end(), color)); }
};

bool inside(hdmi::Rect inner, hdmi::Rect outer) {
	return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.width <= outer.x + outer.width
	       && inner.y + inner.height <= outer.y + outer.height;
}
int area(std::vector<hdmi::Rect> const& rects) {
	int sum = 0;
	for (auto const& r : rects) {
		sum += r.width * r.height;
	}
	return sum;
}
} // namespace

TEST_GROUP(HdmiDashboard){};

// On the board's 1920x1080 the mirror keeps its size (twice the Push 2's 960x160), at the top, and the dashboard takes
// the rest of the screen under it, without overlapping.
TEST(HdmiDashboard, GoesUnderAMirrorOfTheSameSize) {
	auto const page = hdmi::pageFor(1920, 1080);
	CHECK_EQUAL(2, page.mirror.scale);
	CHECK_EQUAL(1920, page.mirror.frame.width);
	CHECK_EQUAL(320, page.mirror.frame.height);
	CHECK(page.mirror.frame.y < 10);
	CHECK_EQUAL(0, page.mirror.status.height);
	CHECK(page.dashboard.y >= page.mirror.frame.y + 320 + 2); // past the mirror's 2-pixel border
	CHECK_EQUAL(1920, page.dashboard.width);
	CHECK_EQUAL(1080, page.dashboard.y + page.dashboard.height);
}

// A screen too short for both shows the mirror and its status line, exactly as before there was a dashboard.
TEST(HdmiDashboard, AShortScreenKeepsTheMirrorAndItsStatusLine) {
	auto const page = hdmi::pageFor(1920, 600);
	auto const before = hdmi::layoutFor(1920, 600);
	CHECK_EQUAL(0, page.dashboard.height);
	CHECK(page.mirror.frame == before.frame);
	CHECK(page.mirror.status == before.status);
}

TEST(HdmiDashboard, TheTilesSayHowTheEngineIsDoing) {
	auto const tiles = hdmi::tilesFor(playing(2));
	CHECK((tiles[0] == hdmi::Tile{"BPM", "100.0", "INT CLOCK"}));
	CHECK((tiles[1] == hdmi::Tile{"BAR.BEAT", "3.2", "PLAYING"}));
	CHECK((tiles[2] == hdmi::Tile{"AUDIO LOAD", "5%", "OF REAL TIME"}));
	CHECK((tiles[3] == hdmi::Tile{"BOARD CPU", "29%", "ALL CORES"}));
	CHECK((tiles[4] == hdmi::Tile{"UNDERRUNS", "0", "SINCE START"}));
	CHECK((tiles[5] == hdmi::Tile{"OUTPUT", "-12", "DBFS PEAK"})); // 2^29 of 2^31: a quarter
}

TEST(HdmiDashboard, UnderrunsAndAClippedOutputAreAlerts) {
	auto readings = playing(2);
	readings.engine.underruns = 7;
	readings.engine.outputPeak = INT32_MAX;
	auto const tiles = hdmi::tilesFor(readings);
	CHECK((tiles[4] == hdmi::Tile{"UNDERRUNS", "7", "SINCE START", true}));
	CHECK((tiles[5] == hdmi::Tile{"OUTPUT", "0", "DBFS PEAK", true}));
}

TEST(HdmiDashboard, StoppedRecordingExternalClockAndSilence) {
	auto readings = playing(2);
	readings.data.status.externalClock = readings.data.status.recording = true;
	CHECK((hdmi::tilesFor(readings)[0] == hdmi::Tile{"BPM", "100.0", "EXT CLOCK"}));
	CHECK((hdmi::tilesFor(readings)[1] == hdmi::Tile{"BAR.BEAT", "3.2", "RECORDING"}));
	readings = playing(2);
	readings.data.status.playing = false;
	readings.data.status.bar = readings.data.status.beat = 0;
	readings.engine.outputPeak = 0;
	CHECK((hdmi::tilesFor(readings)[1] == hdmi::Tile{"BAR.BEAT", "--", "STOPPED"}));
	CHECK((hdmi::tilesFor(readings)[5] == hdmi::Tile{"OUTPUT", "-INF", "DBFS PEAK"}));
}

// With no engine there is nothing to say but that, and the board's own CPU.
TEST(HdmiDashboard, WithNoEngineOnlyTheBoardsCpuHasAValue) {
	auto readings = playing(2);
	readings.engine.engineRunning = false;
	STRCMP_EQUAL("ENGINE NOT RUNNING", hdmi::headingFor(readings).song.c_str());
	STRCMP_EQUAL("", hdmi::headingFor(readings).track.c_str());
	auto const tiles = hdmi::tilesFor(readings);
	for (int i = 0; i < hdmi::kTiles; i++) {
		STRCMP_EQUAL(i == 3 ? "29%" : "--", tiles[i].value.c_str());
		CHECK_FALSE(tiles[i].alert);
	}
}

// The heading: the song, and what kind of track was last worked on, said once.
TEST(HdmiDashboard, TheHeadingNamesTheSongAndTheCurrentTrack) {
	auto readings = playing(2);
	STRCMP_EQUAL("NIGHT BUS", hdmi::headingFor(readings).song.c_str());
	STRCMP_EQUAL("KIT TR-808", hdmi::headingFor(readings).track.c_str());
	setTrack(readings.data.status.current, "SYNTH 0", Kind::synth);
	STRCMP_EQUAL("SYNTH 0", hdmi::headingFor(readings).track.c_str());
	readings.data.status.songName[0] = '\0';
	STRCMP_EQUAL("UNSAVED SONG", hdmi::headingFor(readings).song.c_str());
}

// The meters run evenly in dB from -48 to +6: 0 dB is 48/54 of the way up.
TEST(HdmiDashboard, AMetersHeightIsItsLevelInDb) {
	CHECK_EQUAL(0, hdmi::meterHeight(0, 540));
	CHECK_EQUAL(480, hdmi::meterHeight(hdmi::kMixFullScale, 540));
	LONGS_EQUAL(420, hdmi::meterHeight(hdmi::kMixFullScale / 2, 540)); // -6.02 dB
	CHECK_EQUAL(540, hdmi::meterHeight(INT32_MAX, 540));
	CHECK_EQUAL(0, hdmi::meterHeight(hdmi::kMixFullScale / 1000, 540)); // -60 dB
}

// The first draw puts the page up, inside its own part of the screen; drawing the same again touches nothing.
TEST(HdmiDashboard, DrawsInItsOwnPartOfTheScreenAndOnlyWhatChanges) {
	Screen screen;
	auto const readings = playing(8);
	auto const first = screen.draw(readings);
	CHECK(!first.empty());
	for (auto const& rect : first) {
		CHECK(inside(rect, screen.page.dashboard));
	}
	for (int y = 0; y < screen.page.dashboard.y; y++) {
		for (int x = 0; x < Screen::width; x++) {
			CHECK_EQUAL(0, screen.pixels[size_t(y) * Screen::width + x]);
		}
	}
	CHECK(screen.count(hdmi::kTextColor) > 10000);
	CHECK(screen.draw(readings).empty());
}

// What draw() says it touched is all it touched: a kiosk that sends only those parts shows the whole picture.
TEST(HdmiDashboard, EveryPixelThatChangesIsInAPartItReturns) {
	Screen screen;
	std::vector<uint32_t> sent(screen.pixels.size());
	auto readings = playing(8);
	auto const step = [&] {
		for (auto const& r : screen.draw(readings)) {
			for (int y = r.y; y < r.y + r.height; y++) {
				std::copy_n(&screen.pixels[size_t(y) * Screen::width + r.x], r.width, &sent[size_t(y) * Screen::width + r.x]);
			}
		}
		CHECK(sent == screen.pixels);
	};
	step();
	readings.published++;
	readings.data.peaks[0] = hdmi::kMixFullScale;
	readings.data.peaks[7] = hdmi::kMixFullScale / 10;
	readings.data.status.beat = 3;
	step();
	readings.published++;
	readings.data.peaks[0] = 0;
	step();
	readings.published++;
	readings.data.status.trackCount = 3; // another song
	step();
	readings.engine.engineRunning = false;
	step();
}

// A new beat sends the position's value and nothing else: a few per cent of the dashboard.
TEST(HdmiDashboard, ANewBeatRedrawsOnlyThePosition) {
	Screen screen;
	auto readings = playing(8);
	screen.draw(readings);
	readings.data.status.beat = 3;
	auto const changed = screen.draw(readings);
	CHECK_EQUAL(1, changed.size());
	CHECK(area(changed) < screen.page.dashboard.width * screen.page.dashboard.height / 20);
}

// A meter jumps up to a louder level at once, and falls 2 dB with each publish (20 dB a second), however often the kiosk
// draws in between.
TEST(HdmiDashboard, AMeterRisesAtOnceAndFallsWithEachPublish) {
	Screen screen;
	auto readings = playing(1);
	screen.draw(readings);
	int const empty = screen.count(hdmi::kTextColor);
	readings.published++;
	readings.data.peaks[0] = hdmi::kMixFullScale / 2;
	screen.draw(readings);
	int const loud = screen.count(hdmi::kTextColor);
	CHECK(loud > empty);
	CHECK(screen.draw(readings).empty());
	readings.published++;
	readings.data.peaks[0] = 0;
	CHECK_EQUAL(1, screen.draw(readings).size());
	int const fallen = screen.count(hdmi::kTextColor);
	CHECK(fallen < loud);
	CHECK(fallen > empty + (loud - empty) * 3 / 4);
	CHECK(screen.draw(readings).empty());
	for (int i = 0; i < 30; i++) {
		readings.published++;
		screen.draw(readings);
	}
	CHECK_EQUAL(empty, screen.count(hdmi::kTextColor));
}

// Over full scale the top of the meter is red; at full scale nothing is.
TEST(HdmiDashboard, AMeterOverFullScaleIsRedAboveZeroDb) {
	Screen screen;
	auto readings = playing(1);
	readings.data.peaks[0] = hdmi::kMixFullScale;
	screen.draw(readings);
	CHECK_EQUAL(0, screen.count(hdmi::kAlertColor));
	readings.published++;
	readings.data.peaks[0] = hdmi::kMixFullScale * 3 / 2;
	screen.draw(readings);
	CHECK(screen.count(hdmi::kAlertColor) > 0);
}

// Every number of tracks a song can have fits on the screen, each with its meter; past 64 the first 64 show.
TEST(HdmiDashboard, AnyNumberOfTracksFits) {
	int previous = 0;
	for (int tracks : {0, 1, 2, 8, 16, 33, 64}) {
		Screen screen;
		for (auto const& rect : screen.draw(playing(tracks))) {
			CHECK(inside(rect, screen.page.dashboard));
		}
		auto readings = playing(tracks);
		readings.published++;
		std::fill(std::begin(readings.data.peaks), std::end(readings.data.peaks), hdmi::kMixFullScale / 4);
		int const bars = int(screen.draw(readings).size());
		CHECK_EQUAL(tracks, bars);
		CHECK(bars >= previous);
		previous = bars;
	}
	Screen screen;
	auto readings = playing(70);
	screen.draw(readings);
	readings.published++;
	std::fill(std::begin(readings.data.peaks), std::end(readings.data.peaks), hdmi::kMixFullScale);
	CHECK_EQUAL(64, screen.draw(readings).size());
}
