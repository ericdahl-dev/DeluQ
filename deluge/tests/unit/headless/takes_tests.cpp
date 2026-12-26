// Takes of a clip, made in the song view with Record held and a clip's pad, and what else is pressed about them
// (engine patches 0074 and 0078). Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/clip/audio_clip.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/output.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"

using namespace sampled_song;
using namespace deluge::hid::button;

namespace {
void press(deluge::hid::Button button, bool on) {
	Buttons::buttonAction(button, on, false);
}
int row(int clip) {
	return clip - currentSong->songViewYScroll;
}
} // namespace

TEST_GROUP(Takes) {
	/// Two synths' clips of a bar, 2 s, that play, in the song view, and a take asked for below the first: the song's clip 0.
	void aTakeOfTheFirst(MainLoop& loop) {
		loadSong(SongFile(120)
		             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}}))
		             .synth("type=\"sine\"", "", SongFile::row(64, {{0, 90}})));
		changeRootUI(&sessionView);
		loop.run(0.1);
		playbackHandler.playButtonPressed(0);
		loop.run(0.5);
		// The pad pressed is that of the row below the clip's
		press(RECORD, true);
		sessionView.padAction(3, row(-1), 127);
		sessionView.padAction(3, row(-1), 0);
		press(RECORD, false);
		LONGS_EQUAL(3, currentSong->sessionClips.getNumElements());
		CHECK(currentSong->sessionClips.getClipAtIndex(0)->isPendingOverdub);
	}
	void teardown() override {
		if (playbackHandler.playbackState) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
		currentUIMode = UI_MODE_NONE;
	}
};

// Soloing deletes the takes that wait to begin, as there are none during a solo. The clip to be soloed was one, and it was
// soloed all the same: crash.
TEST(Takes, OneThatWaitsIsGoneWhenItIsSoloed) {
	if (noRealCard()) {
		return;
	}
	for (bool const atOnce : {false, true}) {
		MainLoop loop;
		aTakeOfTheFirst(loop);
		press(X_ENC, true);
		press(SHIFT, atOnce);
		sessionView.padAction(kDisplayWidth, row(0), 127);
		sessionView.padAction(kDisplayWidth, row(0), 0);
		press(SHIFT, false);
		press(X_ENC, false);
		LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
		loop.run(2.5); // over the bar's end
		CHECK_FALSE(currentSong->getAnyClipsSoloing());
		LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
		for (int i = 0; i < 2; i++) {
			CHECK(currentSong->isClipActive(currentSong->sessionClips.getClipAtIndex(i)));
		}
		playbackHandler.endPlayback();
	}
}

// Back pressed with the take held that has just begun: the undo takes it away. The gold knobs were still its, freezes
// E410 and E411, and the next pad pressed copied it.
TEST(Takes, OneHeldWhileItIsUndoneIsLetGo) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	aTakeOfTheFirst(loop);
	loop.run(2); // over the bar's end
	Clip* const take = currentSong->sessionClips.getClipAtIndex(0);
	CHECK(take->getCurrentlyRecordingLinearly());
	int const itsRow = row(0);
	sessionView.padAction(3, itsRow, 127);
	LONGS_EQUAL(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode);
	POINTERS_EQUAL(take, view.activeModControllableModelStack.getTimelineCounterAllowNull());
	press(BACK, true);
	press(BACK, false);
	loop.run(0.05);
	LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	// Nobody's, as after any press here with Affect Entire off
	POINTERS_EQUAL(nullptr, view.activeModControllableModelStack.modControllable);
	POINTERS_EQUAL(nullptr, view.activeModControllableModelStack.getTimelineCounterAllowNull());
	sessionView.padAction(3, itsRow, 0);
	loop.run(0.1);
	POINTERS_EQUAL(&sessionView, getRootUI());
}

// A clip that the undo leaves where it is stays held.
TEST(Takes, AnotherClipHeldMeanwhileStaysHeld) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	aTakeOfTheFirst(loop);
	loop.run(2);
	Clip* const other = currentSong->sessionClips.getClipAtIndex(2);
	int const itsRow = row(2);
	sessionView.padAction(3, itsRow, 127);
	press(BACK, true);
	press(BACK, false);
	loop.run(0.05);
	LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
	POINTERS_EQUAL(other, sessionView.getClipOnScreen(itsRow));
	LONGS_EQUAL(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode);
	POINTERS_EQUAL(other, view.activeModControllableModelStack.getTimelineCounterAllowNull());
	sessionView.padAction(3, itsRow, 0);
	loop.run(0.5);
}

namespace {
/// No track has two of its clips on, and no clip plays that isn't its track's active one: nothing would stop it.
void everyTrackHasItsClip() {
	for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* const clip = currentSong->sessionClips.getClipAtIndex(i);
		if (currentSong->isClipActive(clip)) {
			POINTERS_EQUAL(clip, clip->output->getActiveClip());
		}
		if (clip->type == ClipType::AUDIO && static_cast<AudioClip*>(clip)->voiceSample != nullptr) {
			POINTERS_EQUAL(clip, clip->output->getActiveClip());
		}
	}
}
} // namespace

namespace {
/// Record held and the pad below the first clip, an audio clip that only plays, its track without an input; and two bars.
void aTakeOfAClipThatOnlyPlays(MainLoop& loop) {
	playbackHandler.playButtonPressed(0);
	loop.run(0.5);
	press(RECORD, true);
	sessionView.padAction(3, row(-1), 127);
	sessionView.padAction(3, row(-1), 0);
	press(RECORD, false);
	loop.run(4); // the clip has begun again since the take was launched
}
void loadAClipThatOnlyPlays(MainLoop& loop) {
	loadSong(SongFile(120)
	             .audioClip(putWav("TAKE", 3, sine(300)), 0, 88200, 384)
	             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}})));
	changeRootUI(&sessionView);
	loop.run(0.1);
}
} // namespace

// There was a take of it all the same. It couldn't record, so it got no track of its own, and was launched on that of the
// clip, which played on (engine patch 0078).
TEST(Takes, NoneIsMadeOfAnAudioTrackWithNoInput) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadAClipThatOnlyPlays(loop);
	aTakeOfAClipThatOnlyPlays(loop);
	everyTrackHasItsClip();
	LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
}

// Then, if the track has a clip of its own in the arranger too, that one was its active clip after Stop, and the one that had
// played was still reading its sample as the next song took it away: freeze E078.
TEST(Takes, AfterOneOfAnAudioTrackWithNoInputTheNextSongLoads) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadAClipThatOnlyPlays(loop);
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(0);
	auto& instances = clip->output->clipInstances;
	ClipInstance* const instance = instances.getElement(instances.insertAtKey(0));
	instance->clip = clip;
	instance->length = 384;
	arrangement.doUniqueCloneOnClipInstance(instance);
	LONGS_EQUAL(1, currentSong->arrangementOnlyClips.getNumElements());
	aTakeOfAClipThatOnlyPlays(loop);
	playbackHandler.endPlayback();
	loadSong(SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}})));
	loop.run(0.1);
	LONGS_EQUAL(1, currentSong->sessionClips.getNumElements());
}

// Record goes off by itself as the last recording ends. A take that still waited then was launched, empty, on the clip's track.
TEST(Takes, OneThatWaitsIsGoneIfRecordIsOffByTheBar) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	aTakeOfTheFirst(loop);
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(2); // over the bar's end
	LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
	everyTrackHasItsClip();
	CHECK(currentSong->isClipActive(currentSong->sessionClips.getClipAtIndex(0)));
}
