// Undo is allowed while a track's audition pad is held in the arranger, and puts the arranger's scroll back as it was
// before what is undone: the track held is then on another row, or on none (engine patch 0036).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/views/arranger_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "instruments.h"
#include "model/action/action_logger.h"
#include "model/clip/clip_instance.h"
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

// A track's last clip, in the arrangement only, deleted there, then the track: undo would bring the clip back on a track that
// is gone (engine patch 0049).
TEST(ArrangerHeldTrack, NothingIsUndoneOnceItsTrackIsDeleted) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	Arranger arranger(0, 1, 0);
	Output* const gone = track(1);
	Clip* const clip = currentSong->getSessionClipWithOutput(gone);
	gone->clipInstances.getElement(0)->clip = clip;
	sessionView.removeClip(clip);
	LONGS_EQUAL(1, currentSong->arrangementOnlyClips.getNumElements());
	actionLogger.deleteAllLogs(); // as SAVE and the clip's pad do
	arrangerView.repopulateOutputsOnScreen(true);
	arrangerView.padAction(2, 1, 127);
	arrangerView.padAction(2, 1, 0);
	host_main::run(0.1);
	LONGS_EQUAL(0, gone->clipInstances.getNumElements());
	LONGS_EQUAL(0, currentSong->arrangementOnlyClips.getNumElements());
	CHECK(actionLogger.firstAction[BEFORE] != nullptr);
	arrangerView.padAction(kAudition, 1, 127);
	POINTERS_EQUAL(gone, arrangerView.outputsOnScreen[arrangerView.yPressedEffective]);
	arrangerView.buttonAction(deluge::hid::button::SAVE, true, false);
	arrangerView.buttonAction(deluge::hid::button::SAVE, false, false);
	arrangerView.padAction(kAudition, 1, 0);
	LONGS_EQUAL(2, currentSong->getNumOutputs());
	POINTERS_EQUAL(nullptr, actionLogger.firstAction[BEFORE]);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
}

// A song saved in a clip's automation view, loaded from the arranger's automation view: the view went on as the
// arranger's, with the tracks of the song before, freed (engine patch 0047).
TEST(ArrangerHeldTrack, ASongLoadedIntoAClipsAutomationViewShowsNoTrackOfTheOneBefore) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	std::string text = SongFile().synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})).text();
	std::string const clip = "<instrumentClip ";
	text.insert(text.find(clip) + clip.size(), "beingEdited=\"1\" onAutomationInstrumentClipView=\"1\" ");
	writeCardFile("SONGS/INAUTO.XML", text.data(), text.size());
	std::string const file = putWav("HELD", 0.5, sine(300));
	loadSong(SongFile().audioClip(file, 0, 22050, 192).audioClip(file, 0, 22050, 192));
	changeRootUI(&arrangerView);
	automationView.onArrangerView = true; // as Clip does there
	changeRootUI(&automationView);
	host_main::run(0.1);
	loadSong("SONGS/INAUTO.XML");
	host_main::run(0.1);
	POINTERS_EQUAL(&automationView, getRootUI());
	CHECK_FALSE(automationView.onArrangerView);
	getCurrentUI()->padAction(kAudition, 3, 127); // a row of the clip, not a track
	LONGS_EQUAL(UI_MODE_AUDITIONING, currentUIMode);
	getCurrentUI()->padAction(kAudition, 3, 0);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	changeRootUI(&sessionView);
	host_main::run(0.1);
}
