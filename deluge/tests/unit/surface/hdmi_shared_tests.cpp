// The HDMI mirror's shared memory (hdmi_shared.h): the display seam's HDMI adapter writes, the kiosk reads. Here the
// memory is ordinary memory; on the board it is a mapped file both processes see.
#include "CppUTest/TestHarness.h"
#include "display_pin.h"
#include "hdmi_shared.h"
#include "surface_core.h"
#include <array>
#include <cstring>
#include <memory>
#include <vector>

namespace hdmi = surface::hdmi;

namespace {
std::unique_ptr<hdmi::SharedMirror> zeroedMemory() {
	return std::make_unique<hdmi::SharedMirror>(); // value-initialized: all zero, as a new file is
}
} // namespace

TEST_GROUP(HdmiSharedMirror){};

// A frame the surface link makes from an OLED image with its top-left pixel lit reaches the kiosk as pixels: the 3x3
// white block at (288, 8) (the 128x48 OLED at 3x, centered), counted as the first frame.
TEST(HdmiSharedMirror, AFrameShownReachesTheReaderAsPixels) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	std::array<uint8_t, 768> image{};
	image[0] = 1;

	publisher.show(display_pin::OledPicture(image));

	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	CHECK_EQUAL(1, snapshot.frames);
	CHECK_EQUAL(960 * 160, snapshot.pixels.size());
	CHECK_EQUAL(0xFFFF, snapshot.pixels[8 * 960 + 288]);
	CHECK_EQUAL(0x0000, snapshot.pixels[8 * 960 + 291]);
}

// Ticks publish the engine's levels and a heartbeat at most every 0.25 s: the readings given since the last publish,
// the output's loudest peak and the audio load over their time. The first tick publishes at once, with nothing yet.
TEST(HdmiSharedMirror, TicksPublishLevelsAndAHeartbeatEveryQuarterSecond) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	publisher.tick(10.0);
	hdmi::MirrorSnapshot first;
	CHECK(hdmi::readMirror(*memory, first));
	publisher.readings({.underruns = 1, .outputPeak = 3000, .audioSeconds = 0.005, .seconds = 0.1});
	publisher.tick(10.1);
	publisher.readings({.underruns = 2, .outputPeak = 1000, .audioSeconds = 0.0075, .seconds = 0.15});
	publisher.tick(10.2);
	hdmi::MirrorSnapshot early;
	CHECK(hdmi::readMirror(*memory, early));
	publisher.tick(10.25);
	hdmi::MirrorSnapshot second;
	CHECK(hdmi::readMirror(*memory, second));

	DOUBLES_EQUAL(10.0, first.heartbeat, 1e-9);
	CHECK_EQUAL(0, first.outputPeak);
	DOUBLES_EQUAL(0, first.audioLoad, 1e-9);
	DOUBLES_EQUAL(10.0, early.heartbeat, 1e-9);
	DOUBLES_EQUAL(10.25, second.heartbeat, 1e-9);
	CHECK_EQUAL(2, second.underruns);
	CHECK_EQUAL(3000, second.outputPeak);
	DOUBLES_EQUAL(5, second.audioLoad, 1e-9); // 12.5 ms in the audio routine over 0.25 s
}

// Memory no engine has set up (a new, zeroed file) reads as nothing; so does memory caught mid-write (an odd sequence).
TEST(HdmiSharedMirror, NothingIsReadBeforeSetUpOrMidWrite) {
	auto memory = zeroedMemory();
	hdmi::MirrorSnapshot snapshot;
	CHECK_FALSE(hdmi::readMirror(*memory, snapshot));
	hdmi::MirrorPublisher publisher(*memory);
	CHECK(hdmi::readMirror(*memory, snapshot));
	memory->sequence.fetch_add(1);
	CHECK_FALSE(hdmi::readMirror(*memory, snapshot));
}

// The engine counts as running while its heartbeat is under 2 s old: it publishes every 0.25 s, so 2 s without one
// means it has stopped (or never published).
TEST(HdmiSharedMirror, TheEngineIsRunningWhileItsHeartbeatIsUnderTwoSecondsOld) {
	hdmi::MirrorSnapshot snapshot;
	snapshot.heartbeat = 100.0;
	CHECK(hdmi::engineRunning(snapshot, 101.9));
	CHECK_FALSE(hdmi::engineRunning(snapshot, 102.1));
	snapshot.heartbeat = 0;
	CHECK_FALSE(hdmi::engineRunning(snapshot, 1.0));
}

// An engine killed mid-write leaves the sequence odd in the file, which outlives it. The next engine's publisher starts
// from an even sequence again, so what it publishes reads.
TEST(HdmiSharedMirror, AnEngineKilledMidWriteDoesntSpoilTheNextOnesPublishing) {
	auto memory = zeroedMemory();
	memory->sequence.store(7); // the last engine died while writing
	hdmi::MirrorPublisher publisher(*memory);
	publisher.readings({.underruns = 0, .outputPeak = 5});
	publisher.tick(1.0);
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	CHECK_EQUAL(5, snapshot.outputPeak);
}

// A read that fails (caught mid-write) leaves the snapshot as the last good read left it, so the kiosk goes on
// showing that.
TEST(HdmiSharedMirror, AFailedReadLeavesTheLastGoodSnapshot) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	publisher.readings({.underruns = 4, .outputPeak = 9});
	publisher.tick(1.0);
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	memory->sequence.fetch_add(1); // a write begins
	memory->underruns = 99;        // and is half done
	CHECK_FALSE(hdmi::readMirror(*memory, snapshot));
	CHECK_EQUAL(4, snapshot.underruns);
	CHECK_EQUAL(9, snapshot.outputPeak);
	DOUBLES_EQUAL(1.0, snapshot.heartbeat, 1e-9);
}

// Without pixels, a read takes only the figures (and the frame count, to tell a new frame by), leaving the snapshot's
// pixels as they were: the kiosk reads 30 times a second but copies a frame only when there is a new one.
TEST(HdmiSharedMirror, AReadWithoutPixelsTakesOnlyTheFigures) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	std::array<uint8_t, 768> image{};
	image[0] = 1;
	publisher.show(display_pin::OledPicture(image));
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::skip));
	CHECK_EQUAL(1, snapshot.frames);
	CHECK(snapshot.pixels.empty());
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::copy));
	CHECK_EQUAL(0xFFFF, snapshot.pixels[8 * 960 + 288]);
}

// The dashboard's data goes out with each readings given (ten times a second, EngineFeed), apart from the levels and
// the heartbeat, which stay at four. Readings without a dashboard publish none.
TEST(HdmiSharedMirror, TheDashboardsDataIsPublishedWithEachReadings) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	hdmi::MirrorSnapshot snapshot;
	publisher.tick(10.0);
	publisher.readings({});
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::skip));
	CHECK_EQUAL(0, snapshot.dashboards);
	hdmi::EngineReadings readings{.hasDashboard = true};
	readings.dashboard.status.bpm = 120;
	readings.dashboard.peaks[3] = 100;
	publisher.readings(readings);
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::skip));
	CHECK_EQUAL(1, snapshot.dashboards);
	CHECK_EQUAL(100, snapshot.dashboard.peaks[3]);
	DOUBLES_EQUAL(120, snapshot.dashboard.status.bpm, 1e-6);
	readings.dashboard.peaks[3] = 200;
	publisher.readings(readings);
	publisher.tick(10.1);
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::skip));
	CHECK_EQUAL(2, snapshot.dashboards);
	CHECK_EQUAL(200, snapshot.dashboard.peaks[3]);
	DOUBLES_EQUAL(10.0, snapshot.heartbeat, 1e-9); // the levels' own quarter second isn't up
}

// A picture (the Mix page's, red on top) reaches the kiosk in the Push's own order, as a frame's pixels do.
TEST(HdmiSharedMirror, APictureReachesTheReaderInThePushsOrder) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	std::vector<uint16_t> picture(960 * 160);
	picture[5] = 0xF800;
	publisher.show(std::span<uint16_t const, 960 * 160>(picture.data(), picture.size()));
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	CHECK_EQUAL(1, snapshot.frames);
	CHECK_EQUAL(0x001F, snapshot.pixels[5]);
}

// Memory another version of the engine set up isn't read: version 1's magic was "DQM1".
TEST(HdmiSharedMirror, AnotherVersionsMemoryIsntRead) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	publisher.tick(1.0);
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	memory->magic = 0x44514D31;
	CHECK_FALSE(hdmi::readMirror(*memory, snapshot));
}

// A publish with no readings since the last one keeps the underruns' count: a 0 would read as a new run, and the next
// count as fresh underruns.
TEST(HdmiSharedMirror, APublishWithNoReadingsKeepsTheUnderrunsCount) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	publisher.readings({.underruns = 7, .outputPeak = 9});
	publisher.tick(1.0);
	publisher.tick(1.25);
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	CHECK_EQUAL(7, snapshot.underruns);
	CHECK_EQUAL(0, snapshot.outputPeak);
}

// Version 4 (HDMI screen design, section 14): the firmware's popup rides with the dashboard's data, so the kiosk can
// draw its banner. What the publisher is given reaches the reader whole.
TEST(HdmiSharedMirror, ThePopupReachesTheReaderWithTheDashboard) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	hdmi::EngineReadings readings{.hasDashboard = true};
	readings.dashboard.popup.kind = popup_text::Kind::notification;
	readings.dashboard.popup.changes = 7;
	std::strcpy(readings.dashboard.popup.text.data(), "Filter freq: 32");
	publisher.readings(readings);
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::skip));
	CHECK(popup_text::Kind::notification == snapshot.dashboard.popup.kind);
	CHECK_EQUAL(7, snapshot.dashboard.popup.changes);
	STRCMP_EQUAL("Filter freq: 32", snapshot.dashboard.popup.text.data());
}

// An older version's memory (version 11's, with no Record in the Device page's status) isn't read by a version 12 kiosk:
// its magic was "DQM;", and the file has another name.
TEST(HdmiSharedMirror, AnOlderVersionsMemoryIsntRead) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory);
	CHECK(hdmi::readMirror(*memory, *std::make_unique<hdmi::MirrorSnapshot>()));
	memory->magic = 0x44514D3B;
	hdmi::MirrorSnapshot snapshot;
	CHECK_FALSE(hdmi::readMirror(*memory, snapshot));
	CHECK_EQUAL(0x44514D3Cu, hdmi::SharedMirror::kMagic);
}

// Readings added up keep the later popup, as they keep the later state: the publisher shows what is up now.
TEST(HdmiSharedMirror, AddedReadingsKeepTheLaterPopup) {
	hdmi::EngineReadings earlier{.hasDashboard = true};
	earlier.dashboard.popup.kind = popup_text::Kind::popup;
	std::strcpy(earlier.dashboard.popup.text.data(), "Saving");
	hdmi::EngineReadings later{.hasDashboard = true};
	later.dashboard.popup.kind = popup_text::Kind::none;
	earlier.add(later);
	CHECK(popup_text::Kind::none == earlier.dashboard.popup.kind);
	STRCMP_EQUAL("", earlier.dashboard.popup.text.data());
}
