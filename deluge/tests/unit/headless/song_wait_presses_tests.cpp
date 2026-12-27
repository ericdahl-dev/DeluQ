// What the player presses while a loaded song waits for the playing one's loop to end (LoadSongUI::performLoad()). The wait
// ended as soon as the UI mode was no longer one of its own two, so a press that changed the mode had the old song deleted
// while it still played (engine patch 0086). Each test presses real buttons and pads, through the PIC's port, while the wait
// is on, and looks that the old song plays to its launch and the new one then starts, untouched.
#include "sampled_song.h"
#include "OSLikeStuff/scheduler_api.h"
#include "command_path_engine.h"
#include "deluq_instance.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/performance_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "hid/encoders.h"
#include "hid/matrix/matrix_driver.h"
#include "hid/matrix/pad.h"
#include "host_audio.h"
#include "load_question.h"
#include "model/action/action_logger.h"
#include "model/clip/clip.h"
#include "model/clip/instrument_clip.h"
#include "model/favourite/favourite_manager.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "serial_test_peer.h"
#include <algorithm>
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace sampled_song;
using namespace deluge::hid::button;
using deluge::hid::Button;

namespace {
char const* const kPlays = "SONGS/PRESSA.XML";
char const* const kNext = "SONGS/PRESSB.XML"; ///< The one after it in the folder
constexpr int kLoop = 384;                    ///< Ticks, two seconds
constexpr int kLongLoop = 960;                ///< Five, for everything()
constexpr double kTooLong = 10;               ///< Seconds. A wait that doesn't end is ended then, and the test fails

double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// Something the player does, and whether the firmware has heard it.
struct Step {
	std::function<void(serial_ports::Plug&)> act;
	std::function<bool()> heard;
};
using Steps = std::vector<Step>;

Step press(Button button, bool on = true) {
	return {[=](auto& pic) {
		        on ? serial_test_peer::press(pic, uint8_t(button)) : serial_test_peer::release(pic, uint8_t(button));
	        },
	        [=] { return Buttons::isButtonPressed(button) == on; }};
}
Step letGo(Button button) {
	return press(button, false);
}
Step pad(int x, int y, bool on = true) {
	return {[=](auto& pic) {
		        uint8_t const byte = Pad(x, y).toChar();
		        on ? serial_test_peer::press(pic, byte) : serial_test_peer::release(pic, byte);
	        },
	        [=] { return matrixDriver.isPadPressed(x, y) == on; }};
}
Step turn(deluge::hid::encoders::DetentedEncoder& encoder, int detents) {
	return {[&encoder, detents](auto&) { encoder.restore(detents); }, [&encoder] { return !encoder.pending(); }};
}
Step wait(double seconds) {
	return {[](auto&) {}, [seconds, since = 0.0]() mutable {
		        since = since == 0 ? nowSeconds() : since;
		        return nowSeconds() - since >= seconds;
	        }};
}
Step does(std::function<void()> act) {
	return {[act = std::move(act)](auto&) { act(); }, [] { return true; }};
}

/// Every button of the panel but Play, which ends the wait, one after another.
constexpr Button kButtons[] = {AFFECT_ENTIRE, SESSION_VIEW, CLIP_VIEW, KEYBOARD, SYNTH, KIT, MIDI, CV, SCALE_MODE,
                               CROSS_SCREEN_EDIT, BACK, LOAD, SAVE, LEARN, TAP_TEMPO, SYNC_SCALING, TRIPLETS, RECORD, MOD7,
                               X_ENC, Y_ENC, MOD_ENCODER_0, MOD_ENCODER_1, SELECT_ENC, TEMPO_ENC, SHIFT};

/// Each of them, a few pads of each kind, and the encoders' turns: alone, with Shift held and with the X encoder held.
Steps everything() {
	Steps all;
	for (std::optional<Button> const held : {std::optional<Button>{}, std::optional<Button>{SHIFT}, std::optional<Button>{X_ENC}}) {
		if (held) {
			all.push_back(press(*held));
		}
		for (Button const button : kButtons) {
			if (!held || button != *held) {
				all.push_back(press(button));
				all.push_back(letGo(button));
			}
		}
		for (auto const& [x, y] : {std::pair{0, 0}, {3, 4}, {15, 7}, {16, 7}, {16, 0}, {17, 7}, {17, 4}, {17, 0}}) {
			all.push_back(pad(x, y));
			all.push_back(pad(x, y, false));
		}
		for (auto* const encoder : {&deluge::hid::encoders::scrollX, &deluge::hid::encoders::scrollY}) {
			all.push_back(turn(*encoder, 1));
			all.push_back(turn(*encoder, -1));
		}
		if (held) {
			all.push_back(letGo(*held));
		}
	}
	return all;
}

/// What is seen of the wait, from a task beside it.
struct Watch {
	Steps steps;
	size_t next = 0;
	bool acted = false;       ///< steps[next] is done, and not heard yet
	bool mayChange = false;   ///< The steps are to end the wait, or move the launch
	Song* old = nullptr;
	double since = 0;         ///< When the wait began; 0 before it
	int64_t launch = 0;       ///< The tick the new song is to start at
	int64_t last = 0;         ///< The tick the old song was last seen to play at
	int moved = 0;            ///< How often that launch was another at a look
	int otherMode = 0;        ///< How often the wait's mode was gone at a look
	int views = 0;            ///< How often a view was open at a look: there is none in the wait
	bool tooLong = false;
	serial_ports::Plug* pic = nullptr;
} watch;

void look() {
	serial_test_peer::drainAll(*watch.pic, UART_ITEM_PIC);
	serial_test_peer::drainAll(*watch.pic, UART_ITEM_PIC_PADS);
	if (currentSong != watch.old || preLoadedSong == nullptr || !preLoadedSongIsComplete) {
		return;
	}
	watch.views += getRootUI() != nullptr;
	watch.since = watch.since == 0 ? nowSeconds() : watch.since;
	if (nowSeconds() - watch.since > kTooLong) {
		watch.tooLong = true;
		playbackHandler.endPlayback();
		return;
	}
	bool const armed = isUIModeActive(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED);
	watch.otherMode += !armed && !isUIModeActive(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_UNARMED);
	if (session.launchEventAtSwungTickCount != 0) {
		watch.launch = watch.launch == 0 ? session.launchEventAtSwungTickCount : watch.launch;
		watch.moved += session.launchEventAtSwungTickCount != watch.launch;
	}
	watch.last = playbackHandler.getActualSwungTickCount();
	if (watch.next == watch.steps.size()) {
		return;
	}
	if (!std::exchange(watch.acted, true)) {
		watch.steps[watch.next].act(*watch.pic);
	}
	else if (watch.steps[watch.next].heard()) {
		watch.next++;
		watch.acted = false;
	}
}

/// How the next song is chosen.
enum class How { midi, browser, browserLoadHeld, pushAnswer };
} // namespace

TEST_GROUP(SongWaitPresses) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	serial_ports::Plug* pic = nullptr;
	int loop_ = kLoop;

	void teardown() override {
		if (!card) {
			return;
		}
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
		performanceView.defaultEditingMode = performanceView.editingParam = false; // Shift and Keyboard there
		command_path::uninstall();
		host_audio::stop();
		delete pic;
	}
	/// Two songs, a synth and an audio clip in each, the first one playing, and this view of its open.
	void playIn(UI& view, int loop = kLoop, int clip = 0,
	            SessionLayoutType layout = SessionLayoutType::SessionLayoutTypeRows) {
		loop_ = loop;
		std::string const wav = putWav("PRESS", 0.5, sine(300));
		std::string const text = SongFile(120)
		                             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 192}}), loop)
		                             .audioClip(wav, 0, 22050, loop)
		                             .text();
		writeCardFile(kPlays, text.data(), text.size());
		writeCardFile(kNext, text.data(), text.size());
		loadSong(kPlays);
		currentSong->sessionLayout = layout;
		currentSong->setCurrentClip(currentSong->sessionClips.getClipAtIndex(clip));
		changeRootUI(&sessionView);
		pic = new serial_ports::Plug(serial_ports::Item::pic);
		CHECK(host_audio::start("null"));
		playbackHandler.setupPlaybackUsingInternalClock();
		changeRootUI(&view); // once the clips play: from the arranger its own arrangement would, which is empty
		settle(20);
	}
	void settle(int hundredths) {
		for (int i = 0; i < hundredths; i++) {
			serial_test_peer::drainAll(*pic, UART_ITEM_PIC);
			serial_test_peer::drainAll(*pic, UART_ITEM_PIC_PADS);
			host_main::run(0.01);
		}
	}
	/// The song browser, on the next song, and its keys on the pads.
	void browse() {
		String name;
		name.set(&currentSong->name);
		currentSong->setSongFullPath(kNext);
		CHECK(openUI(&loadSongUI));
		currentSong->name.set(&name);
		for (int i = 0; i < 100 && currentUIMode != UI_MODE_NONE; i++) {
			settle(2);
		}
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
		STRCMP_EQUAL("PRESSB", QwertyUI::enteredText.get());
	}
	/// The next song is chosen, and these things done while it waits. Then it plays, from where the old one's loop ended.
	void choose(How how, Steps steps, bool endsTheWait = false) {
		watch = {.steps = std::move(steps), .old = currentSong, .pic = pic};
		TaskID const looker = addRepeatingTask(&look, 50, 0.001, 0.002, 0.005, "player", RESOURCE_NONE);
		static bool chosen;
		chosen = how != How::midi;
		switch (how) {
		case How::midi:
			addOnceTask(
			    [] {
				    loadSongUI.queueLoadNextSongIfAvailable(1);
				    chosen = true;
			    },
			    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
			break;
		case How::browser:
			serial_test_peer::press(*pic, uint8_t(SELECT_ENC));
			serial_test_peer::release(*pic, uint8_t(SELECT_ENC));
			break;
		case How::browserLoadHeld: serial_test_peer::press(*pic, uint8_t(LOAD)); break;
		case How::pushAnswer:
			CHECK(load_question::state().open());
			CHECK(load_question::answer(load_question::Choice::loadAnyway));
			break;
		}
		for (int i = 0; i < 1000 && (!chosen || currentSong == watch.old || getRootUI() == nullptr); i++) {
			host_main::run(0.01); // the load is within one of these, all of it
		}
		removeTask(looker);
		CHECK(watch.since != 0); // it did wait
		LONGS_EQUAL(watch.steps.size(), watch.next);
		CHECK_FALSE(watch.tooLong);
		LONGS_EQUAL(0, watch.otherMode);
		LONGS_EQUAL(0, watch.views);
		if (!endsTheWait) {
			LONGS_EQUAL(0, watch.moved);
			CHECK(playbackHandler.isEitherClockActive());
			// The old song played up to the launch: the last look at it was right before
			CHECK_COMPARE(int(watch.launch - watch.last), <=, 48);
		}
		theNewSongIsUntouched();
	}
	void theNewSongIsUntouched() {
		STRCMP_EQUAL("PRESSB", currentSong->name.get());
		POINTERS_EQUAL(nullptr, preLoadedSong);
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
		CHECK(getRootUI() != nullptr);
		POINTERS_EQUAL(getRootUI(), getCurrentUI());
		LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
		for (int i = 0; i < 2; i++) {
			Clip const* const clip = currentSong->sessionClips.getClipAtIndex(i);
			CHECK_TRUE(clip->activeIfNoSolo);
			CHECK_FALSE(clip->soloingInSessionMode);
			CHECK(clip->armState == ArmState::OFF);
			LONGS_EQUAL(loop_, clip->loopLength);
		}
		settle(10);
		// Undo has nothing of the old song's to undo
		for (bool const on : {true, false}) {
			on ? serial_test_peer::press(*pic, uint8_t(BACK)) : serial_test_peer::release(*pic, uint8_t(BACK));
			settle(3);
		}
		LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
	}
	Steps held(Button button) { return {press(button), wait(0.2), letGo(button)}; }
};

// The horizontal encoder pressed in each kind of view that puts its hold in the mode.
TEST(SongWaitPresses, TheHorizontalEncoderInAClipView) {
	if (!card) {
		return;
	}
	playIn(instrumentClipView);
	choose(How::midi, held(X_ENC));
}
TEST(SongWaitPresses, TheHorizontalEncoderInSongView) {
	if (!card) {
		return;
	}
	playIn(sessionView);
	choose(How::midi, held(X_ENC));
}
TEST(SongWaitPresses, TheHorizontalEncoderInPerformanceView) {
	if (!card) {
		return;
	}
	playIn(performanceView);
	choose(How::midi, held(X_ENC));
}
TEST(SongWaitPresses, TheHorizontalEncoderInAutomationView) {
	if (!card) {
		return;
	}
	playIn(automationView);
	choose(How::midi, held(X_ENC));
}

// Held until the new song plays, it is let go of there, and does nothing to it.
TEST(SongWaitPresses, TheHorizontalEncoderHeldIntoTheNewSong) {
	if (!card) {
		return;
	}
	playIn(sessionView);
	choose(How::midi, {press(X_ENC)});
	serial_test_peer::release(*pic, uint8_t(X_ENC));
	settle(5);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
}

// Scale puts a mode of its own in place of the wait's, and none after.
TEST(SongWaitPresses, ScaleInAClipView) {
	if (!card) {
		return;
	}
	playIn(instrumentClipView);
	choose(How::midi, held(SCALE_MODE));
}

// A note played on the pads.
TEST(SongWaitPresses, ANoteInKeyboardView) {
	if (!card) {
		return;
	}
	playIn(deluge::gui::keyboardScreen);
	choose(How::midi, {pad(4, 3), wait(0.2), pad(4, 3, false)});
}

// Back held leaves the menus, for the view under them. There is none in the wait.
TEST(SongWaitPresses, BackHeldInAMenu) {
	if (!card) {
		return;
	}
	playIn(instrumentClipView);
	CHECK(soundEditor.setup(currentSong->getCurrentClip()));
	CHECK(openUI(&soundEditor));
	settle(5);
	choose(How::midi, {press(BACK), wait(0.7), letGo(BACK), wait(0.1), press(SELECT_ENC), letGo(SELECT_ENC)});
}

// Another song chosen among the favorites, on the browser's top row of pads: its scroll is a mode too.
TEST(SongWaitPresses, AFavoriteInTheBrowser) {
	if (!card) {
		return;
	}
	playIn(sessionView);
	browse();
	serial_test_peer::press(*pic, Pad(3, 0).toChar()); // the keys come up
	serial_test_peer::release(*pic, Pad(3, 0).toChar());
	settle(5);
	CHECK(loadSongUI.isFavouritesVisible());
	favouritesManager.setFavourite(5, FavouritesManager::favouriteDefaultColor, kPlays);
	choose(How::browser, {pad(5, 7), pad(5, 7, false), wait(0.5)});
	favouritesManager.unsetFavourite(5);
}

// LOAD held as the song is chosen: it is armed when LOAD is let go, whatever else is held then.
TEST(SongWaitPresses, LoadHeldAndLetGo) {
	if (!card) {
		return;
	}
	playIn(sessionView);
	browse();
	choose(How::browserLoadHeld, {press(X_ENC), press(Y_ENC), wait(0.2), letGo(LOAD), wait(0.1), letGo(X_ENC), letGo(Y_ENC)});
}

// LOAD held as MIDI chooses the song: the view gets its release, and the new song never started.
TEST(SongWaitPresses, LoadHeldAsMidiChooses) {
	if (!card) {
		return;
	}
	playIn(sessionView);
	serial_test_peer::press(*pic, uint8_t(LOAD));
	settle(5);
	choose(How::midi, {wait(0.1), letGo(LOAD)});
}

// Play in the wait stops the old song, and the new one takes its place at once, stopped. With the horizontal encoder held,
// Play starts from the beginning instead, and that is the new song's.
TEST(SongWaitPresses, PlayEndsTheWait) {
	if (!card) {
		return;
	}
	for (bool const encoder : {false, true}) {
		playIn(sessionView);
		Steps steps{press(PLAY)};
		if (encoder) {
			steps.insert(steps.begin(), press(X_ENC));
		}
		// The song is swapped as Play is heard: nothing is left to look at
		steps.back().heard = [] { return true; };
		choose(How::midi, steps, true);
		CHECK_EQUAL(encoder, playbackHandler.isEitherClockActive());
		for (Button const button : {PLAY, X_ENC}) {
			serial_test_peer::release(*pic, uint8_t(button));
		}
		settle(5);
		host_audio::stop();
		delete std::exchange(pic, nullptr);
	}
}

// The same with LOAD still held, when no launch is scheduled yet, and a mode of its own beside the wait's.
TEST(SongWaitPresses, PlayEndsTheWaitWithLoadHeld) {
	if (!card) {
		return;
	}
	playIn(sessionView);
	browse();
	Steps steps{does([] { enterUIMode(UI_MODE_HORIZONTAL_SCROLL); }), press(PLAY)};
	steps.back().heard = [] { return true; };
	choose(How::browserLoadHeld, steps, true);
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	for (Button const button : {PLAY, LOAD}) {
		serial_test_peer::release(*pic, uint8_t(button));
	}
	settle(5);
}

// Everything on the panel, one after another, in each view the MIDI command can find open.
TEST(SongWaitPresses, EverythingInSongView) {
	if (!card) {
		return;
	}
	playIn(sessionView, kLongLoop);
	choose(How::midi, everything());
}
TEST(SongWaitPresses, EverythingInTheGrid) {
	if (!card) {
		return;
	}
	playIn(sessionView, kLongLoop, 0, SessionLayoutType::SessionLayoutTypeGrid);
	choose(How::midi, everything());
}
TEST(SongWaitPresses, EverythingInTheArranger) {
	if (!card) {
		return;
	}
	playIn(arrangerView, kLongLoop);
	choose(How::midi, everything());
}
TEST(SongWaitPresses, EverythingInPerformanceView) {
	if (!card) {
		return;
	}
	playIn(performanceView, kLongLoop);
	choose(How::midi, everything());
}
TEST(SongWaitPresses, EverythingInAClipView) {
	if (!card) {
		return;
	}
	playIn(instrumentClipView, kLongLoop);
	choose(How::midi, everything());
}
TEST(SongWaitPresses, EverythingInAnAudioClipView) {
	if (!card) {
		return;
	}
	playIn(audioClipView, kLongLoop, 1);
	choose(How::midi, everything());
}
TEST(SongWaitPresses, EverythingInAutomationView) {
	if (!card) {
		return;
	}
	playIn(automationView, kLongLoop);
	choose(How::midi, everything());
}
TEST(SongWaitPresses, EverythingInKeyboardView) {
	if (!card) {
		return;
	}
	playIn(deluge::gui::keyboardScreen, kLongLoop);
	choose(How::midi, everything());
}
TEST(SongWaitPresses, EverythingInAMenu) {
	if (!card) {
		return;
	}
	playIn(instrumentClipView, kLongLoop);
	CHECK(soundEditor.setup(currentSong->getCurrentClip()));
	CHECK(openUI(&soundEditor));
	settle(5);
	choose(How::midi, everything());
}
// And with the song chosen in the browser, by SELECT, and by the answer to the Push's question.
TEST(SongWaitPresses, EverythingInTheBrowser) {
	if (!card) {
		return;
	}
	playIn(sessionView, kLongLoop);
	browse();
	choose(How::browser, everything());
}
TEST(SongWaitPresses, EverythingAfterThePushsAnswer) {
	if (!card) {
		return;
	}
	playIn(sessionView, kLongLoop);
	command_path::install();
	settle(10);
	static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0))->noteRows.getElement(0)->notes.getElement(0)->setLength(48);
	browse();
	for (bool const on : {true, false}) {
		on ? serial_test_peer::press(*pic, uint8_t(SELECT_ENC)) : serial_test_peer::release(*pic, uint8_t(SELECT_ENC));
		settle(3);
	}
	choose(How::pushAnswer, everything());
}

// The horizontal encoder pressed right after the swap, when the old song's view still gets the presses, and the new song has
// no current clip.
TEST(SongWaitPresses, TheHorizontalEncoderWithNoCurrentClip) {
	if (!card) {
		return;
	}
	playIn(instrumentClipView);
	currentSong->setCurrentClip(nullptr);
	POINTERS_EQUAL(nullptr, currentSong->getCurrentClip());
	for (bool const on : {true, false}) {
		LONGS_EQUAL(int(ActionResult::DEALT_WITH), int(instrumentClipView.buttonAction(X_ENC, on, false)));
	}
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	changeRootUI(&sessionView);
}
