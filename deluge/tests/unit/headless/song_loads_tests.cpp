// What is played on the Push 2 while a song loads is forgotten: the new song starts as it was saved (Eric, 2026-12-24;
// song_loads.h). From the Push 2 through to the running firmware. The commands' part of it is in command_path_tests.cpp.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path_engine.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/views/instrument_clip_view.h"
#include "headless_song.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "hid/led/pad_leds.h"
#include "hid/matrix/matrix_driver.h"
#include "host_main.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note_row.h"
#include "note_repeat_engine.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "push_on_link.h"
#include "simulated_time.h"
#include <cstdlib>
#include <memory>
#include <optional>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

namespace {
constexpr uint8_t kPad = 36 + 8 * 5 + 2; // Pad (2, 5): no note there in the card's song
constexpr uint8_t kPlay = 85;
constexpr uint8_t kShift = 49;
constexpr uint8_t kNote = 50;
constexpr uint8_t kVertical = 78;
constexpr uint8_t kPageRight = 63;
} // namespace

TEST_GROUP(SongLoads) {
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
		note_repeat::install();
		command_path::install();
		load();
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		command_path::uninstall();
		note_repeat::uninstall();
		link.reset();
		time.reset();
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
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
	void load() {
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		runFirmware();
		CHECK(getRootUI() == &instrumentClipView);
		ready = true;
	}
	void button(uint8_t cc, bool down) { link->fromPush({0xB0, cc, uint8_t(down ? 127 : 0)}); }
	void pad(bool down) { link->fromPush({uint8_t(down ? 0x90 : 0x80), kPad, uint8_t(down ? 100 : 0)}); }
	static bool padDown() { return matrixDriver.isPadPressed(2, 5); }
	static int notes() {
		InstrumentClip* clip = getCurrentInstrumentClip();
		int count = 0;
		for (int i = 0; i < clip->noteRows.getNumElements(); i++) {
			count += clip->noteRows.getElement(i)->notes.getNumElements();
		}
		return count;
	}
};

TEST(SongLoads, PadsAndButtonsPressedMeanwhileAreForgotten) {
	if (!ready) {
		return;
	}
	int const saved = notes();
	pad(true);
	button(kPlay, true);
	button(kPlay, false);
	pad(false);
	button(kShift, true);
	link->pump();
	load();
	CHECK_EQUAL(saved, notes());
	CHECK_FALSE(padDown());
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	CHECK_FALSE(Buttons::isShiftButtonPressed());
	button(kShift, false); // let go only now: of a press that never was
	runFirmware();
	CHECK_FALSE(Buttons::isShiftButtonPressed());
	pad(true); // and from now on they count
	runFirmware();
	CHECK_TRUE(padDown());
	pad(false);
	runFirmware();
	CHECK_EQUAL(saved + 1, notes());
}

// That nothing is held (surface_core.h, Core::tick()) among them: what is pressed after it is forgotten all the same.
TEST(SongLoads, WhatIsPressedAfterNothingWasHeldIsForgottenToo) {
	if (!ready) {
		return;
	}
	int const saved = notes();
	pad(true);
	pad(false);
	link->panel().nothingHeld();
	pad(true);
	pad(false);
	button(kPlay, true);
	button(kPlay, false);
	link->panel().nothingHeld();
	button(kShift, true);
	link->pump();
	load();
	CHECK_EQUAL(saved, notes());
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	CHECK_FALSE(Buttons::isShiftButtonPressed());
	button(kShift, false);
	pad(true);
	runFirmware();
	CHECK_TRUE(padDown());
	pad(false);
	runFirmware();
	CHECK_EQUAL(saved + 1, notes());
}

// A pad pressed meanwhile and let go once the song is there, then pressed again.
TEST(SongLoads, ThePressOfAPadLetGoAfterwardsIsForgottenWithItsRelease) {
	if (!ready) {
		return;
	}
	int const saved = notes();
	pad(true);
	link->pump();
	load();
	CHECK_FALSE(padDown());
	pad(false);
	pad(true);
	pad(false);
	runFirmware();
	CHECK_FALSE(padDown());
	CHECK_EQUAL(saved + 1, notes());
}

// What was held before the load, and is let go during it, is let go: nothing stays down in the new song.
TEST(SongLoads, WhatWasHeldBeforeIsLetGo) {
	if (!ready) {
		return;
	}
	button(kShift, true);
	runFirmware(3);
	CHECK_TRUE(Buttons::isButtonPressed(deluge::hid::button::SHIFT));
	button(kShift, false);
	link->pump();
	load();
	CHECK_FALSE(Buttons::isButtonPressed(deluge::hid::button::SHIFT));
	CHECK_FALSE(Buttons::isShiftButtonPressed());
}

TEST(SongLoads, AnEncoderTurnedMeanwhileIsForgotten) {
	if (!ready) {
		return;
	}
	int const saved = getCurrentInstrumentClip()->yScroll;
	link->fromPush({0xB0, kVertical, 56});
	link->pump();
	load();
	CHECK_EQUAL(saved, getCurrentInstrumentClip()->yScroll);
	link->fromPush({0xB0, kVertical, 8});
	runFirmware();
	CHECK_EQUAL(1, std::abs(getCurrentInstrumentClip()->yScroll - saved));
}

// What follows a Page waits on the Push's side until the firmware has done the scroll, which it can't while it loads: it is
// forgotten all the same, a turn too, and what was held before is let go.
TEST(SongLoads, WhatFollowsAPageScrolledMeanwhileIsForgottenWithIt) {
	if (!ready) {
		return;
	}
	int const saved = notes();
	int const row = getCurrentInstrumentClip()->yScroll;
	button(kShift, true);
	runFirmware(3);
	button(kPageRight, true);
	button(kPageRight, false);
	button(kShift, false);
	pad(true);
	pad(false);
	link->fromPush({0xB0, kVertical, 56});
	button(kPlay, true);
	link->pump();
	load();
	CHECK_EQUAL(saved, notes());
	CHECK_EQUAL(row, getCurrentInstrumentClip()->yScroll);
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	CHECK_FALSE(Buttons::isShiftButtonPressed());
	button(kPlay, false); // of a press that never was
	pad(true);
	pad(false);
	runFirmware();
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	CHECK_EQUAL(saved + 1, notes());
}

// Note view's pads take another way, note repeat's.
TEST(SongLoads, APadPlayedInNoteViewMeanwhileIsForgotten) {
	if (!ready) {
		return;
	}
	int const saved = notes();
	button(kNote, true);
	button(kNote, false);
	runFirmware();
	CHECK(getRootUI() == &deluge::gui::keyboardScreen);
	pad(true);
	link->pump();
	load();
	CHECK_FALSE(padDown());
	pad(false);
	runFirmware();
	CHECK_FALSE(padDown());
	CHECK_EQUAL(saved, notes());
}
