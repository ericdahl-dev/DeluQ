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
	r.engine = {
	    .engineRunning = true, .audioLoad = 5.2, .boardCpu = 29.4, .underruns = 0, .outputPeak = 1 << 29, .fps = 0};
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
	double now = 1000;
	std::vector<hdmi::Rect> draw(hdmi::DashboardReadings const& readings) {
		return dashboard.draw(readings, now, pixels, width);
	}
	int count(uint32_t color, hdmi::Rect in) const {
		int found = 0;
		for (int y = in.y; y < in.y + in.height; y++) {
			auto const row = pixels.begin() + y * width + in.x;
			found += int(std::count(row, row + in.width, color));
		}
		return found;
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
	CHECK((tiles[0] == hdmi::Tile{"BAR.BEAT", "3.2", ""}));
	CHECK((tiles[1] == hdmi::Tile{"BPM", "100.0", "INT CLOCK"}));
	CHECK((tiles[2] == hdmi::Tile{"", "LOAD 5%", "CPU 29%"}));
	CHECK((tiles[3] == hdmi::Tile{"UNDERRUNS", "0", "SINCE START"}));
	CHECK((tiles[4] == hdmi::Tile{"OUTPUT", "-12", "DBFS PEAK"})); // 2^29 of 2^31: a quarter
}

// Old underruns are a red number; new ones, and an output at full scale, a fault.
TEST(HdmiDashboard, UnderrunsAndAClippedOutputAreFaults) {
	auto readings = playing(2);
	readings.engine.underruns = 7;
	CHECK((hdmi::tilesFor(readings)[3] == hdmi::Tile{"UNDERRUNS", "7", "SINCE START", hdmi::Look::alert}));
	auto const tiles = hdmi::tilesFor(readings, {.underrun = true, .clip = true});
	CHECK((tiles[3] == hdmi::Tile{"UNDERRUNS", "7", "SINCE START", hdmi::Look::fault}));
	CHECK((tiles[4] == hdmi::Tile{"OUTPUT", "CLIP", "DBFS PEAK", hdmi::Look::fault}));
}

TEST(HdmiDashboard, StoppedRecordingExternalClockAndSilence) {
	auto readings = playing(2);
	readings.data.status.externalClock = readings.data.status.recording = true;
	CHECK((hdmi::tilesFor(readings)[0] == hdmi::Tile{"BAR.BEAT - RECORDING", "3.2", ""}));
	CHECK((hdmi::tilesFor(readings)[1] == hdmi::Tile{"BPM", "100.0", "EXT CLOCK"}));
	readings = playing(2);
	readings.data.status.playing = false;
	readings.data.status.bar = readings.data.status.beat = 0;
	readings.engine.outputPeak = 0;
	CHECK((hdmi::tilesFor(readings)[0] == hdmi::Tile{"BAR.BEAT", "STOPPED", ""}));
	CHECK((hdmi::tilesFor(readings)[4] == hdmi::Tile{"OUTPUT", "-INF", "DBFS PEAK"}));
}

// An underrun shows for 30 s after the last one. The count the kiosk starts with is old, and a lower one is another
// run of the engine's.
TEST(HdmiDashboard, AnUnderrunIsAFaultForThirtySeconds) {
	hdmi::FaultWatch watch;
	hdmi::Readings engine = playing(1).engine;
	engine.underruns = 4;
	CHECK_FALSE(watch.update(engine, 100).underrun);
	engine.underruns = 5;
	CHECK_TRUE(watch.update(engine, 110).underrun);
	CHECK_TRUE(watch.update(engine, 139).underrun);
	engine.underruns = 6;
	CHECK_TRUE(watch.update(engine, 139.5).underrun);
	CHECK_TRUE(watch.update(engine, 169).underrun);
	CHECK_FALSE(watch.update(engine, 170).underrun);
	engine.underruns = 7;
	CHECK_TRUE(watch.update(engine, 171).underrun);
	engine.underruns = 2; // another run
	CHECK_FALSE(watch.update(engine, 172).underrun);
	engine.underruns = 3;
	CHECK_TRUE(watch.update(engine, 173).underrun);
}

TEST(HdmiDashboard, AClipIsAFaultForTenSeconds) {
	hdmi::FaultWatch watch;
	hdmi::Readings engine = playing(1).engine;
	CHECK_FALSE(watch.update(engine, 100).clip);
	engine.outputPeak = INT32_MAX;
	CHECK_TRUE(watch.update(engine, 101).clip);
	CHECK_TRUE(watch.update(engine, 105).clip);
	engine.outputPeak = 1000;
	CHECK_TRUE(watch.update(engine, 114).clip);
	CHECK_FALSE(watch.update(engine, 115.5).clip);
}

// A fault fills its tile, with 8 pixels black between two, and goes without a trace.
TEST(HdmiDashboard, AFaultFillsItsTile) {
	Screen screen;
	auto readings = playing(2);
	screen.draw(readings);
	auto const before = screen.pixels;
	readings.engine.underruns = 1;
	readings.engine.outputPeak = INT32_MAX;
	screen.now += 1;
	auto const changed = screen.draw(readings);
	LONGS_EQUAL(2, changed.size());
	LONGS_EQUAL(8, changed[1].x - (changed[0].x + changed[0].width));
	for (auto const& tile : changed) {
		CHECK(tile.x >= 1280);
		CHECK(screen.count(hdmi::kAlertColor, tile) > tile.width * tile.height * 3 / 4);
		LONGS_EQUAL(0, screen.count(hdmi::kTextColor, tile));
		CHECK(screen.count(0, tile) > 1000); // its text
	}
	readings.engine.outputPeak = 1 << 29;
	screen.now += 31;
	screen.draw(readings);
	LONGS_EQUAL(0, screen.count(hdmi::kAlertColor, changed[1]));
	int const number = screen.count(hdmi::kAlertColor, changed[0]);
	CHECK(number > 0);
	CHECK(number < changed[0].width * changed[0].height / 10);
	readings.engine.underruns = 0;
	screen.draw(readings);
	CHECK(before == screen.pixels);
}

// With no engine there is nothing to say but that, and the board's own CPU.
TEST(HdmiDashboard, WithNoEngineOnlyTheBoardsCpuHasAValue) {
	auto readings = playing(2);
	readings.engine.engineRunning = false;
	auto const tiles = hdmi::tilesFor(readings);
	for (int i = 0; i < hdmi::kTiles; i++) {
		CHECK((tiles[i] == (i == 2 ? hdmi::Tile{"", "", "CPU 29%"} : hdmi::Tile{})));
	}
}

// For 20 s with no engine it is starting; after that, a red band says it isn't running. With the engine back the page
// is as if it had never gone.
TEST(HdmiDashboard, AnEngineGoneIsStartingAndThenNotRunning) {
	Screen screen;
	auto readings = playing(4);
	screen.draw(readings);
	auto const before = screen.pixels;
	hdmi::Rect const band{0, screen.page.dashboard.y, Screen::width, 100};
	hdmi::Rect const meters{0, 700, Screen::width, 380};
	readings.engine.engineRunning = false;
	screen.draw(readings);
	screen.now += 19;
	screen.draw(readings);
	LONGS_EQUAL(0, screen.count(hdmi::kAlertColor));
	CHECK(screen.count(hdmi::kTextColor, band) > 10000);
	LONGS_EQUAL(meters.width * meters.height, screen.count(0, meters));
	screen.now += 1.5;
	LONGS_EQUAL(1, screen.draw(readings).size());
	CHECK(screen.count(hdmi::kAlertColor, band) > band.width * band.height * 3 / 4);
	LONGS_EQUAL(0, screen.count(hdmi::kTextColor, band));
	readings.engine.engineRunning = true;
	screen.now += 1;
	screen.draw(readings);
	CHECK(before == screen.pixels);
	readings.engine.engineRunning = false; // gone again: starting again
	screen.draw(readings);
	LONGS_EQUAL(0, screen.count(hdmi::kAlertColor));
}

// The mirror shows each frame once, nothing while there is no engine, and the next engine's first frame even if its
// number is the last one's.
TEST(HdmiDashboard, TheMirrorGoesWithTheEngineAndComesBackWithIt) {
	hdmi::MirrorWatch watch;
	CHECK_FALSE(watch.clears(false));
	CHECK_FALSE(watch.wants(false, 5)); // a dead engine's, from before the kiosk started
	CHECK_FALSE(watch.wants(true, 0));
	CHECK_TRUE(watch.wants(true, 5));
	CHECK_TRUE(watch.wants(true, 5)); // until it is shown
	watch.shown(5);
	CHECK_FALSE(watch.wants(true, 5));
	CHECK_FALSE(watch.clears(true));
	CHECK_TRUE(watch.clears(false));
	CHECK_FALSE(watch.clears(false));
	CHECK_TRUE(watch.wants(true, 5));
}

// A MIDI or CV track makes no sound here: a black column that says which, not an empty meter, which a silent track has.
TEST(HdmiDashboard, MidiAndCvTracksHaveNoMeter) {
	Screen screen;
	auto readings = playing(3);
	setTrack(readings.data.status.tracks[1], "MIDI 3", Kind::midi);
	screen.draw(readings);
	constexpr int column = 288; // as wide as a column gets
	hdmi::Rect const silent{100, 620, 200, 400};
	hdmi::Rect const midi{100 + column, 620, 200, 400};
	CHECK(screen.count(hdmi::kLineColor, silent) > silent.width * silent.height * 3 / 4);
	LONGS_EQUAL(0, screen.count(hdmi::kLineColor, midi));
	CHECK(screen.count(hdmi::kTextColor, midi) > 0);
	LONGS_EQUAL(silent.width * 4, screen.count(hdmi::kTextColor, {silent.x, 1024, silent.width, 4}));

	setTrack(readings.data.status.tracks[1], "T2", Kind::synth); // and it can become another kind
	screen.draw(readings);
	Screen fresh;
	fresh.draw(readings);
	CHECK(screen.pixels == fresh.pixels);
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
				size_t const at = size_t(y) * Screen::width + r.x;
				std::copy_n(&screen.pixels[at], r.width, &sent[at]);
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
	readings.engine.underruns++;
	step();
	readings.engine.engineRunning = false;
	step();
	screen.now += 25;
	step();
	readings.engine.engineRunning = true;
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

// A meter jumps up to a louder level at once, and falls 2 dB with each publish (20 dB a second), however often the
// kiosk draws in between.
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
	}
	Screen screen;
	auto readings = playing(70);
	screen.draw(readings);
	readings.published++;
	std::fill(std::begin(readings.data.peaks), std::end(readings.data.peaks), hdmi::kMixFullScale);
	CHECK_EQUAL(64, screen.draw(readings).size());
}

// Another name under one meter redraws that name: not the meters, which go on where they stood.
TEST(HdmiDashboard, RenamingATrackRedrawsOnlyItsName) {
	Screen screen;
	auto readings = playing(8);
	std::fill_n(readings.data.peaks, 8, hdmi::kMixFullScale / 2);
	screen.draw(readings);
	setTrack(readings.data.status.tracks[2], "PAD", Kind::synth);
	auto const before = screen.pixels;
	auto const changed = screen.draw(readings);
	CHECK_EQUAL(1, changed.size());
	CHECK(changed[0].height < 40);
	CHECK(changed[0].width <= Screen::width / 8);
	CHECK(before != screen.pixels);
}

// A track added makes room by laying the meters out again: one part, the whole of them, with the tracks that were
// there standing where they stood.
TEST(HdmiDashboard, AddingATrackKeepsTheOthersLevels) {
	Screen screen;
	auto readings = playing(2);
	readings.data.peaks[0] = readings.data.peaks[1] = hdmi::kMixFullScale / 2;
	screen.draw(readings);
	readings = playing(3); // the new track first, as the firmware adds one
	setTrack(readings.data.status.tracks[0], "NEW", Kind::kit);
	setTrack(readings.data.status.tracks[1], "T1", Kind::synth);
	setTrack(readings.data.status.tracks[2], "T2", Kind::synth);
	readings.published = 2; // silent now: the two old meters have fallen 2 dB
	CHECK_EQUAL(1, screen.draw(readings).size());

	Screen fresh;
	auto same = readings;
	same.published = 1;
	same.data.peaks[1] = same.data.peaks[2] = int32_t(hdmi::kMixFullScale / 2 * 0.794328); // 2 dB down
	fresh.draw(same);
	int differing = 0;
	for (size_t i = 0; i < screen.pixels.size(); i++) {
		differing += screen.pixels[i] != fresh.pixels[i];
	}
	CHECK(differing <= 2 * 2 * 700); // a row or two of two meters, from rounding
}

// The picture built up draw by draw, meters falling, names and tracks changing, is what one draw of the last state
// makes.
TEST(HdmiDashboard, ThePictureBuiltUpIsTheOneDrawnAtOnce) {
	Screen screen;
	auto readings = playing(8);
	for (int step = 0; step < 60; step++) {
		readings.published++;
		for (int i = 0; i < 8; i++) {
			readings.data.peaks[i] = step < 20 ? hdmi::kMixFullScale / 100 * ((step * 37 + i * 53) % 160) : 0;
		}
		if (step == 10) {
			setTrack(readings.data.status.tracks[4], "A MUCH LONGER NAME 7", Kind::synth); // smaller text for all
		}
		if (step == 15) {
			setTrack(readings.data.status.tracks[4], "T5", Kind::synth);
			readings.data.status.trackCount = 7;
		}
		screen.draw(readings);
	}
	Screen fresh;
	fresh.draw(readings); // silent: every meter has fallen to nothing
	CHECK(screen.pixels == fresh.pixels);
}

// Counting in, the engine's clock runs but the song hasn't started: no position yet.
TEST(HdmiDashboard, ACountInHasNoPosition) {
	auto readings = playing(2);
	readings.data.status.countIn = true;
	readings.data.status.recording = true;
	CHECK((hdmi::tilesFor(readings)[0] == hdmi::Tile{"BAR.BEAT - RECORDING", "COUNT", ""}));
}

// Two long names that differ only in the number at their end stay apart, under the meters and in the heading.
TEST(HdmiDashboard, LongNamesKeepTheNumberAtTheirEnd) {
	auto const drawn = [](char const* name) {
		Screen screen;
		auto readings = playing(16);
		setTrack(readings.data.status.tracks[0], name, Kind::synth);
		screen.draw(readings);
		return screen.pixels;
	};
	CHECK(drawn("Analog Strings 1") != drawn("Analog Strings 2"));
	CHECK(drawn("Analog Strings 1") == drawn("Analog Strings 1"));
}

// A name the font can't draw at all would leave a meter with nothing under it: its number instead.
TEST(HdmiDashboard, ANameWithNothingToDrawIsTheTracksNumber) {
	auto const drawn = [](char const* name) {
		Screen screen;
		auto readings = playing(4);
		setTrack(readings.data.status.tracks[2], name, Kind::synth);
		screen.draw(readings);
		return screen.pixels;
	};
	CHECK(drawn("\xE3\x83\x89") == drawn("3"));
	auto readings = playing(4);
	setTrack(readings.data.status.current, "\xE3\x83\x89", Kind::synth);
	STRCMP_EQUAL("SYNTH", hdmi::headingFor(readings).track.c_str());
}
