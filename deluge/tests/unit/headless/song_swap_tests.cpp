// A song loaded while another plays (load_song_ui.cpp): before it is read, what of the playing song won't sound again is
// deleted, to make room (Song::deleteSoundsWhichWontSound(), engine patch 0019).
#include "sampled_song.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "model/clip/clip.h"
#include "model/output.h"

using namespace sampled_song;

TEST_GROUP(SongSwap) {
	void teardown() override {
		if (currentSong != nullptr && playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
	}
};

// A track with two clips, both stopped: the one it played last, and another, chosen since (its pad pressed in the song
// view), which the knobs control and so is kept. The track must be kept with it. It was deleted with the first clip:
// the firmware froze with E470, or without that check used the deleted track.
TEST(SongSwap, ATrackIsKeptWhileAClipOfItIs) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	std::string const wav = putWav("SWAP", 0.5, sine(300));
	std::string text = SongFile()
	                       .audioClip(wav, 0, 22050, 192)
	                       .audioClip(wav, 0, 22050, 192, "", "", false)
	                       .audioClip(wav, 0, 22050, 192, "", "", false)
	                       .text();
	// The third clip on the second's track
	std::string const third = "trackName=\"AUDIO3\"";
	text.replace(text.find(third), third.size(), "trackName=\"AUDIO2\"");
	writeCardFile("SONGS/SWAP.XML", text.data(), text.size());
	loadSong("SONGS/SWAP.XML");
	Clip* const first = currentSong->sessionClips.getClipAtIndex(1);
	Clip* const second = currentSong->sessionClips.getClipAtIndex(2);
	POINTERS_EQUAL(first->output, second->output);
	Output* const track = first->output;
	Clip* const lastPlayed = track->getActiveClip();
	CHECK(lastPlayed == first || lastPlayed == second);
	Clip* const chosen = lastPlayed == first ? second : first;
	changeRootUI(&sessionView);
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.05);
	view.setActiveModControllableTimelineCounter(chosen);
	POINTERS_EQUAL(chosen, view.activeModControllableModelStack.getTimelineCounterAllowNull());

	currentSong->deleteSoundsWhichWontSound();

	bool chosenThere = false;
	for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		chosenThere |= currentSong->sessionClips.getClipAtIndex(i) == chosen;
	}
	CHECK(chosenThere);
	bool trackThere = false;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		trackThere |= output == track;
	}
	CHECK(trackThere);
	loadSong("SONGS/SWAP.XML");
}
