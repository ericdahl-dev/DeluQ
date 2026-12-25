// An encoder's turn and the buttons and pads around it, from the Push 2 through to the running firmware (turns_in_order.h):
// what is held while an encoder turns is held for all of its detents, however fast it is turned and let go.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path_engine.h"
#include "extern.h"
#include "gui/views/instrument_clip_view.h"
#include "headless_song.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "hid/encoders.h"
#include "hid/led/pad_leds.h"
#include "hid/matrix/matrix_driver.h"
#include "host_encoder_pins.h"
#include "host_main.h"
#include "model/clip/instrument_clip.h"
#include "processing/engines/audio_engine.h"
#include "push_on_link.h"
#include "serial_ports.h"
#include "simulated_time.h"
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <optional>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

namespace {
constexpr uint8_t kShift = 49;
constexpr uint8_t kVertical = 78;      // Track encoder 8: 8 steps a detent of the Deluge's Y encoder
constexpr uint8_t kSevenDetents = 56;
constexpr uint8_t kFirstStep = 36;     // Pad (0, 0)
constexpr double kReads = 0.005;       // The firmware reads a byte from the PIC every 5 ms
} // namespace

TEST_GROUP(TurnsInOrder) {
	std::unique_ptr<PushOnLink> link;
	std::optional<SimulatedTime> time;
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		host_main::run(0); // The scheduler's tasks, which simulated time needs there
		time.emplace([] {});
		link = std::make_unique<PushOnLink>();
		command_path::install();
		ready = true;
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		command_path::uninstall();
		link.reset();
		time.reset();
		AudioEngine::killAllVoices();
		AudioEngine::voices_started_this_render = 0;
	}
	void runFirmware(int slices = 10) {
		for (int i = 0; i < slices; i++) {
			link->pump();
			time->run(0.01);
			AudioEngine::audioSampleTimer += 441 * 2;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
	}
	void openClipView() {
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		runFirmware();
		CHECK(getRootUI() == &instrumentClipView);
	}
	void shift(bool down) { link->fromPush({0xB0, kShift, uint8_t(down ? 127 : 0)}); }
	void turn(uint8_t steps) { link->fromPush({0xB0, kVertical, steps}); }
	/// How long until so, in simulated seconds, at most 0.3.
	template <typename Function>
	double until(Function so) {
		double waited = 0;
		for (; !so() && waited < 0.3; waited += 0.0005) {
			time->run(0.0005);
		}
		return waited;
	}
};

// With Shift the Y encoder changes the clip's colors, a place a detent; without, it scrolls its rows. Shift let go 0 to 20 ms
// after a turn of 7 detents, at 20 places of the scheduler's round each: every detent has Shift. Before, 14 to 82 % lost it.
TEST(TurnsInOrder, AButtonLetGoRightAfterATurnIsHeldForAllOfIt) {
	if (!ready) {
		return;
	}
	for (int gapMs : {0, 5, 10, 20}) {
		int had = 0;
		int lost = 0;
		for (int i = 0; i < 20; i++) {
			openClipView();
			shift(true);
			runFirmware(4);
			time->run(0.0005 * (i + 1));
			int const colors = getCurrentInstrumentClip()->colourOffset;
			int const rows = getCurrentInstrumentClip()->yScroll;
			turn(kSevenDetents);
			link->pump();
			if (gapMs > 0) {
				time->run(gapMs / 1e3);
			}
			shift(false);
			runFirmware();
			had += std::abs(getCurrentInstrumentClip()->colourOffset - colors);
			lost += std::abs(getCurrentInstrumentClip()->yScroll - rows);
			CHECK_FALSE(Buttons::isButtonPressed(deluge::hid::button::SHIFT));
		}
		CHECK_EQUAL(7 * 20, had);
		CHECK_EQUAL(0, lost);
	}
}

// The other way round too: a turn is over before a button pressed after it, and doesn't begin before one pressed before it.
TEST(TurnsInOrder, AButtonPressedRightAfterATurnIsNotHeldForAnyOfIt) {
	if (!ready) {
		return;
	}
	for (int i = 0; i < 20; i++) {
		openClipView();
		time->run(0.0005 * (i + 1));
		int const colors = getCurrentInstrumentClip()->colourOffset;
		int const rows = getCurrentInstrumentClip()->yScroll;
		turn(kSevenDetents);
		shift(true);
		runFirmware();
		CHECK_EQUAL(colors, getCurrentInstrumentClip()->colourOffset);
		CHECK_EQUAL(7, std::abs(getCurrentInstrumentClip()->yScroll - rows));
		shift(false);
		turn(uint8_t(128 - kSevenDetents)); // back
		runFirmware();
		CHECK_EQUAL(rows, getCurrentInstrumentClip()->yScroll);
	}
}

TEST(TurnsInOrder, ATurnRightAfterAButtonIsPressedHasItFromTheFirstDetent) {
	if (!ready) {
		return;
	}
	for (int i = 0; i < 20; i++) {
		openClipView();
		time->run(0.0005 * (i + 1));
		int const colors = getCurrentInstrumentClip()->colourOffset;
		int const rows = getCurrentInstrumentClip()->yScroll;
		shift(true);
		turn(kSevenDetents);
		shift(false);
		runFirmware();
		CHECK_EQUAL(7, std::abs(getCurrentInstrumentClip()->colourOffset - colors));
		CHECK_EQUAL(rows, getCurrentInstrumentClip()->yScroll);
	}
}

// Pads come first: one pressed while an encoder turns, and goes on turning, is read as soon as without. A turn is some
// 8 detents a message here, a message every 5 ms.
TEST(TurnsInOrder, APadIsNotHeldUpByATurningEncoder) {
	if (!ready) {
		return;
	}
	double longest = 0;
	for (int i = 0; i < 20; i++) {
		openClipView();
		time->run(0.0005 * (i + 1));
		turn(i % 2 != 0 ? 63 : 65);
		link->fromPush({0x90, kFirstStep, 100});
		link->pump();
		double const waited = until([] { return matrixDriver.isPadPressed(0, 0); });
		longest = std::max(longest, waited);
		link->fromPush({0x80, kFirstStep, 0});
		runFirmware(20);
		CHECK_FALSE(matrixDriver.isPadPressed(0, 0));
	}
	printf("a pad right after a turn: read after %.1f ms at most\n", longest * 1e3);
	CHECK(longest <= 2 * kReads);
}

// A pad after a button let go after a turn does wait, or it would be pressed with the button: for as many of the encoder
// task's runs as there are detents.
TEST(TurnsInOrder, APadAfterAButtonLetGoAfterATurnWaitsOnlyForThatTurn) {
	if (!ready) {
		return;
	}
	double longest = 0;
	for (int i = 0; i < 20; i++) {
		openClipView();
		shift(true);
		runFirmware(4);
		time->run(0.0005 * (i + 1));
		turn(kSevenDetents);
		shift(false);
		link->fromPush({0x90, kFirstStep, 100});
		turn(kSevenDetents); // after the pad: nothing waits for it
		link->pump();
		longest = std::max(longest, until([] { return matrixDriver.isPadPressed(0, 0); }));
		CHECK_FALSE(Buttons::isShiftButtonPressed());
		link->fromPush({0x80, kFirstStep, 0});
		runFirmware(20);
	}
	printf("a pad after Shift let go after a turn of 7: read after %.1f ms at most\n", longest * 1e3);
	CHECK(longest <= 0.007 * 2 + 4 * kReads); // the detents, then Shift's two bytes and the pad's
}

// A gold knob's turn, whose edges still come from its pins, is over too before the step held for it is let go.
TEST(TurnsInOrder, AStepIsHeldForAllOfAGoldKnobsTurn) {
	if (!ready) {
		return;
	}
	openClipView();
	for (int i = 0; i < 20; i++) {
		link->fromPush({0x90, kFirstStep, 100});
		runFirmware(2);
		time->run(0.0005 * (i + 1));
		link->fromPush({0xB0, 72, 32}); // Track encoder 2, 4 detents: 18 changes of the pins
		link->fromPush({0x80, kFirstStep, 0});
		link->pump();
		time->run(0.003);
		CHECK(host_encoder_pins::turning());
		double const waited = until([] { return !matrixDriver.isPadPressed(0, 0); });
		CHECK_FALSE(host_encoder_pins::turning());
		CHECK_FALSE(deluge::hid::encoders::mod0.pending());
		CHECK(waited < 0.06);
		runFirmware(2);
	}
}

// While the card is busy the firmware takes no turns: a release waits for one only so long, and the pads behind it with it.
TEST(TurnsInOrder, AReleaseWaitsForATurnTheFirmwareDoesntTakeOnlySoLong) {
	if (!ready) {
		return;
	}
	openClipView();
	link->fromPush({0x90, kFirstStep, 100});
	runFirmware(4);
	CHECK(matrixDriver.isPadPressed(0, 0));
	link->fromPush({0xB0, 77, 16}); // the X encoder, which the firmware leaves alone while the card is busy
	link->fromPush({0x80, kFirstStep, 0});
	link->pump();
	uint32_t const before = serial_ports::picBytesRead();
	sdRoutineLock = true;
	double const waited = until([before] { return serial_ports::picBytesRead() != before; });
	sdRoutineLock = false;
	CHECK(waited >= 0.09);
	CHECK(waited <= 0.13);
	runFirmware();
	CHECK_FALSE(matrixDriver.isPadPressed(0, 0));
}
