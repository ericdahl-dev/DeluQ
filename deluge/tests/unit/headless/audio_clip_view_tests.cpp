// An audio clip's own view, by its buttons and pads.
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/ui/browser/sample_browser.h"
#include "gui/ui/sound_editor.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "host_audio.h"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/clip/audio_clip.h"
#include "serial_test_peer.h"

using namespace sampled_song;

TEST_GROUP(AudioClipViewByHand){};

// Shift and the pad of an oscillator's sample browse for an audio clip's too. It has no sound, whose oscillator the menu
// looked for all the same (engine patch 0037).
TEST(AudioClipViewByHand, ShiftAndTheBrowsePadBrowseForItsSample) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile().audioClip(putWav("BROWSED", 0.5, sine(300)), 0, 22050, 192));
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(0);
	currentSong->setCurrentClip(clip);
	changeRootUI(&audioClipView);
	host_main::run(0.1);
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	auto const shift = static_cast<uint8_t>(deluge::hid::button::SHIFT);
	for (int const column : {0, 1}) {
		soundEditor.currentSound = nullptr; // as after a start, when no sound was looked at before
		soundEditor.currentMultiRange = nullptr;
		serial_test_peer::press(pic, shift);
		host_main::run(0.05);
		CHECK(Buttons::isShiftButtonPressed());
		audioClipView.padAction(column, 5, 127);
		POINTERS_EQUAL(&sampleBrowser, getCurrentUI());
		audioClipView.padAction(column, 5, 0);
		serial_test_peer::release(pic, shift);
		host_main::run(0.1);
		POINTERS_EQUAL(&static_cast<AudioClip*>(clip)->sampleControls, soundEditor.currentSampleControls);
		while (getCurrentUI() != getRootUI()) {
			getCurrentUI()->close();
		}
	}
	changeRootUI(&sessionView);
	host_main::run(0.1);
}

// An undo of something done in the song view goes back there, and the current clip is again what it was then: another
// one, while the audio clip's view still closes (engine patch 0038).
TEST(AudioClipViewByHand, AnUndoThatLeavesItDrawsNoClipThatIsNotThere) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	std::string const file = putWav("LEFT", 0.5, sine(300));
	loadSong(SongFile()
	             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}}))
	             .audioClip(file, 0, 22050, 192));
	Clip* const synths = currentSong->sessionClips.getClipAtIndex(0);
	Clip* const audio = currentSong->sessionClips.getClipAtIndex(1);
	CHECK(synths->type == ClipType::INSTRUMENT && audio->type == ClipType::AUDIO);
	changeRootUI(&sessionView);
	currentSong->setCurrentClip(synths);
	host_main::run(0.1);
	actionLogger.deleteAllLogs();
	Action* const action = actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	CHECK(action != nullptr);
	action->recordClipLengthChange(synths, synths->loopLength);
	actionLogger.closeAction(ActionType::MISC);

	currentSong->setCurrentClip(audio);
	changeRootUI(&audioClipView);
	// An animation is timed by the audio, and waits while what the pads are sent isn't read.
	CHECK(host_audio::start("null"));
	serial_ports::Plug pic(serial_ports::Item::pic);
	auto const run = [&pic](int hundredths) {
		for (int i = 0; i < hundredths; i++) {
			serial_test_peer::drainAll(pic, UART_ITEM_PIC);
			serial_test_peer::drainAll(pic, UART_ITEM_PIC_PADS);
			host_main::run(0.01);
		}
	};
	auto const runUntilStill = [&run] { // the audio may be slower than the time that passes
		for (int i = 0; i < 1500 && currentUIMode != UI_MODE_NONE; i++) {
			run(1);
		}
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
		POINTERS_EQUAL(&sessionView, getRootUI());
	};
	run(10);
	sessionView.transitionToSessionView(); // left by itself first
	LONGS_EQUAL(UI_MODE_AUDIO_CLIP_COLLAPSING, currentUIMode);
	runUntilStill();

	changeRootUI(&audioClipView);
	run(10);
	actionLogger.undo();
	LONGS_EQUAL(UI_MODE_AUDIO_CLIP_COLLAPSING, currentUIMode);
	POINTERS_EQUAL(synths, getCurrentClip());
	uiNeedsRendering(&audioClipView);
	runUntilStill();
	host_audio::stop();
}
