// A clip's solo, ended at the bar and at once (engine patch 0076). Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/clip/clip.h"
#include "playback/mode/session.h"

using namespace sampled_song;

TEST_GROUP(Unsolo) {
	void teardown() override {
		if (playbackHandler.playbackState) {
			playbackHandler.endPlayback();
		}
		currentUIMode = UI_MODE_NONE;
	}
	/// Three synths' clips of a bar, 2 s, that play, in the song view.
	void playThree(MainLoop& loop) {
		SongFile song(120);
		for (int note : {60, 64, 67}) {
			song.synth("type=\"sine\"", "", SongFile::row(note, {{0, 90}}));
		}
		loadSong(song);
		changeRootUI(&sessionView);
		loop.run(0.1);
		playbackHandler.playButtonPressed(0);
		loop.run(0.3);
	}
	/// The horizontal encoder held and this clip's status pad: at the bar, or with Shift at once.
	static void soloPad(int clip, bool atOnce) {
		using namespace deluge::hid::button;
		int const row = clip - currentSong->songViewYScroll;
		Buttons::buttonAction(X_ENC, true, false);
		Buttons::buttonAction(SHIFT, atOnce, false);
		sessionView.padAction(kDisplayWidth, row, 127);
		sessionView.padAction(kDisplayWidth, row, 0);
		Buttons::buttonAction(SHIFT, false, false);
		Buttons::buttonAction(X_ENC, false, false);
	}
	static Clip* clip(int which) { return currentSong->sessionClips.getClipAtIndex(which); }
};

// A solo that is to end at the bar, ended at once: the clip was still armed. That meant to stop now, and it did, at the bar.
TEST(Unsolo, OneArmedToEndAndEndedAtOncePlaysOn) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	playThree(loop);
	soloPad(0, true);
	CHECK(clip(0)->soloingInSessionMode);
	loop.run(0.2);
	soloPad(0, false);
	CHECK(clip(0)->armState != ArmState::OFF);
	loop.run(0.2);
	soloPad(0, true);
	CHECK_FALSE(clip(0)->soloingInSessionMode);
	loop.run(2.5); // over the bar's end
	for (int i = 0; i < 3; i++) {
		CHECK(currentSong->isClipActive(clip(i)));
	}
}

// With another clip soloed too and this one off otherwise, it meant to start: the clip was on once the other's solo was over.
TEST(Unsolo, OneThatWasOffIsOffAgain) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	playThree(loop);
	session.toggleClipStatus(clip(0), nullptr, true, 0); // off
	CHECK_FALSE(clip(0)->activeIfNoSolo);
	soloPad(1, true);
	soloPad(0, true);
	CHECK(clip(0)->soloingInSessionMode);
	soloPad(0, false);
	soloPad(0, true);
	CHECK_FALSE(clip(0)->soloingInSessionMode);
	loop.run(2.5);
	CHECK(clip(1)->soloingInSessionMode);
	CHECK_FALSE(clip(0)->activeIfNoSolo);
}
