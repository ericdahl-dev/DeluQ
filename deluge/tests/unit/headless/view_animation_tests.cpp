// What a view's animations leave behind when they end: the view they were going to, able to be used.
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/context_menu/clear_song.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/clip/audio_clip.h"
#include "model/clip/instrument_clip.h"
#include "model/sample/sample.h"
#include "host_audio.h"
#include "host_encoder_pins.h"
#include "serial_test_peer.h"
#include <array>

using namespace sampled_song;

namespace {
/// The main loop with the sound going and the pads read: an animation is timed by the one and waits for the other.
class Panel {
public:
	Panel() { CHECK(host_audio::start("null")); }
	~Panel() { host_audio::stop(); }
	Panel(Panel const&) = delete;
	Panel& operator=(Panel const&) = delete;
	void run(int hundredths) {
		for (int i = 0; i < hundredths; i++) {
			serial_test_peer::drainAll(pic_, UART_ITEM_PIC);
			serial_test_peer::drainAll(pic_, UART_ITEM_PIC_PADS);
			host_main::run(0.01);
		}
	}
	void tap(deluge::hid::Button button) {
		serial_test_peer::press(pic_, static_cast<uint8_t>(button));
		run(2);
		serial_test_peer::release(pic_, static_cast<uint8_t>(button));
		run(2);
	}
	/// Up to 15 s: in an emulator the sound is slower than the time that passes.
	void runUntilStill() {
		for (int i = 0; i < 1500 && currentUIMode != UI_MODE_NONE; i++) {
			run(1);
		}
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	}

private:
	serial_ports::Plug pic_{serial_ports::Item::pic};
};
} // namespace

TEST_GROUP(ViewAnimation) {
	void teardown() override {
		if (currentSong != nullptr) {
			changeRootUI(&sessionView);
		}
	}
};

// A clip opens into the view it was left in. Shorter than the screen at the song's zoom, it is zoomed in on: an audio clip
// left in its automation view was drawn for that as an instrument's clip (engine patch 0041).
TEST(ViewAnimation, AShortAudioClipOpensIntoItsAutomationView) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile().audioClip(putWav("OPENS", 0.5, sine(300)), 0, 22050, 192));
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(0);
	CHECK(clip->type == ClipType::AUDIO);
	Panel panel;
	for (auto const layout : {SessionLayoutType::SessionLayoutTypeRows, SessionLayoutType::SessionLayoutTypeGrid}) {
		currentSong->sessionLayout = layout;
		changeRootUI(&sessionView);
		clip->onAutomationClipView = true;
		currentSong->xZoom[NAVIGATION_CLIP] = 8 * clip->getMaxZoom();
		panel.run(10);
		sessionView.transitionToViewForClip(clip);
		CHECK(currentUIMode != UI_MODE_NONE);
		panel.runUntilStill();
		POINTERS_EQUAL(&automationView, getRootUI());
		LONGS_EQUAL(clip->getMaxZoom(), currentSong->xZoom[NAVIGATION_CLIP]);
	}
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	clip->onAutomationClipView = false;
}

// A menu opened while the view under it still scrolls sideways: the view stayed in that mode, in which most buttons and
// pads do nothing (engine patch 0042).
TEST(ViewAnimation, AScrollUnderAMenuOpenedMeanwhileEnds) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile().audioClip(putWav("SCROLLS", 0.5, sine(300)), 0, 22050, 384 * 8));
	currentSong->setCurrentClip(currentSong->sessionClips.getClipAtIndex(0));
	currentSong->xZoom[NAVIGATION_CLIP] = 24;
	changeRootUI(&audioClipView);
	Panel panel;
	panel.run(10);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	audioClipView.initiateXScroll(16 * 24);
	CHECK(isUIModeActive(UI_MODE_HORIZONTAL_SCROLL));
	CHECK(deluge::gui::context_menu::clearSong.setupAndCheckAvailability());
	CHECK(openUI(&deluge::gui::context_menu::clearSong));
	panel.runUntilStill();
	POINTERS_EQUAL(&deluge::gui::context_menu::clearSong, getCurrentUI());
	getCurrentUI()->close();
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
}

namespace {
/// A song of a synth's clip and an audio clip, in the song view.
struct SynthAndAudio {
	Clip* synth;
	Clip* audio;
	SynthAndAudio() {
		mountTheCard();
		loadSong(SongFile()
		             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}}))
		             .audioClip(putWav("OTHER", 0.5, sine(300)), 0, 22050, 192));
		synth = currentSong->sessionClips.getClipAtIndex(0);
		audio = currentSong->sessionClips.getClipAtIndex(1);
		changeRootUI(&sessionView);
	}
};
} // namespace

// A clip that begins to record becomes the current one, unless a clip's view is shown. While one was only opening, the
// view opened with another clip than it was opened for (engine patch 0045).
TEST(ViewAnimation, ARecordingThatBeginsAsAClipOpensLeavesItTheCurrentOne) {
	if (noRealCard()) {
		return;
	}
	SynthAndAudio const song;
	Panel panel;
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	for (auto const layout : {SessionLayoutType::SessionLayoutTypeRows, SessionLayoutType::SessionLayoutTypeGrid}) {
		currentSong->sessionLayout = layout;
		changeRootUI(&sessionView);
		panel.run(10);
		sessionView.transitionToViewForClip(song.synth);
		CHECK(currentUIMode != UI_MODE_NONE);
		auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(song.audio);
		song.audio->Clip::beginLinearRecording(stack, 0); // what every clip's does last
		panel.runUntilStill();
		POINTERS_EQUAL(song.synth, getCurrentClip());
		POINTERS_EQUAL(&instrumentClipView, getRootUI());
	}
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	// In the song view, with nothing opening, it does.
	changeRootUI(&sessionView);
	panel.run(10);
	auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(song.audio);
	song.audio->Clip::beginLinearRecording(stack, 0);
	POINTERS_EQUAL(song.audio, getCurrentClip());
}

// An undo of something done in the song view goes back there, and makes the clip that was current then the current one
// again, while the clip's view still closes. The Scale button was still taken for that view's clip (engine patch 0046).
TEST(ViewAnimation, ScalePressedAsAClipClosesDoesNothing) {
	if (noRealCard()) {
		return;
	}
	SynthAndAudio const song;
	currentSong->setCurrentClip(song.audio);
	Panel panel;
	panel.run(10);
	actionLogger.deleteAllLogs();
	Action* const action = actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	CHECK(action != nullptr);
	action->recordClipLengthChange(song.synth, song.synth->loopLength);
	actionLogger.closeAction(ActionType::MISC);
	currentSong->setCurrentClip(song.synth);
	changeRootUI(&instrumentClipView);
	panel.run(10);
	bool const inScaleMode = static_cast<InstrumentClip*>(song.synth)->inScaleMode;
	actionLogger.undo();
	LONGS_EQUAL(UI_MODE_INSTRUMENT_CLIP_COLLAPSING, currentUIMode);
	POINTERS_EQUAL(song.audio, getCurrentClip());
	panel.tap(deluge::hid::button::SCALE_MODE);
	panel.runUntilStill();
	POINTERS_EQUAL(&sessionView, getRootUI());
	CHECK_EQUAL(inScaleMode, static_cast<InstrumentClip*>(song.synth)->inScaleMode);
}

// Nor does a gold knob, which the closing view would turn for that other clip (engine patch 0053).
TEST(ViewAnimation, AGoldKnobTurnedAsAClipClosesDoesNothing) {
	if (noRealCard()) {
		return;
	}
	SynthAndAudio const song;
	currentSong->setCurrentClip(song.audio);
	Panel panel;
	panel.run(10);
	actionLogger.deleteAllLogs();
	Action* const action = actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	CHECK(action != nullptr);
	action->recordClipLengthChange(song.synth, song.synth->loopLength);
	actionLogger.closeAction(ActionType::MISC);
	currentSong->setCurrentClip(song.synth);
	changeRootUI(&instrumentClipView);
	panel.run(10);
	actionLogger.undo();
	LONGS_EQUAL(UI_MODE_INSTRUMENT_CLIP_COLLAPSING, currentUIMode);
	POINTERS_EQUAL(song.audio, getCurrentClip());
	host_encoder_pins::turn(front_panel::Encoder::MOD_0, 2);
	host_encoder_pins::turn(front_panel::Encoder::MOD_1, -2);
	panel.run(3);
	panel.runUntilStill();
	POINTERS_EQUAL(&sessionView, getRootUI());
}

// And the other way round, an audio clip's view that closes: a recording that ends meanwhile tells it that its sample has
// changed, and it looked for that of the other clip (engine patch 0059).
TEST(ViewAnimation, ARecordingThatEndsAsAnAudioClipCloses) {
	if (noRealCard()) {
		return;
	}
	SynthAndAudio const song;
	currentSong->setCurrentClip(song.synth);
	Panel panel;
	panel.run(10);
	actionLogger.deleteAllLogs();
	Action* const action = actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	CHECK(action != nullptr);
	action->recordClipLengthChange(song.synth, song.synth->loopLength);
	actionLogger.closeAction(ActionType::MISC);
	currentSong->setCurrentClip(song.audio);
	changeRootUI(&audioClipView);
	panel.run(10);
	actionLogger.undo();
	LONGS_EQUAL(UI_MODE_AUDIO_CLIP_COLLAPSING, currentUIMode);
	POINTERS_EQUAL(song.synth, getCurrentClip());
	POINTERS_EQUAL(&audioClipView, getRootUI());
	getRootUI()->sampleNeedsReRendering(static_cast<Sample*>(static_cast<AudioClip*>(song.audio)->sampleHolder.audioFile));
	panel.runUntilStill();
	POINTERS_EQUAL(&sessionView, getRootUI());
}
