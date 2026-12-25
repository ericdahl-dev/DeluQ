// What a view's animations leave behind when they end: the view they were going to, able to be used.
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/context_menu/clear_song.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/session_view.h"
#include "host_audio.h"
#include "serial_test_peer.h"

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
