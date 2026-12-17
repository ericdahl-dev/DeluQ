// The HDMI mirror's shared memory (hdmi_shared.h): the display seam's HDMI adapter writes, the kiosk reads. Here the
// memory is ordinary memory; on the board it is a mapped file both processes see.
#include "CppUTest/TestHarness.h"
#include "hdmi_shared.h"
#include "surface_core.h"
#include <array>
#include <memory>

namespace hdmi = surface::hdmi;

namespace {
std::unique_ptr<hdmi::SharedMirror> zeroedMemory() {
	return std::make_unique<hdmi::SharedMirror>(); // value-initialized: all zero, as a new file is
}
} // namespace

TEST_GROUP(HdmiSharedMirror){};

// A frame the surface link makes from an OLED image with its top-left pixel lit reaches the kiosk as pixels: the 3x3
// white block at (288, 8) (framePixels()), counted as the first frame.
TEST(HdmiSharedMirror, AFrameShownReachesTheReaderAsPixels) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory, [] { return hdmi::EngineLevels{}; });
	std::array<uint8_t, 768> image{};
	image[0] = 1;

	publisher.show(surface::displayFrame(image), 10.0);

	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	CHECK_EQUAL(1, snapshot.frames);
	CHECK_EQUAL(960 * 160, snapshot.pixels.size());
	CHECK_EQUAL(0xFFFF, snapshot.pixels[8 * 960 + 288]);
	CHECK_EQUAL(0x0000, snapshot.pixels[8 * 960 + 291]);
}

// Ticks publish the engine's levels and a heartbeat at most every 0.25 s: the levels are asked for only then, so each
// peak, and the audio routine's load, covers the time since the last publish. The first tick publishes at once, with no
// load yet (there's no earlier publish to measure from).
TEST(HdmiSharedMirror, TicksPublishLevelsAndAHeartbeatEveryQuarterSecond) {
	auto memory = zeroedMemory();
	int asked = 0;
	hdmi::MirrorPublisher publisher(*memory, [&] {
		asked++;
		return hdmi::EngineLevels{.underruns = uint64_t(asked), .outputPeak = 1000 * asked, .audioSeconds = 0.0125 * asked};
	});

	publisher.tick(10.0);
	publisher.tick(10.1);
	publisher.tick(10.2);
	hdmi::MirrorSnapshot first;
	CHECK(hdmi::readMirror(*memory, first));
	publisher.tick(10.25);
	hdmi::MirrorSnapshot second;
	CHECK(hdmi::readMirror(*memory, second));

	CHECK_EQUAL(2, asked);
	DOUBLES_EQUAL(10.0, first.heartbeat, 1e-9);
	CHECK_EQUAL(1, first.underruns);
	CHECK_EQUAL(1000, first.outputPeak);
	DOUBLES_EQUAL(0, first.audioLoad, 1e-9);
	DOUBLES_EQUAL(10.25, second.heartbeat, 1e-9);
	CHECK_EQUAL(2, second.underruns);
	CHECK_EQUAL(2000, second.outputPeak);
	DOUBLES_EQUAL(5, second.audioLoad, 1e-9); // 12.5 ms in the audio routine over the 0.25 s since the first publish
}

// Memory no engine has set up (a new, zeroed file) reads as nothing; so does memory caught mid-write (an odd sequence).
TEST(HdmiSharedMirror, NothingIsReadBeforeSetUpOrMidWrite) {
	auto memory = zeroedMemory();
	hdmi::MirrorSnapshot snapshot;
	CHECK_FALSE(hdmi::readMirror(*memory, snapshot));
	hdmi::MirrorPublisher publisher(*memory, [] { return hdmi::EngineLevels{}; });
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
	hdmi::MirrorPublisher publisher(*memory, [] { return hdmi::EngineLevels{.underruns = 0, .outputPeak = 5}; });
	publisher.tick(1.0);
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	CHECK_EQUAL(5, snapshot.outputPeak);
}

// A read that fails (caught mid-write) leaves the snapshot as the last good read left it, so the kiosk goes on
// showing that.
TEST(HdmiSharedMirror, AFailedReadLeavesTheLastGoodSnapshot) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory, [] { return hdmi::EngineLevels{.underruns = 4, .outputPeak = 9}; });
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
	hdmi::MirrorPublisher publisher(*memory, [] { return hdmi::EngineLevels{}; });
	std::array<uint8_t, 768> image{};
	image[0] = 1;
	publisher.show(surface::displayFrame(image), 1.0);
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::skip));
	CHECK_EQUAL(1, snapshot.frames);
	CHECK(snapshot.pixels.empty());
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::copy));
	CHECK_EQUAL(0xFFFF, snapshot.pixels[8 * 960 + 288]);
}

// The dashboard's data goes out ten times a second, apart from the levels and the heartbeat, which stay at four: each
// publish asks the source once, so a track's peak covers the time since the last one. What the source leaves alone
// stays as it was.
TEST(HdmiSharedMirror, TheDashboardsDataIsPublishedTenTimesASecond) {
	auto memory = zeroedMemory();
	int asked = 0;
	hdmi::MirrorPublisher publisher(*memory, [] { return hdmi::EngineLevels{}; }, [&](hdmi::DashboardData& data) {
		asked++;
		if (asked == 1) {
			data.status.bpm = 120;
		}
		data.peaks[3] = 100 * asked;
	});
	hdmi::MirrorSnapshot snapshot;
	publisher.tick(10.0);
	publisher.tick(10.05);
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::skip));
	CHECK_EQUAL(1, snapshot.dashboards);
	CHECK_EQUAL(100, snapshot.dashboard.peaks[3]);
	publisher.tick(10.101);
	CHECK(hdmi::readMirror(*memory, snapshot, hdmi::Pixels::skip));
	CHECK_EQUAL(2, asked);
	CHECK_EQUAL(2, snapshot.dashboards);
	CHECK_EQUAL(200, snapshot.dashboard.peaks[3]);
	DOUBLES_EQUAL(120, snapshot.dashboard.status.bpm, 1e-6);
	DOUBLES_EQUAL(10.0, snapshot.heartbeat, 1e-9); // the levels' own quarter second isn't up
}

// Memory another version of the engine set up isn't read: version 1's magic was "DQM1".
TEST(HdmiSharedMirror, AnotherVersionsMemoryIsntRead) {
	auto memory = zeroedMemory();
	hdmi::MirrorPublisher publisher(*memory, [] { return hdmi::EngineLevels{}; });
	publisher.tick(1.0);
	hdmi::MirrorSnapshot snapshot;
	CHECK(hdmi::readMirror(*memory, snapshot));
	memory->magic = 0x44514D31;
	CHECK_FALSE(hdmi::readMirror(*memory, snapshot));
}
