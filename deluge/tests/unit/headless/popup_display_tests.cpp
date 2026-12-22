// The firmware's popups as text in the snapshot (popup_text.h), through the firmware's own OLED display, as start-up
// makes it (popup_display.h), and its own timers and scheduler: what a drawing thread reads while a popup shows. The
// slot it reads from, on its own, is popup_text_tests.cpp.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "definitions_cxx.hpp"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "popup_text.h"
#include "host_failure.h"
#include "io/debug/log.h"
#include "processing/engines/audio_engine.h"
#include <optional>
#include <string>

using deluge::hid::display::OLED;
using popup_text::Kind;
using popup_text::State;

namespace {
// Long enough for the host's popup task to run, far too short for a popup to time out (800 ms, oled.cpp).
void aMoment() {
	host_main::run(0.1);
}
// This long on the audio clock, which the firmware times its popups by, and which stands still with no sound card: moved
// on as the audio routine would, a twentieth of a second at a time, with the firmware's tasks run in between.
void secondsPass(double seconds) {
	for (int step = 0; step < static_cast<int>(seconds * 20); step++) {
		AudioEngine::audioSampleTimer += kSampleRate / 20;
		host_main::run(0.005);
	}
	aMoment();
}
State shown() {
	return popup_text::slot().read();
}
} // namespace

TEST_GROUP(PopupDisplay) {
	void setup() override {
		bootOnce();
		clear();
	}
	void teardown() override { clear(); }
	static void clear() {
		if (display->have7SEG()) {
			deluge::hid::display::swapDisplayType(); // a test that failed with the emulation on
			aMoment();
		}
		display->removeWorkingAnimation();
		display->cancelPopup();
		aMoment();
	}
};

TEST(PopupDisplay, APopupsTextIsInTheSnapshotAsSoonAsItOpens) {
	display->displayPopup("Clip cleared");
	State const state = shown();
	CHECK(state.kind == Kind::popup);
	STRCMP_EQUAL("Clip cleared", state.text.data());
	CHECK_FALSE(state.persistent);
}

TEST(PopupDisplay, ANewTextReplacesTheOneThatShows) {
	display->displayPopup("Swing: 50", 3, false, 255, 1, PopupType::SWING);
	uint32_t const first = shown().changes;
	aMoment();
	display->displayPopup("Swing: 51", 3, false, 255, 1, PopupType::SWING);
	STRCMP_EQUAL("Swing: 51", shown().text.data());
	CHECK(shown().changes != first);
}

TEST(PopupDisplay, APopupThatStaysTheSameIsNoChange) {
	display->popupText("Held");
	uint32_t const first = shown().changes;
	aMoment();
	CHECK_EQUAL(first, shown().changes);
}

TEST(PopupDisplay, APopupIsGoneOnceItTimesOut) {
	display->displayPopup("Clip cleared");
	secondsPass(0.5);
	CHECK(shown().kind == Kind::popup);
	secondsPass(0.5);
	CHECK(shown().kind == Kind::none);
	STRCMP_EQUAL("", shown().text.data());
}

TEST(PopupDisplay, APopupIsGoneAsSoonAsItIsCanceled) {
	display->displayPopup("Clip cleared");
	display->cancelPopup();
	CHECK(shown().kind == Kind::none);
	STRCMP_EQUAL("", shown().text.data());
}

// As the views take one away when its button is let go: not through the display, so seen by the task.
TEST(PopupDisplay, APopupTheFirmwareTakesAwayPastTheDisplayIsGoneAMomentLater) {
	display->popupText("Section 3");
	aMoment();
	CHECK(shown().kind == Kind::popup);
	OLED::removePopup();
	aMoment();
	CHECK(shown().kind == Kind::none);
}

TEST(PopupDisplay, APersistentPopupStaysPastTheTimeout) {
	display->popupText("Probability: 50%", PopupType::PROBABILITY);
	secondsPass(1.2);
	CHECK(shown().kind == Kind::popup);
	CHECK(shown().persistent);
	STRCMP_EQUAL("Probability: 50%", shown().text.data());
	display->displayPopup("Hold", 0); // no flashes: persistent too
	secondsPass(1.2);
	CHECK(shown().persistent);
	STRCMP_EQUAL("Hold", shown().text.data());
}

TEST(PopupDisplay, ATemporaryTextTimesOut) {
	display->popupTextTemporary("Quantize", PopupType::QUANTIZE);
	CHECK_FALSE(shown().persistent);
	STRCMP_EQUAL("Quantize", shown().text.data());
	secondsPass(1.0);
	CHECK(shown().kind == Kind::none);
}

TEST(PopupDisplay, EachPopupSaysTheFirmwaresType) {
	for (PopupType const type :
	     {PopupType::GENERAL, PopupType::LOADING, PopupType::PROBABILITY, PopupType::ITERANCE, PopupType::FILL,
	      PopupType::SWING, PopupType::TEMPO, PopupType::QUANTIZE, PopupType::THRESHOLD_RECORDING_MODE}) {
		display->popupText("Text", type);
		aMoment();
		CHECK(shown().kind == Kind::popup);
		CHECK_EQUAL(static_cast<int32_t>(type), shown().type);
		STRCMP_EQUAL("Text", shown().text.data());
	}
}

// The overloads the firmware calls with a number, and with a seven-segment and an OLED text.
TEST(PopupDisplay, ANumberAndAShortAndLongTextAreShownAsTheOledShowsThem) {
	display->displayPopup(uint8_t{42});
	STRCMP_EQUAL("42", shown().text.data());
	char const* shortLong[2] = {"LEN", "Length"};
	display->displayPopup(shortLong);
	STRCMP_EQUAL("Length", shown().text.data());
}

TEST(PopupDisplay, AnErrorsMessageIsAPopup) {
	display->displayError(Error::SD_CARD_FULL);
	CHECK(shown().kind == Kind::popup);
	STRCMP_EQUAL("SD card full", shown().text.data());
}

TEST(PopupDisplay, ANotificationIsItsNameAndValueUntilItTimesOut) {
	display->displayNotification("Attack", "25");
	CHECK(shown().kind == Kind::notification);
	STRCMP_EQUAL("Attack: 25", shown().text.data());
	display->displayNotification("Reverse", std::nullopt);
	STRCMP_EQUAL("Reverse", shown().text.data());
	secondsPass(1.5); // longer than a popup's timeout, shorter than a notification's 2 s
	CHECK(shown().kind == Kind::notification);
	secondsPass(1.0);
	CHECK(shown().kind == Kind::none);
}

TEST(PopupDisplay, TheLoadingAnimationIsItsTextUntilItIsRemoved) {
	display->displayLoadingAnimationText("Loading");
	secondsPass(1.2);
	CHECK(shown().kind == Kind::working);
	CHECK(shown().persistent);
	STRCMP_EQUAL("Loading", shown().text.data());
	display->removeLoadingAnimation();
	CHECK(shown().kind == Kind::none);
}

// As saving a preset starts it: not through the display, so its word isn't known, and never an older text's.
TEST(PopupDisplay, TheAnimationStartedPastTheDisplayHasNoText) {
	display->displayNotification("Attack", "25");
	OLED::displayWorkingAnimation("Saving");
	aMoment();
	CHECK(shown().kind == Kind::working);
	STRCMP_EQUAL("", shown().text.data());
}

// The animation's timer keeps the strip up, and the OLED can't say which of the two it drew last.
TEST(PopupDisplay, ANotificationOverTheAnimationHasNoText) {
	display->displayLoadingAnimationText("Loading");
	display->displayNotification("Attack", "25");
	aMoment();
	CHECK(shown().kind == Kind::working);
	STRCMP_EQUAL("", shown().text.data());
	display->removeLoadingAnimation();
	CHECK(shown().kind == Kind::none);
}

// The OLED keeps a popup, such as an error as a file is read, over the animation.
TEST(PopupDisplay, APopupThatShowsStaysWhenLoadingStarts) {
	display->displayPopup("Can't read file");
	display->displayLoadingAnimationText("Loading");
	CHECK(shown().kind == Kind::popup);
	STRCMP_EQUAL("Can't read file", shown().text.data());
}

TEST(PopupDisplay, ATextLongerThanTheFieldIsCutAndSaysSo) {
	std::string const text = "The sample " + std::string(200, 'a') + " is missing";
	display->displayPopup(text.c_str());
	CHECK(shown().truncated);
	STRCMP_EQUAL(("The sample " + std::string(116, 'a')).c_str(), shown().text.data()); // 127 bytes
}

// The seven-segment emulation (a community feature) deletes the OLED display and, turned off, makes a new one.
TEST(PopupDisplay, PopupsAreReadAgainAfterTheSevenSegmentEmulation) {
	display->popupText("Held");
	deluge::hid::display::swapDisplayType();
	CHECK(display->have7SEG());
	aMoment();
	CHECK(shown().kind == Kind::none);
	display->displayPopup("SEG");
	aMoment();
	CHECK(shown().kind == Kind::none);
	display->cancelPopup();
	deluge::hid::display::swapDisplayType();
	CHECK(display->haveOLED());
	aMoment();
	CHECK(shown().kind == Kind::popup); // the OLED held it all along, but its text is gone
	STRCMP_EQUAL("", shown().text.data());
	display->displayPopup("Back");
	STRCMP_EQUAL("Back", shown().text.data());
}

// Ticket 1xh6b3ca: the firmware freezing with an error (FREEZE_WITH_ERROR) on the host. The Deluge shows the code and
// waits for the select knob; the host hasn't got the OLED's SPI and DMA registers or the knob, so it shows the code as
// a freeze, says it, and stops the process, through the host's failure path (a test sees it as a failure it can catch).
TEST(PopupDisplay, AFreezeShowsItsCodeAndStopsThroughTheHostsFailure) {
	struct Stopped {
		std::string message;
	};
	auto const hook = firmware_host::failureHook;
	firmware_host::failureHook = [](char const* message) { throw Stopped{message}; };
	std::optional<std::string> stopped;
	try {
		freezeWithError("E999");
	}
	catch (Stopped const& stop) {
		stopped = stop.message;
	}
	firmware_host::failureHook = hook;
	CHECK(stopped.has_value());
	CHECK(stopped->find("E999") != std::string::npos);
	CHECK(shown().kind == Kind::freeze);
	STRCMP_EQUAL("E999", shown().text.data());
}
