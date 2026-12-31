// A note put in and undone is no change to the song (song_changes.h: "an edit undone is no change"). The firmware leaves
// the note's row behind, empty, and a save would write it: that row is no work. Found by the wild session
// (wild_session_tests.cpp). Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "song_changes.h"
#include "gui/ui/root_ui.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note_row.h"
#include "model/song/song.h"

using namespace sampled_song;
using namespace deluge::hid::button;

namespace {
/// A song of one synth with two notes on one row; in its clip's view.
struct InAClip {
	InAClip() {
		loadSong(SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}, {288, 75}}), 384));
		loop.run(0.1);
		while (getCurrentUI() != getRootUI()) {
			getCurrentUI()->close(); // the song browser
		}
		if (getRootUI() != &sessionView) {
			changeRootUI(&sessionView);
		}
		loop.run(0.1);
		before = song_changes::now().work;
		pad(0, -currentSong->songViewYScroll); // the one clip's row
		for (int i = 0; i < 100 && (getRootUI() == &sessionView || currentUIMode != UI_MODE_NONE); i++) {
			loop.run(0.02); // the view's way in
		}
		CHECK(getRootUI() != &sessionView);
	}
	void pad(int x, int y) {
		getCurrentUI()->padAction(x, y, 127);
		loop.run(0.02);
		getCurrentUI()->padAction(x, y, 0);
		loop.run(0.02);
	}
	void undoAll() {
		for (int i = 0; i < 100 && actionLogger.firstAction[BEFORE] != nullptr; i++) {
			Buttons::buttonAction(BACK, true, false);
			loop.run(0.02);
			Buttons::buttonAction(BACK, false, false);
			loop.run(0.02);
		}
	}
	void toTheSongView() {
		changeRootUI(&sessionView);
		loop.run(0.1);
	}
	MainLoop loop;
	uint64_t before = 0; ///< The song's work as loaded
};
} // namespace

TEST_GROUP(UndoneNote){};

TEST(UndoneNote, NotesPutInOnOtherRowsAndUndoneAreNoChange) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	mountTheCard(); // before the main loop is made: it starts the firmware
	InAClip player;
	for (int y = 0; y < kDisplayHeight; y++) {
		player.pad(5, y); // a step where no row has a note: one in each row shown
	}
	player.toTheSongView();
	CHECK(song_changes::now().work != player.before);
	player.undoAll();
	CHECK_TEXT(song_changes::now().work == player.before, "a note put in and undone counts as a change to the song");
}

// A row with something of its own to keep (here: its mute) is still work, with no note in it.
TEST(UndoneNote, AnEmptyRowMutedIsStillAChange) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	mountTheCard(); // before the main loop is made: it starts the firmware
	InAClip player;
	for (int y = 0; y < kDisplayHeight; y++) {
		player.pad(5, y);
	}
	player.toTheSongView();
	player.undoAll(); // the rows stay, empty
	for (int32_t i = 0; i < getCurrentInstrumentClip()->noteRows.getNumElements(); i++) {
		NoteRow* const row = getCurrentInstrumentClip()->noteRows.getElement(i);
		if (row->hasNoNotes()) {
			row->muted = true;
		}
	}
	CHECK(song_changes::now().work != player.before);
}
