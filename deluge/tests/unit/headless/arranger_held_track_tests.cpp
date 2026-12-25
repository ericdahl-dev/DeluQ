// Undo is allowed while a track's audition pad is held in the arranger, and puts the arranger's scroll back as it was
// before what is undone: the track held is then on another row, or on none (engine patch 0036).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/views/arranger_view.h"
#include "gui/views/session_view.h"
#include "instruments.h"
#include "model/action/action_logger.h"
#include "model/output.h"
#include "playback/playback_handler.h"

using namespace sampled_song;

namespace {
constexpr int kAudition = kDisplayWidth + 1; // the column of the audition pads

Output* track(int index) {
	Output* output = currentSong->firstOutput;
	for (int i = 0; i < index; i++) {
		output = output->next;
	}
	return output;
}

/// The arranger of a song of three tracks. An instance was made while it was scrolled to one place, for an undo to go
/// back to; now it is scrolled to another.
class Arranger {
public:
	Arranger(int scrolledThen, int trackEdited, int scrolledNow) {
		std::string const file = putWav("HELD", 0.5, sine(300));
		loadSong(SongFile().audioClip(file, 0, 22050, 192).audioClip(file, 0, 22050, 192).audioClip(file, 0, 22050, 192));
		LONGS_EQUAL(3, currentSong->getNumOutputs());
		currentSong->arrangementYScroll = scrolledThen;
		changeRootUI(&arrangerView);
		host_main::run(0.1);
		actionLogger.deleteAllLogs();
		int const row = trackEdited - scrolledThen;
		arrangerView.padAction(2, row, 127);
		arrangerView.padAction(2, row, 0);
		host_main::run(0.1);
		LONGS_EQUAL(1, track(trackEdited)->clipInstances.getNumElements());
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
		CHECK(actionLogger.firstAction[BEFORE] != nullptr);
		currentSong->arrangementYScroll = scrolledNow;
		arrangerView.repopulateOutputsOnScreen(true);
	}
	~Arranger() {
		changeRootUI(&sessionView);
		host_main::run(0.1);
	}
	Arranger(Arranger const&) = delete;
	Arranger& operator=(Arranger const&) = delete;
	static void undo() {
		CHECK(actionLogger.allowedToDoReversion());
		actionLogger.undo();
	}
	/// A note on every channel, and what MIDI Follow asks for one on its own.
	void play() {
		bool thru = false;
		for (int channel = 0; channel < 16; channel++) {
			playbackHandler.noteMessageReceived(cable_, true, channel, 60, 100, &thru);
			playbackHandler.noteMessageReceived(cable_, false, channel, 60, 64, &thru);
		}
		arrangerView.getClipForSelection();
	}

private:
	SilentCable cable_;
};
} // namespace

TEST_GROUP(ArrangerHeldTrack){};

TEST(ArrangerHeldTrack, AnUndoThatTakesItsRowAwayLetsItGo) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	Arranger arranger(-7, 0, -5); // then only the first track was shown, on the top row; now all three are
	arrangerView.padAction(kAudition, 7, 127);
	LONGS_EQUAL(UI_MODE_HOLDING_ARRANGEMENT_ROW_AUDITION, currentUIMode);
	POINTERS_EQUAL(track(2), arrangerView.outputsOnScreen[arrangerView.yPressedEffective]);
	Arranger::undo();
	LONGS_EQUAL(-7, currentSong->arrangementYScroll);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	arranger.play();
	arrangerView.padAction(kAudition, 7, 0);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
}

TEST(ArrangerHeldTrack, AnUndoThatMovesItKeepsItHeldOnItsNewRow) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	Arranger arranger(2, 2, 0); // then only the last track was shown, on the bottom row; now it is on the third
	arrangerView.padAction(kAudition, 2, 127);
	LONGS_EQUAL(UI_MODE_HOLDING_ARRANGEMENT_ROW_AUDITION, currentUIMode);
	Output* const held = track(2);
	POINTERS_EQUAL(held, arrangerView.outputsOnScreen[arrangerView.yPressedEffective]);
	Arranger::undo();
	LONGS_EQUAL(2, currentSong->arrangementYScroll);
	arranger.play(); // the row pressed is empty now
	POINTERS_EQUAL(held, arrangerView.outputsOnScreen[arrangerView.yPressedEffective]);
	LONGS_EQUAL(UI_MODE_HOLDING_ARRANGEMENT_ROW_AUDITION, currentUIMode);
	arrangerView.padAction(kAudition, 2, 0); // the same pad, let go
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
}
