// The WAV take (wav_take.h) against a stand-in recorder: the states, banners, Setup LED and tag of
// docs/ux/master-record.md, checked against that doc's literals (sections 3 and 4).
#include "CppUTest/TestHarness.h"
#include "wav_take.h"
#include <vector>

namespace {
using namespace surface::take;

class FakeRecorder : public Control {
public:
	bool canCreate = true;
	Error refusal = Error::cantCreate;
	Status now{};
	int starts = 0, stops = 0;
	bool start() override {
		starts++;
		if (!canCreate) {
			now = {.stopped = refusal};
			return false;
		}
		now = {.recording = true};
		return true;
	}
	/// Whether a stop asked for is finished at once (the writer done by the take's next look), or left to the test.
	bool finishesAtOnce = true;
	void stop() override {
		stops++;
		if (finishesAtOnce) {
			now.recording = false;
		}
	}
	Status status() override { return now; }
	std::string name() override { return "DELUQ-20261221-213405.WAV"; }
};

constexpr uint64_t kSecond = 44100;
} // namespace

TEST_GROUP(WavTake){};

TEST(WavTake, ElapsedIsMinutesThenHours) {
	STRCMP_EQUAL("0:00", elapsed(0).c_str());
	STRCMP_EQUAL("0:00", elapsed(kSecond - 1).c_str());
	STRCMP_EQUAL("0:07", elapsed(7 * kSecond).c_str());
	STRCMP_EQUAL("12:34", elapsed((12 * 60 + 34) * kSecond).c_str());
	STRCMP_EQUAL("59:59", elapsed(3599 * kSecond).c_str());
	STRCMP_EQUAL("1:00:00", elapsed(3600 * kSecond).c_str());
	STRCMP_EQUAL("1:02:34", elapsed((3600 + 154) * kSecond).c_str());
	STRCMP_EQUAL("10:00:00", elapsed(36000 * kSecond).c_str());
}

// Section 3.1: idle, the combo, recording with its start banner; the combo again a second later stops and saves.
TEST(WavTake, AWholeTake) {
	FakeRecorder recorder;
	std::vector<std::string> lines;
	Take take(recorder, [&](std::string const& line) { lines.push_back(line); });
	CHECK(State::idle == take.view().state);
	take.combo(10.0);
	CHECK(State::recording == take.view().state);
	STRCMP_EQUAL("DELUQ-20261221-213405", take.view().stem.c_str());
	STRCMP_EQUAL("WAV STARTED: DELUQ-20261221-213405.WAV", take.banner(10.5).c_str());
	STRCMP_EQUAL("", take.banner(11.6).c_str()); // 1.5 s
	recorder.now.frames = 12 * 60 * kSecond + 34 * kSecond;
	take.update(11.0);
	STRCMP_EQUAL("12:34", elapsed(take.view().frames).c_str());
	take.combo(12.0);
	CHECK(State::stopping == take.view().state); // WAV SAVING, until the writer has finished the file
	LONGS_EQUAL(1, recorder.stops);
	take.update(12.1);
	CHECK(State::idle == take.view().state);
	STRCMP_EQUAL("WAV SAVED: DELUQ-20261221-213405.WAV 12:34", take.banner(15.0).c_str()); // 3 s
	STRCMP_EQUAL("", take.banner(15.2).c_str());
	CHECK((lines == std::vector<std::string>{"master record: start", "master record: stop"}));
}

// Under a second after the start the combo is ignored, with its banner.
TEST(WavTake, TheComboTooSoonIsIgnored) {
	FakeRecorder recorder;
	std::vector<std::string> lines;
	Take take(recorder, [&](std::string const& line) { lines.push_back(line); });
	take.combo(10.0);
	take.combo(10.9);
	CHECK(State::recording == take.view().state);
	LONGS_EQUAL(0, recorder.stops);
	STRCMP_EQUAL("WAV JUST STARTED: PRESS AGAIN TO STOP", take.banner(11.0).c_str());
	STRCMP_EQUAL("master record: refused (too soon)", lines.back().c_str());
}

TEST(WavTake, AFileThatCantBeMadeIsAnErrorForFiveSeconds) {
	FakeRecorder recorder;
	recorder.canCreate = false;
	Take take(recorder);
	take.combo(10.0);
	CHECK(State::error == take.view().state);
	CHECK(Error::cantCreate == take.view().error);
	STRCMP_EQUAL("CAN'T MAKE THE FILE", take.view().detail.c_str());
	STRCMP_EQUAL("WAV FAILED: CAN'T MAKE THE FILE", take.banner(13.9).c_str()); // 4 s
	take.update(14.9);
	CHECK(State::error == take.view().state);
	take.update(15.0);
	CHECK(State::idle == take.view().state);
}

// The disk fills: the recorder stopped by itself; the take is saved and shows the error.
TEST(WavTake, ADiskFullSavesTheTakeAndShowsTheError) {
	FakeRecorder recorder;
	Take take(recorder);
	take.combo(10.0);
	recorder.now = {.recording = false, .stopped = Error::diskFull, .frames = 70 * kSecond};
	take.update(20.0);
	CHECK(State::error == take.view().state);
	CHECK(Error::diskFull == take.view().error);
	LONGS_EQUAL(0, recorder.stops); // the writer finished its file by itself
	STRCMP_EQUAL("DISK FULL OR WRITE ERROR: WAV SAVED 1:10", take.banner(20.0).c_str());
	STRCMP_EQUAL("WAV SAVED 1:10", take.view().detail.c_str());
	take.combo(21.0); // a retry from the error
	CHECK(State::recording == take.view().state);
}

TEST(WavTake, TheSizeCapSavesTheTake) {
	FakeRecorder recorder;
	Take take(recorder);
	take.combo(10.0);
	recorder.now = {.recording = false, .stopped = Error::sizeCap, .frames = 16231 * kSecond};
	take.update(20.0);
	CHECK(Error::sizeCap == take.view().error);
	STRCMP_EQUAL("4 GB WAV LIMIT: WAV SAVED 4:30:31", take.banner(20.0).c_str());
}

TEST(WavTake, AFailedFinishSaysTheTakeWasNotSavedWhole) {
	FakeRecorder recorder;
	Take take(recorder);
	take.combo(10.0);
	take.combo(12.0);
	CHECK(State::stopping == take.view().state);
	recorder.now = {.recording = false, .stopped = Error::cantFinish, .frames = 2 * kSecond};
	take.update(12.1);
	CHECK(State::error == take.view().state);
	CHECK(Error::cantFinish == take.view().error);
	STRCMP_EQUAL("WAV NOT SAVED WHOLE", take.banner(12.1).c_str());
	STRCMP_EQUAL("NOT SAVED WHOLE", take.view().detail.c_str());
}

// Frames dropped: the gap flag stays for the take, the banner at most every 10 s, a log line each time.
TEST(WavTake, AGapShowsAndIsLogged) {
	FakeRecorder recorder;
	std::vector<std::string> lines;
	Take take(recorder, [&](std::string const& line) { lines.push_back(line); });
	take.combo(10.0);
	recorder.now = {.recording = true, .frames = 600 * kSecond, .dropped = 64, .lastGapAt = 600 * kSecond - 64};
	take.update(20.0);
	CHECK(take.view().gap);
	STRCMP_EQUAL("DISK TOO SLOW: WAV GAP AT 9:59", take.banner(20.0).c_str());
	recorder.now.dropped = 96;
	take.update(25.0);
	STRCMP_EQUAL("", take.banner(25.0).c_str()); // not again within 10 s
	CHECK(take.view().gap);
	LONGS_EQUAL(3, lines.size());
	STRCMP_EQUAL("master record: gap, 64 frames dropped", lines[1].c_str());
	STRCMP_EQUAL("master record: gap, 32 frames dropped", lines[2].c_str());
	take.combo(30.0);
	take.update(31.0);
	take.combo(32.0);
	CHECK_FALSE(take.view().gap); // a new take
}

// The engine stopping saves the take (Instance's stop path stops the recorder): the take sees it stopped, not by
// itself, and goes idle with the saved banner.
TEST(WavTake, StoppedFromOutsideIsSaved) {
	FakeRecorder recorder;
	Take take(recorder);
	take.combo(10.0);
	recorder.now = {.recording = false, .frames = 5 * kSecond};
	take.update(20.0);
	CHECK(State::idle == take.view().state);
	STRCMP_EQUAL("WAV SAVED: DELUQ-20261221-213405.WAV 0:05", take.banner(20.0).c_str());
}

// Section 4.2, as docs/ux/push-button-leds.md section 3.2 changes it: idle dim 16, and 127 while Setup is held;
// recording 127 then 16, 500 ms each; a gap 127 then 0, 250 ms; an error 127 then 0, 125 ms. A take not idle wins
// over the hold.
TEST(WavTake, TheSetupLed) {
	FakeRecorder recorder;
	Take take(recorder);
	LONGS_EQUAL(16, take.setupLed(0.2, false));
	LONGS_EQUAL(127, take.setupLed(0.2, true));
	take.combo(10.0);
	LONGS_EQUAL(127, take.setupLed(10.2, false));
	LONGS_EQUAL(16, take.setupLed(10.7, false));
	LONGS_EQUAL(16, take.setupLed(10.7, true));
	recorder.now.dropped = 32;
	take.update(11.0);
	LONGS_EQUAL(127, take.setupLed(11.1, false));
	LONGS_EQUAL(0, take.setupLed(11.3, false));
	recorder.now = {.recording = false, .stopped = Error::diskFull};
	take.update(12.0);
	LONGS_EQUAL(127, take.setupLed(12.05, false));
	LONGS_EQUAL(0, take.setupLed(12.2, true));
}

// With no WAV take at all (no recorder), Setup still has its LED: dim 16, 127 while held.
TEST(WavTake, TheSetupLedWithNoTake) {
	LONGS_EQUAL(16, idleSetupLed(false));
	LONGS_EQUAL(127, idleSetupLed(true));
}

namespace {
constexpr uint16_t kRed = 0xFACA, kAmber = 0xFD00, kDim = 0x8C71, kBlack = 0;
std::vector<uint16_t> blank() {
	return std::vector<uint16_t>(960 * 160, 0x1234);
}
uint16_t at(std::vector<uint16_t> const& p, int x, int y) {
	return p[y * 960 + x];
}
} // namespace

// Section 4.1: the tag's box, x 0-151, y 0-19: a red outline recording, an amber fill with a gap, a red fill in error,
// a dim outline saving; nothing idle, and nothing outside the box.
TEST(WavTake, TheTagInEachState) {
	auto p = blank();
	drawTag(p, {.state = State::idle});
	CHECK(p == blank());
	drawTag(p, {.state = State::recording, .frames = 754 * kSecond});
	LONGS_EQUAL(kRed, at(p, 0, 0));
	LONGS_EQUAL(kRed, at(p, 151, 19));
	LONGS_EQUAL(0x1234, at(p, 152, 0));
	LONGS_EQUAL(0x1234, at(p, 0, 20));
	LONGS_EQUAL(kBlack, at(p, 4, 10)); // inside the outline, black
	p = blank();
	drawTag(p, {.state = State::recording, .gap = true});
	LONGS_EQUAL(kAmber, at(p, 4, 10));
	p = blank();
	drawTag(p, {.state = State::error, .error = Error::diskFull});
	LONGS_EQUAL(kRed, at(p, 4, 10));
	p = blank();
	drawTag(p, {.state = State::stopping});
	LONGS_EQUAL(kDim, at(p, 0, 0));
	for (int y = 0; y < 160; y++) {
		for (int x = 0; x < 960; x++) {
			if (x >= 152 || y >= 20) {
				LONGS_EQUAL(0x1234, at(p, x, y));
			}
		}
	}
}

// The stop takes a while (the writer draining a slow disk): WAV SAVING all the while, the combo ignored, and the take
// never waits on it; then the saved banner.
TEST(WavTake, SavingShowsUntilTheWriterHasFinished) {
	FakeRecorder recorder;
	recorder.finishesAtOnce = false;
	Take take(recorder);
	take.combo(10.0);
	recorder.now.frames = 3 * kSecond;
	take.combo(12.0);
	CHECK(State::stopping == take.view().state);
	take.update(13.0);
	take.combo(13.5); // ignored while saving
	LONGS_EQUAL(1, recorder.starts);
	LONGS_EQUAL(1, recorder.stops);
	CHECK(State::stopping == take.view().state);
	LONGS_EQUAL(127, take.setupLed(13.6, false)); // Saving: steady 127, 16 being idle (push-button-leds.md 3.2)
	recorder.now.recording = false;
	recorder.now.frames = 4 * kSecond; // what the drain added
	take.update(14.0);
	CHECK(State::idle == take.view().state);
	STRCMP_EQUAL("WAV SAVED: DELUQ-20261221-213405.WAV 0:04", take.banner(14.0).c_str());
}

// The disk filled just before the combo to stop: the take shows the error, not WAV SAVED.
TEST(WavTake, AStopAfterTheDiskFilledShowsTheError) {
	FakeRecorder recorder;
	Take take(recorder);
	take.combo(10.0);
	recorder.now = {.recording = false, .stopped = Error::diskFull, .frames = 70 * kSecond};
	take.combo(20.0); // before the take's next look
	take.update(20.1);
	CHECK(State::error == take.view().state);
	CHECK(Error::diskFull == take.view().error);
	STRCMP_EQUAL("DISK FULL OR WRITE ERROR: WAV SAVED 1:10", take.banner(20.1).c_str());
}

// docs/ux/disk-low.md: a disk that gets low during a take, by simulated time: the time left goes down a second a second,
// is logged once, and at its end the take is saved with no banner, its error 10 s long.
TEST(WavTake, ADiskThatRunsLowInATake) {
	FakeRecorder recorder;
	std::vector<std::string> lines;
	Take take(recorder, [&](std::string const& line) { lines.push_back(line); });
	take.combo(0);
	for (int second = 1; second < 610; second++) {
		recorder.now = {.recording = true, .frames = second * kSecond, .left = 610u - second};
		take.update(second);
		CHECK((second < 10 ? free_room::Level::room : second <= 600 ? free_room::Level::low : free_room::Level::full)
		      == take.view().disk);
		LONGS_EQUAL(610 - second, take.view().left);
	}
	CHECK((lines == std::vector<std::string>{"master record: start", "disk low: 10:00 of WAV left"}));
	recorder.now = {.recording = false, .stopped = Error::noRoom, .frames = 610 * kSecond, .left = 0};
	take.update(610);
	CHECK(State::error == take.view().state);
	CHECK(Error::noRoom == take.view().error);
	STRCMP_EQUAL("", take.banner(610).c_str());
	STRCMP_EQUAL("WAV SAVED 10:10", take.view().detail.c_str());
	LONGS_EQUAL(127, take.setupLed(610.0, false)); // the error's fast blink, five seconds
	LONGS_EQUAL(0, take.setupLed(610.2, false));
	LONGS_EQUAL(16, take.setupLed(615.0, false));
	take.update(619.9);
	CHECK(State::error == take.view().state);
	take.update(620);
	CHECK(State::idle == take.view().state);
}

TEST(WavTake, ATakeStartedOnALowDiskSaysSoInItsBanner) {
	FakeRecorder recorder;
	Take take(recorder);
	recorder.now.left = 492;
	take.update(1);
	STRCMP_EQUAL("", take.banner(1).c_str());
	take.combo(2);
	STRCMP_EQUAL("WAV STARTED. DISK LOW: 8 MIN LEFT", take.banner(4.9).c_str());
	STRCMP_EQUAL("", take.banner(5).c_str());
	take.combo(4);
	recorder.now.left = 42;
	take.update(4.1);
	take.combo(9);
	STRCMP_EQUAL("WAV STARTED. DISK LOW: 42 S LEFT", take.banner(9).c_str());
}

TEST(WavTake, AFullDiskRefusesATakeAndSaysWhatToDo) {
	FakeRecorder recorder;
	recorder.canCreate = false;
	recorder.refusal = Error::noRoom;
	Take take(recorder);
	take.combo(10);
	CHECK(State::error == take.view().state);
	CHECK(Error::noRoom == take.view().error);
	STRCMP_EQUAL("NO WAV STARTED", take.view().detail.c_str());
	STRCMP_EQUAL("DISK FULL: DELETE OLD WAV TAKES ON A COMPUTER", take.banner(13.9).c_str());
	take.update(15);
	CHECK(State::idle == take.view().state);
}

TEST(WavTake, RoomAgainIsLoggedAndNothingIsShown) {
	FakeRecorder recorder;
	std::vector<std::string> lines;
	Take take(recorder, [&](std::string const& line) { lines.push_back(line); });
	uint32_t const lefts[] = {600, 719, 599, 720, 601, 600};
	for (uint32_t const left : lefts) {
		recorder.now.left = left;
		take.update(1);
	}
	CHECK((lines == std::vector<std::string>{"disk low: 10:00 of WAV left", "disk low: room again",
	                                         "disk low: 10:00 of WAV left"}));
	STRCMP_EQUAL("", take.banner(1).c_str());
}
