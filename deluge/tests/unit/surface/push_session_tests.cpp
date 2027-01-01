// The Push session (push_session.h) on a pretend Push 2 that outlives it (pretend_push.h), in made-up time: the start, a
// replug, lost replies, Setup's light and the goodbye. No firmware, no device, no waiting.
#include "hosted_maps.h"
#include "CppUTest/TestHarness.h"
#include "panel_peer.h"
#include "push_device_page_cases.h"
#include "pretend_push.h"
#include "push_device_from_status.h"
#include "push_device_page.h"
#include "push_mix_page.h"
#include "push_load_question.h"
#include "push_oled_view.h"
#include "push_session.h"
#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace {
using front_panel::Verb;
using pretend::Bytes;
using pretend::Push;
using surface::PushPalette;
using surface::PushSession;
namespace take = surface::take;

constexpr uint8_t kSetup = 30;
constexpr uint8_t kRecord = 86;
constexpr uint8_t kShift = 49;
constexpr uint8_t kMix = 112;
constexpr uint16_t kRed = 0xFACA; ///< The WAV tag's outline
constexpr double kStep = 0.005; ///< The runner's pump
constexpr double kTimeout = 0.3;

Bytes const kUserMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7};
Bytes const kLiveMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x00, 0xF7};
Bytes const kIdentityRequest{0xF0, 0x7E, 0x01, 0x06, 0x01, 0xF7};
Bytes getEntry(uint8_t entry) {
	return {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, entry, 0xF7};
}

/// A run of DeluQ on a Push 2, over one port at a time: everything the session sends goes to it, and what it answers comes
/// back, unless `loses` says that answer is lost.
struct Run {
	explicit Run(Push& push, std::optional<PushPalette::Colors> factory = std::nullopt,
	             std::optional<std::string> startBuild = std::nullopt)
	    : push(push), session(panel, nullptr, factory, {.replyTimeoutSeconds = kTimeout, .startBuild = startBuild}) {}

	void give(PushSession::Out const& out) {
		log.insert(log.end(), out.log.begin(), out.log.end());
		wavCombos += out.wavCombos;
		std::vector<Bytes> messages;
		for (size_t i = 0; i < out.toPush.size(); i++) {
			messages.emplace_back(out.toPush[i].begin(), out.toPush[i].end());
		}
		for (auto const& message : messages) {
			sent.push_back(message);
			sentAt.push_back(now);
			if (message[0] != 0xF0) {
				push.message(message[0], message[1], message[2]);
			}
			else if (Bytes const answer = push.sysex(message); !answer.empty() && !(loses && loses(message))) {
				give(session.fromPush(connection, answer, now));
			}
		}
	}
	void step() {
		now += kStep;
		PushSession::In in{.connection = connection, .displayConnection = display, .engine = engine, .popup = popup, .take = wav};
		in.firmware.changes.oled = std::exchange(newOled, false);
		in.firmware.question = question;
		engine = nullptr;
		auto const& out = session.step(in, now);
		if (out.picture) {
			pictures.emplace_back(out.picture->begin(), out.picture->end());
		}
		give(out);
	}
	load_question::State question; ///< What the engine says of the load question, at each step
	/// The firmware shows an OLED image with this pixel of its top row lit.
	void oled(int x) {
		panel.shown.oled.fill(0);
		panel.shown.oled[size_t(x)] = 1;
		newOled = true;
	}
	void steps(double seconds) {
		for (double const end = now + seconds; now < end;) {
			step();
		}
	}
	void press(uint8_t status, uint8_t data1, uint8_t data2) {
		uint8_t const bytes[] = {status, data1, data2};
		give(session.fromPush(connection, bytes, now));
	}
	/// The run's last word: what the Push 2 answers to it is read by nobody.
	void goodbye() {
		loses = [](Bytes const&) { return true; };
		give(session.goodbye());
	}
	int times(Bytes const& message) const { return int(std::ranges::count(sent, message)); }
	double when(Bytes const& message) const {
		return sentAt[size_t(std::ranges::find(sent, message) - sent.begin())];
	}
	int played(Verb const& verb) const { return int(std::ranges::count(panel.verbs, verb)); }

	Push& push;
	front_panel::PanelPeer panel;
	PushSession session;
	unsigned connection = 1;
	unsigned display = 1;
	bool newOled = false;
	surface::hdmi::EngineReadings const* engine = nullptr; ///< For the next step alone
	popup_text::State popup;
	std::vector<std::vector<uint16_t>> pictures;           ///< Each given out
	double now = 100;
	take::Take const* wav = nullptr;
	std::function<bool(Bytes const&)> loses;
	std::vector<Bytes> sent;
	std::vector<double> sentAt;
	std::vector<std::string> log;
	int wavCombos = 0;
};

/// A recorder that does as it is told.
struct Recorder : take::Control {
	bool recording = false;
	std::optional<uint32_t> left;
	bool start() override { return recording = true; }
	void stop() override { recording = false; }
	Status status() override { return {.recording = recording, .stopped = {}, .frames = 0, .dropped = 0, .lastGapAt = 0, .left = left}; }
	std::string name() override { return "DELUQ-20261224-200000.WAV"; }
};
} // namespace

TEST_GROUP(PushSession){};

TEST(PushSession, ThePushIsStartedPlayedAndGivenBackAsItWas) {
	Push push;
	Run run(push);
	run.steps(0.1);
	CHECK(push.userMode);
	CHECK_FALSE(push.factoryColors());
	CHECK(run.sent[0] == kUserMode);
	CHECK(run.sent[1] == kIdentityRequest);
	CHECK(push.buttons[kSetup] == 16); // dim: it always does something
	run.goodbye();
	CHECK(push.factoryColors());
	CHECK(push.dark());
	CHECK_FALSE(push.userMode);
	CHECK(run.sent.back() == kLiveMode);
}

TEST(PushSession, WithNoPortNothingIsSentAndThereIsNoGoodbye) {
	Push push;
	Run run(push);
	run.connection = 0;
	run.steps(1);
	run.goodbye();
	CHECK(run.sent.empty());
}

// Stopped at any moment of the start, the Push 2 has its own colors, is dark and is in Live mode.
TEST(PushSession, AGoodbyeAnywhereInTheStartLeavesNothingHalfDone) {
	for (int answers = 0; answers < 66; answers++) {
		Push push;
		Run run(push);
		int left = answers;
		run.loses = [&left](Bytes const&) { return left-- <= 0; };
		run.steps(0.05);
		run.goodbye();
		CHECK_TEXT(push.factoryColors() && push.dark() && !push.userMode, std::to_string(answers).c_str());
		CHECK(run.sent.back() == kLiveMode);
	}
}

// Push 2 doc, General Command Format: one command at a time, each after the last one's reply; with none, after the timeout.
TEST(PushSession, WithNoRepliesAtAllEachCommandGoesAfterTheTimeoutAndThePaletteIsLeftAlone) {
	Push push;
	Run run(push);
	run.loses = [](Bytes const&) { return true; };
	run.steps(3);
	double const start = run.when(kUserMode);
	DOUBLES_EQUAL(start + kTimeout, run.when(kIdentityRequest), 2 * kStep);
	DOUBLES_EQUAL(start + 2 * kTimeout, run.when(getEntry(1)), 2 * kStep);
	CHECK_EQUAL(1 + PushPalette::kRetries, run.times(getEntry(1)));
	CHECK_EQUAL(0, push.setsTaken);
	CHECK(push.factoryColors());
	CHECK_EQUAL(1, std::ranges::count(run.log, "Push 2 MIDI: no reply for palette entry 1 after 4 tries; the palette is left as it is"));
}

TEST(PushSession, OnePaletteReplyLostIsAskedForAgainAndTheRestIsAsEver) {
	Push push;
	Run run(push);
	int lost = 0;
	run.loses = [&lost](Bytes const& message) { return message == getEntry(20) && lost++ == 0; };
	run.steps(1);
	CHECK_EQUAL(2, run.times(getEntry(20)));
	CHECK_EQUAL(1, run.times(getEntry(21)));
	CHECK_EQUAL(63, push.setsTaken);
}

// Unplugged and plugged back between two steps, so that nobody saw it gone: the number is new, so what the Push 2 held is
// released, once, and it gets the whole start.
TEST(PushSession, ANewPortWithNoGapReleasesWhatWasHeldAndStartsAfresh) {
	Push push;
	Run run(push);
	run.steps(0.1);
	run.press(0x90, 36, 100);
	run.press(0xB0, kShift, 127);
	run.press(0xB0, kSetup, 127);
	run.step();
	CHECK_EQUAL(127, push.buttons[kSetup]);
	push.powerCycle();
	run.connection = 2;
	run.steps(0.1);
	CHECK_EQUAL(1, run.played(Verb::release(front_panel::Pad{0, 0})));
	CHECK_EQUAL(1, run.played(Verb::release(front_panel::Button{8, 0})));
	CHECK_EQUAL(2, run.times(kUserMode));
	CHECK(push.userMode);
	CHECK_FALSE(push.factoryColors());
	CHECK_EQUAL(16, push.buttons[kSetup]); // held no more
	run.goodbye();
	CHECK(push.factoryColors());
}

// The port gone for a while: what was held is released as it goes, and nothing is sent until there is one again.
TEST(PushSession, APortThatVanishesAndComesBack) {
	Push push;
	Run run(push);
	run.steps(0.1);
	run.press(0x90, 36, 100);
	run.connection = 0;
	run.step();
	CHECK_EQUAL(1, run.played(Verb::release(front_panel::Pad{0, 0})));
	size_t const sent = run.sent.size();
	run.steps(2);
	CHECK_EQUAL(sent, run.sent.size());
	run.connection = 2; // it kept DeluQ's colors
	run.steps(0.1);
	CHECK(push.userMode);
	CHECK_EQUAL(16, push.buttons[kSetup]);
	CHECK_EQUAL(1, run.played(Verb::release(front_panel::Pad{0, 0})));
	run.goodbye();
	CHECK(push.factoryColors());
}

// The new port's replies are its own: one from before the unplug doesn't stand for it.
TEST(PushSession, ANewPortsCommandsWaitForItsOwnReplies) {
	Push push;
	Run run(push);
	run.steps(0.1);
	run.connection = 2;
	run.loses = [](Bytes const&) { return true; };
	run.steps(kTimeout - 0.05);
	CHECK_EQUAL(2, run.times(kUserMode));
	CHECK_EQUAL(1, run.times(kIdentityRequest));
}

// The Push 2 missed messages (the runner's queue was full): a new number for the same port, and it shows everything.
TEST(PushSession, ANewNumberForTheSamePushShowsItEverythingAgain) {
	Push push;
	Run run(push);
	run.steps(0.1);
	auto const pads = push.pads;
	auto const buttons = push.buttons;
	push.pads.fill(5);
	push.buttons.fill(5);
	run.connection = 2;
	run.steps(0.1);
	for (int pad = 36; pad < 100; pad++) {
		CHECK_EQUAL(pads[size_t(pad)], push.pads[size_t(pad)]);
	}
	for (uint8_t const cc : {kSetup, kRecord, kShift}) {
		CHECK_EQUAL(buttons[cc], push.buttons[cc]);
	}
}

// Setup's light (docs/ux/push-button-leds.md section 3.2): with a take under way, the take's; after a replug, at once.
TEST(PushSession, SetupShowsTheTakeAlsoAfterAReplug) {
	Push push;
	Run run(push);
	Recorder recorder;
	take::Take take(recorder);
	run.wav = &take;
	run.steps(0.1);
	CHECK_EQUAL(16, push.buttons[kSetup]);
	run.press(0xB0, kSetup, 127);
	run.press(0xB0, kRecord, 127);
	CHECK_EQUAL(1, run.wavCombos);
	run.press(0xB0, kRecord, 0);
	run.press(0xB0, kSetup, 0);
	take.combo(run.now);
	take.update(run.now);
	run.step();
	uint8_t const recording = push.buttons[kSetup];
	CHECK_EQUAL(take.setupLed(run.now, false), recording);
	CHECK(recording != 16);
	push.powerCycle();
	run.connection = 2;
	run.steps(0.1);
	CHECK_EQUAL(take.setupLed(run.now, false), push.buttons[kSetup]);
}

// What the word DISK LOW waits for while no take runs (docs/ux/disk-low.md section 4).
TEST(PushSession, DiskLowWaitsForACalmMoment) {
	Push push;
	Run run(push);
	run.steps(3);
	CHECK_FALSE(run.session.calm()); // the engine is still starting
	surface::hdmi::EngineReadings readings;
	readings.hasDashboard = true;
	readings.dashboard.statusRead = true;
	readings.dashboard.status.song = true;
	auto const says = [&] {
		run.engine = &readings;
		run.step();
		return run.session.calm();
	};
	CHECK(says());
	readings.dashboard.status.menu = true;
	CHECK_FALSE(says());
	readings.dashboard.status.menu = false;
	CHECK(says());
	run.popup.kind = popup_text::Kind::popup;
	CHECK_FALSE(says());
	run.popup = {};
	CHECK(says());
	run.press(0xB0, kSetup, 127);
	CHECK_FALSE(says());
	run.press(0xB0, kSetup, 0);
	CHECK(says());
	run.press(0x90, 0, 127); // the first track encoder touched
	CHECK_FALSE(says());
	run.press(0x90, 0, 0);
	CHECK(says());
	for (uint8_t const key : {20, 27, 102, 109}) {
		run.press(0xB0, key, 127);
		run.press(0xB0, key, 0);
		CHECK_FALSE(says());
		run.steps(1.9);
		CHECK_FALSE(says());
		run.steps(0.2);
		CHECK(says());
	}
	run.question.phase = load_question::Phase::asking;
	run.step();
	CHECK_FALSE(run.session.calm());
}

// With Setup held on a low disk the tag says what is left, over the picture there is, and goes with it.
TEST(PushSession, SetupHeldSaysWhatIsLeftOnALowDisk) {
	Push push;
	Run run(push);
	Recorder recorder;
	recorder.left = 552;
	take::Take take(recorder);
	take.update(run.now, false);
	run.wav = &take;
	run.steps(0.1);
	run.oled(0);
	run.steps(0.1);
	CHECK_EQUAL(1, run.pictures.size());
	run.press(0xB0, kSetup, 127);
	run.steps(0.1);
	CHECK_EQUAL(2, run.pictures.size());
	CHECK_EQUAL(0x8C71, run.pictures[1][0]); // the outline, dim
	run.press(0xB0, kSetup, 0);
	run.steps(0.1);
	CHECK_EQUAL(3, run.pictures.size());
	CHECK(run.pictures[2] == run.pictures[0]);
}

// Half a message from a Push 2 that went is not the beginning of the next one's.
TEST(PushSession, AMessageCutOffByAnUnplugIsForgotten) {
	Push push;
	Run run(push);
	run.steps(0.1);
	uint8_t const half[] = {0x90, 36};
	run.give(run.session.fromPush(1, half, run.now));
	run.connection = 2;
	uint8_t const rest[] = {100};
	run.give(run.session.fromPush(2, rest, run.now));
	CHECK_EQUAL(0, run.played(Verb::press(front_panel::Pad{0, 0})));
}

// The display (push_pictures.h). Each OLED image is a picture once, and one the same as the last is none.
TEST(PushSession, EachOledImageIsOnePicture) {
	Push push;
	Run run(push);
	run.steps(0.1);
	CHECK_EQUAL(0, run.pictures.size()); // nothing until the firmware shows something
	run.oled(0);
	run.steps(0.1);
	CHECK_EQUAL(1, run.pictures.size());
	CHECK_EQUAL(0xFFFF, run.pictures[0][8 * 960 + 288]); // at 3x, centered
	CHECK_EQUAL(0, run.pictures[0][8 * 960 + 291]);
	run.oled(0);
	run.steps(0.1);
	CHECK_EQUAL(1, run.pictures.size());
	run.oled(1);
	run.steps(0.1);
	CHECK_EQUAL(2, run.pictures.size());
}

TEST(PushSession, MixShowsItsPageAtOnceAndAgainTheOledAsItIsByThen) {
	Push push;
	Run run(push);
	run.oled(0);
	surface::hdmi::EngineReadings const readings{};
	run.engine = &readings; // no state yet: the page says STARTING
	run.steps(0.1);
	run.press(0xB0, kMix, 127);
	run.press(0xB0, kMix, 0);
	run.step();
	CHECK_EQUAL(2, run.pictures.size());
	CHECK(run.pictures[1] != run.pictures[0]);
	run.engine = &readings; // still
	run.step();
	run.oled(5); // nothing of it shows on the page
	run.steps(0.1);
	CHECK_EQUAL(2, run.pictures.size());
	run.press(0xB0, kMix, 127);
	run.press(0xB0, kMix, 0);
	run.step();
	CHECK_EQUAL(3, run.pictures.size());
	CHECK_EQUAL(0xFFFF, run.pictures[2][8 * 960 + 288 + 15]);
}

// Device shows its page, drawn from the engine's state: the hosted synth's controls. A finger on an encoder draws it again
// (the control's name inverted), and Device once more shows the OLED.
TEST(PushSession, DeviceShowsItsPageWithTheHostedSynthsControls) {
	Push push;
	Run run(push);
	run.oled(0);
	auto readings = std::make_unique<surface::hdmi::EngineReadings>();
	readings->hasDashboard = true;
	readings->dashboard.statusRead = true;
	engine_status::Status& status = readings->dashboard.status;
	status.song = true;
	status.trackCount = 1;
	status.currentTrack = 0;
	snprintf(status.tracks[0].name, sizeof status.tracks[0].name, "LEAD");
	status.device.engine = 1;
	snprintf(status.device.engineName, sizeof status.device.engineName, "FM1-8P");
	snprintf(status.device.controls[0].name, sizeof status.device.controls[0].name, "CUTOFF");
	snprintf(status.device.controls[0].text, sizeof status.device.controls[0].text, "442 Hz");
	run.engine = readings.get();
	run.steps(0.1);
	CHECK_EQUAL(1, run.pictures.size());
	run.press(0xB0, 110, 127);
	run.press(0xB0, 110, 0);
	run.step();
	CHECK_EQUAL(2, run.pictures.size());
	CHECK(run.pictures[1] != run.pictures[0]);
	// the page as drawn from the same state, with no hand on it
	{
		surface::mix::Model model;
		surface::mix::Input input;
		input.engine = true;
		input.status = status;
		model.update(input, 100);
		std::vector<uint16_t> page(surface::kPicturePixels);
		surface::device::render(surface::device::pageOf(model.page(), model.status(), surface::device::inputOf(status), {}),
		                        run.panel.shown.oled,
		                        std::span<uint16_t, surface::kPicturePixels>(page.data(), surface::kPicturePixels));
		CHECK(page == run.pictures[1]);
	}
	run.press(0x90, 0, 127); // a finger on encoder 1
	run.step();
	CHECK_EQUAL(3, run.pictures.size());
	run.press(0x80, 0, 0);
	run.step();
	CHECK_EQUAL(4, run.pictures.size());
	CHECK(run.pictures[3] == run.pictures[1]);
	// the Mix page is another picture
	run.press(0xB0, kMix, 127);
	run.press(0xB0, kMix, 0);
	run.step();
	CHECK_EQUAL(5, run.pictures.size());
	CHECK(run.pictures[4] != run.pictures[1]);
	run.press(0xB0, kMix, 127);
	run.press(0xB0, kMix, 0);
	run.step();
	CHECK_EQUAL(6, run.pictures.size());
	CHECK(run.pictures[5] == run.pictures[0]);
}

// A synth with settings on a track with two clips (docs/ux/push-device-page-2.md section 1): a page's key shows the page
// and, for a second and a half, whose its turns are; then the drum's name is back. The first turn on it says it again.
TEST(PushSession, ASettingsPageSaysWhoseATurnIsForAMoment) {
	Push push;
	Run run(push);
	run.oled(0);
	auto readings = std::make_unique<surface::hdmi::EngineReadings>();
	readings->hasDashboard = true;
	readings->dashboard.statusRead = true;
	engine_status::Status& status = readings->dashboard.status;
	status.song = true;
	status.trackCount = 1;
	status.currentTrack = 0;
	snprintf(status.tracks[0].name, sizeof status.tracks[0].name, "KIT");
	engine_status::Device& device = status.device;
	device.engine = 4;
	device.kit = true;
	device.settingPages = 2;
	device.clips = 2;
	snprintf(device.engineName, sizeof device.engineName, "DRUM");
	snprintf(device.soundName, sizeof device.soundName, "KICK");
	snprintf(device.pageNames[0], sizeof device.pageNames[0], "SHAPE");
	snprintf(device.pageNames[1], sizeof device.pageNames[1], "TRIM");
	snprintf(device.controls[0].name, sizeof device.controls[0].name, "PITCH");
	snprintf(device.settings[0][0].name, sizeof device.settings[0][0].name, "WAVE");
	snprintf(device.settings[0][0].text, sizeof device.settings[0][0].text, "SINE");
	device.settings[0][0].choices = 4;
	run.engine = readings.get();
	run.steps(0.1);
	run.press(0xB0, 110, 127);
	run.press(0xB0, 110, 0);
	run.steps(0.1);
	size_t const opened = run.pictures.size();
	// the page as drawn from the same state, for a hand
	auto const drawn = [&](surface::device::Hand const& hand) {
		surface::mix::Model model;
		surface::mix::Input input;
		input.engine = true;
		input.status = status;
		model.update(input, 100);
		std::vector<uint16_t> page(surface::kPicturePixels);
		surface::device::render(surface::device::pageOf(model.page(), model.status(), surface::device::inputOf(status), hand),
		                        run.panel.shown.oled,
		                        std::span<uint16_t, surface::kPicturePixels>(page.data(), surface::kPicturePixels));
		return page;
	};
	CHECK(run.pictures.back() == drawn({}));
	run.press(0xB0, 103, 127); // SHAPE
	run.press(0xB0, 103, 0);
	run.step();
	CHECK_EQUAL(opened + 1, run.pictures.size());
	CHECK(run.pictures.back() == drawn({.page = 1, .whose = true})); // ALL CLIPS
	CHECK(drawn({.page = 1, .whose = true}) != drawn({.page = 1}));
	run.steps(1.0);
	CHECK_EQUAL(opened + 1, run.pictures.size()); // it stays
	run.steps(0.7);
	CHECK_EQUAL(opened + 2, run.pictures.size());
	CHECK(run.pictures.back() == drawn({.page = 1})); // DRUM KICK again
	run.press(0xB0, 71, 1); // a turn: the page has said whose since it was chosen
	run.steps(0.1);
	CHECK_EQUAL(opened + 2, run.pictures.size());
	run.press(0xB0, 102, 127); // MAIN
	run.press(0xB0, 102, 0);
	run.step();
	CHECK(run.pictures.back() == drawn({.page = 0, .whose = true})); // THIS CLIP
}

// M24: once the map has gone after a change of model, that the knobs' automation stays, for 1.5 s; not without a change.
TEST(PushSession, AfterAChangeOfModelTheStripSaysThatAutomationStays) {
	Push push;
	Run run(push);
	run.oled(0);
	auto readings = std::make_unique<surface::hdmi::EngineReadings>();
	readings->hasDashboard = true;
	readings->dashboard.statusRead = true;
	engine_status::Status& status = readings->dashboard.status;
	status.song = true;
	status.trackCount = 1;
	status.currentTrack = 0;
	snprintf(status.tracks[0].name, sizeof status.tracks[0].name, "BASS");
	engine_status::Device& device = status.device;
	device.engine = uint8_t(hosted::Kind::M24);
	device.settingPages = 1;
	device.clips = 1;
	device.places = uint8_t(hosted::m24::places());
	snprintf(device.engineName, sizeof device.engineName, "M24");
	snprintf(device.soundName, sizeof device.soundName, "BASS");
	snprintf(device.pageNames[0], sizeof device.pageNames[0], "SHAPE");
	snprintf(device.controls[0].name, sizeof device.controls[0].name, "MODEL");
	snprintf(device.controls[0].text, sizeof device.controls[0].text, "FILTER");
	snprintf(device.controls[2].name, sizeof device.controls[2].name, "CUTOFF");
	device.controls[2].state = engine_status::DeviceControl::State::automated;
	run.engine = readings.get();
	run.steps(0.1);
	run.press(0xB0, 110, 127);
	run.press(0xB0, 110, 0);
	run.steps(0.1);
	auto const drawn = [&](surface::device::Hand const& hand) {
		surface::mix::Model model;
		surface::mix::Input input;
		input.engine = true;
		input.status = status;
		model.update(input, 100);
		std::vector<uint16_t> page(surface::kPicturePixels);
		surface::device::render(surface::device::pageOf(model.page(), model.status(), surface::device::inputOf(status), hand),
		                        run.panel.shown.oled,
		                        std::span<uint16_t, surface::kPicturePixels>(page.data(), surface::kPicturePixels));
		return page;
	};
	run.press(0x90, 0, 127);
	run.press(0xB0, 71, 1);
	run.steps(0.1);
	CHECK(run.pictures.back() == drawn({.touched = 0, .map = true}));
	run.press(0x90, 0, 0); // no other model yet
	run.steps(0.1);
	CHECK(run.pictures.back() == drawn({}));
	run.press(0x90, 0, 127);
	run.press(0xB0, 71, 12);
	device.place = 1;
	run.engine = readings.get();
	run.steps(0.1);
	CHECK(run.pictures.back() == drawn({.touched = 0, .map = true}));
	run.press(0x90, 0, 0);
	run.step();
	CHECK(run.pictures.back() == drawn({.autoStays = true}));
	CHECK(drawn({.autoStays = true}) != drawn({}));
	run.steps(1.2);
	CHECK(run.pictures.back() == drawn({.autoStays = true}));
	run.steps(0.5);
	CHECK(run.pictures.back() == drawn({}));
}

// A display that comes back has the picture as it was, the take's tag on it, at once: with the OLED and with the Mix page.
TEST(PushSession, ADisplayThatComesBackShowsThePictureWithTheTakesTagAtOnce) {
	for (bool const mix : {false, true}) {
		Push push;
		Run run(push);
		Recorder recorder;
		take::Take take(recorder);
		run.wav = &take;
		run.oled(0);
		run.steps(0.1);
		if (mix) {
			run.press(0xB0, kMix, 127);
			run.press(0xB0, kMix, 0);
		}
		take.combo(run.now);
		take.update(run.now);
		run.steps(0.1);
		auto const shown = run.pictures.back();
		CHECK_EQUAL(kRed, shown[0]);
		run.display = 0;
		run.steps(0.1);
		size_t const before = run.pictures.size();
		run.display = 2;
		run.step();
		CHECK_EQUAL(before + 1, run.pictures.size());
		CHECK(run.pictures.back() == shown);
		run.step();
		CHECK_EQUAL(before + 1, run.pictures.size());
	}
}

TEST(PushSession, ADisplayPluggedInBeforeAnythingWasShownGetsNothing) {
	Push push;
	Run run(push);
	run.display = 0;
	run.steps(0.1);
	run.display = 1;
	run.steps(0.1);
	CHECK_EQUAL(0, run.pictures.size());
}

namespace {
/// Whether a picture has the color at x, y.
bool has(std::vector<uint16_t> const& picture, int x, int y, uint16_t color) {
	return picture[size_t(y) * 960 + x] == color;
}
} // namespace

// Once the engine has said something, the OLED's picture is in its frame (push_oled_view.h): the selected track left of
// it, what Master does right of it, and the keys' names under it, each filled while its button is bright.
TEST(PushSession, TheOledIsShownInItsFrame) {
	Push push;
	Run run(push);
	run.panel.shown.oled.fill(0);
	run.newOled = true;
	surface::hdmi::EngineReadings readings{};
	readings.hasDashboard = readings.dashboard.statusRead = true;
	readings.dashboard.status = surface::device::cases::song().status;
	readings.dashboard.status.currentTrack = 2;
	run.engine = &readings;
	run.steps(0.5);
	CHECK_EQUAL(1, run.pictures.size());
	std::vector<uint16_t> const plain = run.pictures.back();
	CHECK(has(plain, 10, 44, surface::push_page::trackColor(128)));
	CHECK(has(plain, 690, 49 + 3, 0xFFFF)); // SELECT
	CHECK(has(plain, 2 + 116 / 2, 140, surface::push_page::color::dim));
	CHECK(has(plain, 4, 142, 0)); // KNOB 1's key, not filled

	run.press(0xB0, 20, 127); // KNOB 1 held: its button is bright, and Master acts on what is held, the engine says
	readings.dashboard.status.master.does = engine_status::Master::Does::held;
	run.engine = &readings;
	run.steps(0.5);
	CHECK_EQUAL(2, run.pictures.size());
	CHECK(has(run.pictures.back(), 4, 142, 0xFFFF));
	bool under = false;
	for (int x = 690; x < 950; x++) {
		under = under || !has(run.pictures.back(), x, 84, 0);
	}
	CHECK(under);
	run.press(0xB0, 20, 0);
	readings.dashboard.status.master = {};
	run.engine = &readings;
	run.steps(0.5);
	CHECK_EQUAL(3, run.pictures.size());
	CHECK(run.pictures.back() == plain);

	run.press(0xB0, kShift, 127); // the label, and nothing about what is held
	readings.dashboard.status.master.shiftHeld = true;
	run.engine = &readings;
	run.steps(0.5);
	CHECK_EQUAL(4, run.pictures.size());
	run.press(0xB0, kShift, 0);
	readings.dashboard.status.master = {};
	run.engine = &readings;
	run.steps(0.5);
	CHECK(run.pictures.back() == plain);
}

// On the Mix page Master's box is over the top strip while the knob is touched or turned and for 1.5 s after, and is gone
// at rest.
TEST(PushSession, MastersBoxIsOnTheMixPageUntilItHasRested) {
	Push push;
	Run run(push);
	surface::hdmi::EngineReadings readings{};
	readings.hasDashboard = readings.dashboard.statusRead = true;
	readings.dashboard.status = surface::device::cases::song().status;
	readings.dashboard.status.master.does = engine_status::Master::Does::volume;
	readings.dashboard.status.master.volume = 80;
	run.engine = &readings;
	run.press(0xB0, 112, 127); // Mix
	run.press(0xB0, 112, 0);
	run.steps(0.5);
	auto const boxed = [&run] { return has(run.pictures.back(), 842, 0, 0xFFFF) && has(run.pictures.back(), 957, 19, 0xFFFF); };
	CHECK_FALSE(boxed());
	run.press(0xB0, 79, 3);
	run.steps(1.0);
	CHECK(boxed());
	run.steps(1.0);
	CHECK_FALSE(boxed());
	run.press(0x90, 8, 127);
	run.steps(3.0);
	CHECK(boxed());
	run.press(0x90, 8, 0);
	run.steps(2.0);
	CHECK_FALSE(boxed());
}

// What is round the OLED changes at most ten times a second, and its last state always comes; the OLED's own picture
// waits for nothing.
TEST(PushSession, TheFrameChangesTenTimesASecondAndTheOledAtOnce) {
	Push push;
	Run run(push);
	surface::hdmi::EngineReadings readings{};
	readings.hasDashboard = readings.dashboard.statusRead = true;
	readings.dashboard.status = surface::device::cases::song().status;
	run.engine = &readings;
	run.panel.shown.oled.fill(0);
	run.newOled = true;
	run.steps(0.5);
	size_t const before = run.pictures.size();
	for (int i = 0; i < 100; i++) { // half a second, a change every step
		run.press(0xB0, 20, i % 2 == 0 ? 127 : 0);
		run.step();
	}
	CHECK(run.pictures.size() - before <= 6);
	run.press(0xB0, 20, 127);
	run.steps(0.2);
	CHECK(has(run.pictures.back(), 4, 142, 0xFFFF));
	size_t const settled = run.pictures.size();
	run.press(0xB0, 20, 0);
	run.step();
	run.press(0xB0, 20, 127);
	run.step();
	run.panel.shown.oled[128 * 5] = 1;
	run.newOled = true;
	run.step();
	CHECK(run.pictures.size() > settled);
	CHECK(has(run.pictures.back(), 288, 3 + 36 * 3, 0xFFFF));
}

// Mute held: the display says at once what the keys below and letting go do, and after 0.4 s that letting go does nothing
// any more. On the Mix page the tap's target is its key, white for as long.
TEST(PushSession, MuteHeldShowsWhatLettingGoDoes) {
	for (bool const mix : {false, true}) {
		Push push;
		Run run(push);
		surface::hdmi::EngineReadings readings{};
		readings.hasDashboard = readings.dashboard.statusRead = true;
		readings.dashboard.status = surface::device::cases::song().status;
		readings.dashboard.status.currentTrack = 2;
		run.engine = &readings;
		run.panel.shown.oled.fill(0);
		run.newOled = true;
		run.steps(0.5);
		if (mix) {
			run.press(0xB0, kMix, 127);
			run.press(0xB0, kMix, 0);
			run.steps(0.5);
		}
		std::vector<uint16_t> const before = run.pictures.back();
		run.press(0xB0, 60, 127);
		run.step();
		std::vector<uint16_t> const held = run.pictures.back();
		CHECK(held != before);
		if (mix) {
			CHECK(has(held, 2 * 120 + 4, 142, 0xFFFF));
		}
		else {
			CHECK(has(held, 7, 57, surface::push_page::color::amber));
		}
		run.steps(0.3);
		CHECK(run.pictures.back() == held);
		run.steps(0.2);
		CHECK(run.pictures.back() != held);
		CHECK_EQUAL(mix, run.pictures.back() == before);
		run.press(0xB0, 60, 0);
		run.steps(0.2);
		CHECK(run.pictures.back() == before);
		CHECK_EQUAL(0, run.played(Verb::command(command_path::SwitchTrack{
		                   .window = 0,
		                   .strip = command_path::SwitchTrack::kSelected,
		                   .what = command_path::SwitchTrack::What::mute})));
	}
}

// The engine asks before a song is loaded over unsaved work: the display is the question's, the keys below it are lit
// in pairs and answer, and when the engine has its answer all is as before.
TEST(PushSession, TheLoadQuestionTakesTheDisplayAndTheKeysWhileTheEngineAsks) {
	Push push;
	Run run(push);
	run.oled(0);
	run.steps(0.1);
	CHECK_EQUAL(1, run.pictures.size());
	run.question.phase = load_question::Phase::asking;
	load_question::State::put(run.question.song, "Night Bus");
	load_question::State::put(run.question.toLoad, "Four Engines");
	load_question::State::put(run.question.saveAs, "Night Bus 2");
	run.steps(0.1);
	CHECK_EQUAL(2, run.pictures.size());
	std::vector<uint16_t> expected(surface::push_page::kPixels);
	surface::load_view::render(*surface::load_view::pageOf(run.question, 0),
	                           surface::push_page::Pixels(expected.data(), surface::push_page::kPixels));
	CHECK(expected == run.pictures[1]);
	CHECK_EQUAL(122, push.buttons[20]);
	CHECK_EQUAL(123, push.buttons[23]);
	CHECK_EQUAL(0, push.buttons[22]);
	run.panel.verbs.clear();
	run.press(0xB0, 23, 127);
	run.press(0xB0, 23, 0);
	CHECK((run.panel.verbs
	       == std::vector<front_panel::Verb>{front_panel::Verb::command(command_path::AnswerLoad{.choice = 1})}));
	run.question = {};
	run.steps(0.1);
	CHECK_EQUAL(3, run.pictures.size());
	CHECK(run.pictures[2] == run.pictures[0]);
	CHECK(push.buttons[20] != 122);
}

// In the song browser, with only performance unsaved, the frame round the OLED says what.
TEST(PushSession, TheSongBrowsersNotSavedLineComesFromTheEngine) {
	Push push;
	Run run(push);
	run.oled(0);
	auto readings = std::make_unique<surface::hdmi::EngineReadings>();
	readings->hasDashboard = true;
	readings->dashboard.statusRead = true;
	readings->dashboard.status.song = true;
	readings->dashboard.status.trackCount = 1;
	readings->dashboard.status.currentTrack = 0;
	snprintf(readings->dashboard.status.tracks[0].name, sizeof readings->dashboard.status.tracks[0].name, "LEAD");
	run.engine = readings.get();
	run.steps(0.2);
	size_t const before = run.pictures.size();
	run.question.mutes = run.question.tempo = true;
	run.steps(0.3);
	CHECK_EQUAL(before + 1, run.pictures.size());
	// The words are in the left panel, at y 84 and 104 (the design's section 5), where there was nothing
	auto const lit = [](std::vector<uint16_t> const& picture) {
		int n = 0;
		for (int y = 84; y < 120; y++) {
			for (int x = 10; x < 270; x++) {
				n += picture[size_t(y) * 960 + x] != 0;
			}
		}
		return n;
	};
	CHECK_EQUAL(0, lit(run.pictures[before - 1]));
	CHECK(lit(run.pictures.back()) > 200);
}

namespace {
/// What the engine says of the song and its exports (export_command.h), gone with the test.
struct Exports {
	export_command::Said said;
	Exports() { said.can = true; }
	~Exports() { export_command::say({}); }
	Exports(Exports const&) = delete;
	Exports& operator=(Exports const&) = delete;
	void say() { CHECK(export_command::say(said)); }
};
bool hasBanner(std::vector<uint16_t> const& picture, char const* words) {
	std::vector<uint16_t> banner(surface::push_page::kPixels);
	take::drawBanner(banner, words);
	return std::equal(banner.begin() + 44 * 960, banner.begin() + 72 * 960, picture.begin() + 44 * 960);
}
constexpr char const* kCutOff = "THE LAST EXPORT WAS CUT OFF AND CLEARED";
} // namespace

// After a power cut in an export: said once, as long as WAV SAVED, over what there is, and the picture under it comes back.
TEST(PushSession, AnExportThatWasCutOffIsSaidOnce) {
	Exports exports;
	exports.said.job.cleared = true;
	exports.say();
	Push push;
	Run run(push);
	run.oled(0);
	surface::hdmi::EngineReadings readings;
	readings.hasDashboard = true;
	readings.dashboard.statusRead = true;
	run.steps(0.5);
	for (auto const& picture : run.pictures) {
		CHECK_FALSE(hasBanner(picture, kCutOff)); // the engine is still starting
	}
	readings.dashboard.status.song = true;
	run.display = 0; // and no display yet
	run.engine = &readings;
	run.steps(4);
	CHECK_FALSE(hasBanner(run.pictures.back(), kCutOff));
	run.display = 1;
	run.steps(0.1);
	CHECK(hasBanner(run.pictures.back(), kCutOff));
	run.steps(2.7);
	CHECK(hasBanner(run.pictures.back(), kCutOff));
	run.steps(0.4);
	CHECK_FALSE(hasBanner(run.pictures.back(), kCutOff));
	size_t const pictures = run.pictures.size();
	exports.said.song.clips = 3;
	exports.say();
	run.display = 2;
	run.steps(4);
	for (size_t i = pictures; i < run.pictures.size(); i++) {
		CHECK_FALSE(hasBanner(run.pictures[i], kCutOff));
	}
}

// Not over a page that needs the whole display: it waits.
TEST(PushSession, TheCutOffExportIsSaidAfterTheLoadQuestion) {
	Exports exports;
	exports.said.job.cleared = true;
	exports.say();
	Push push;
	Run run(push);
	run.oled(0);
	surface::hdmi::EngineReadings readings;
	readings.hasDashboard = true;
	readings.dashboard.statusRead = true;
	readings.dashboard.status.song = true;
	run.question.phase = load_question::Phase::asking;
	run.engine = &readings;
	run.steps(5);
	CHECK_FALSE(hasBanner(run.pictures.back(), kCutOff));
	run.question = {};
	run.steps(0.1);
	CHECK(hasBanner(run.pictures.back(), kCutOff));
}

// Upper button 8 is lit on the song's page if there is an exporter, and its key is drawn there.
TEST(PushSession, TheSongsPageHasTheKeyExportWithAnExporter) {
	Push push;
	Run run(push);
	run.oled(0);
	surface::hdmi::EngineReadings readings;
	readings.hasDashboard = true;
	readings.dashboard.statusRead = true;
	readings.dashboard.status.song = true;
	run.engine = &readings;
	run.steps(0.2);
	run.press(0xB0, 110, 127); // Device: the song, with no hosted engine on the track
	run.press(0xB0, 110, 0);
	run.engine = &readings;
	run.steps(0.2);
	auto const key = [&] {
		int lit = 0;
		for (int y = 0; y < 20; y++) {
			for (int x = 842; x < 958; x++) {
				lit += run.pictures.back()[size_t(y) * 960 + size_t(x)] != 0;
			}
		}
		return lit;
	};
	CHECK_EQUAL(0, key());
	CHECK_EQUAL(0, push.buttons[109]);
	Exports exports;
	exports.say();
	run.steps(0.2);
	CHECK(key() > 268); // its frame, and the word
	CHECK(push.buttons[109] != 0);
}

namespace {
/// What the engine says, given at every step, so that its time goes on.
struct Started {
	Push push;
	Run run{push, std::nullopt, "1a2b3c4d"};
	surface::hdmi::EngineReadings readings{};
	std::vector<uint16_t> start = std::vector<uint16_t>(surface::push_page::kPixels);
	Started() {
		surface::start_screen::render("1a2b3c4d",
		                              surface::push_page::Pixels(start.data(), surface::push_page::kPixels));
		readings.hasDashboard = true;
	}
	void steps(double seconds) {
		for (double const end = run.now + seconds; run.now < end;) {
			run.engine = &readings;
			run.step();
		}
	}
	bool shows() const { return !run.pictures.empty() && run.pictures.back() == start; }
};
} // namespace

// The start screen: up at the first step, before the firmware has drawn anything, over what it draws; until the song is up,
// and for 3 s at least.
TEST(PushSession, TheStartScreenIsUpAtOnceUntilTheSongIs) {
	for (double const loads : {0.5, 5.0}) {
		Started started;
		started.run.step();
		CHECK(started.shows());
		started.run.oled(0);
		started.steps(loads);
		CHECK(started.shows());
		CHECK_EQUAL(1, started.run.pictures.size());
		started.readings.dashboard.statusRead = true;
		started.readings.dashboard.status = surface::device::cases::song().status;
		started.steps(0.1);
		CHECK_EQUAL(loads < 3, started.shows());
		started.steps(3);
		CHECK_FALSE(started.shows());
		started.run.display = 2; // a display plugged back in doesn't start again
		started.steps(0.1);
		CHECK_FALSE(started.shows());
	}
}

// An engine that comes up with no song, and none after it: as the HDMI screen goes on to NO SONG, the Push goes on too.
TEST(PushSession, TheStartScreenEndsWithoutASongToo) {
	Started started;
	started.steps(5);
	CHECK(started.shows());
	started.readings.dashboard.statusRead = true;
	started.steps(0.3);
	CHECK(started.shows()); // a song may still be on its way
	started.steps(0.4);
	CHECK_FALSE(started.shows());
}

// It is never in the way: gone at any press, touch or turn, which does what it does; and at a popup or a freeze.
TEST(PushSession, TheStartScreenIsGoneAtAnyPressAPopupOrAFreeze) {
	uint8_t const presses[][3] = {{0x90, 36, 100}, {0xB0, 85, 127}, {0x90, 0, 127}, {0xB0, 79, 1}};
	for (auto const& press : presses) {
		Started started;
		started.steps(0.5);
		CHECK(started.shows());
		started.run.press(press[0], press[1], press[2]);
		started.run.step();
		CHECK_FALSE(started.shows());
		started.steps(1);
		CHECK_FALSE(started.shows());
	}
	for (auto const kind : {popup_text::Kind::popup, popup_text::Kind::freeze}) {
		Started started;
		started.steps(0.5);
		CHECK(started.shows());
		started.run.popup.kind = kind;
		started.steps(0.01);
		CHECK_FALSE(started.shows());
	}
	Started loading; // the firmware's own loading animation is no reason
	loading.run.popup.kind = popup_text::Kind::working;
	loading.steps(1);
	CHECK(loading.shows());
}

// With the Push plugged in later the screen comes with it, for 3 s; but not if somebody has played already.
TEST(PushSession, TheStartScreenComesWithTheFirstDisplay) {
	Started started;
	started.run.display = 0;
	started.readings.dashboard.statusRead = true;
	started.readings.dashboard.status = surface::device::cases::song().status;
	started.steps(10);
	CHECK_FALSE(started.shows());
	started.run.display = 1;
	started.steps(0.1);
	CHECK(started.shows());
	started.steps(3);
	CHECK_FALSE(started.shows());
}
