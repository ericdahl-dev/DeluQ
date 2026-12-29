// Something held on the panel as MIDI asks for the next song: a clip's pad, a note, an audition pad, a key, a track. If the
// song is refused before anything is given up, the hold goes on as if nothing had been asked for. If it is refused only as
// it is read, or loads, the view that knew of the hold is gone, and nothing is held any more. Either way letting go leaves
// nothing behind, and the next press is a first one (engine patch 0095). Real presses, through the PIC's port, in the
// running engine. Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "OSLikeStuff/scheduler_api.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/views/arranger_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/display/display.h"
#include "hid/matrix/matrix_driver.h"
#include "hid/matrix/pad.h"
#include "host_audio.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/melodic_instrument.h"
#include "model/note/note_row.h"
#include "processing/sound/sound_instrument.h"
#include "serial_test_peer.h"

using namespace sampled_song;
using deluge::gui::keyboardScreen;

namespace {
constexpr char const* kPlays = "SONGS/ZZHELDA.XML"; ///< The last in the folder but one, and
constexpr char const* kNext = "SONGS/ZZHELDB.XML";  ///< the one after it
constexpr int kAudition = kDisplayWidth + 1;        ///< The column of the audition and section pads

enum class Next { cutOff, damaged, loads };
constexpr Next kEveryNext[] = {Next::cutOff, Next::damaged, Next::loads};
char const* name(Next next) {
	return next == Next::cutOff ? "cut off" : next == Next::damaged ? "damaged" : "loads";
}

/// Two tracks, a clip of two seconds on each, both playing.
std::string twoTracks() {
	return SongFile(120)
	    .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}))
	    .synth("type=\"sine\"", "", SongFile::row(67, {{0, 48}}))
	    .text();
}
std::string nextSong(Next next) {
	if (next == Next::damaged) { // a clip on a track it hasn't got: found out only as it is read
		std::string text = SongFile(120).audioClip("", 0, 0, 384, "", "", false).text();
		std::string const track = "trackName=\"AUDIO1\"";
		CHECK(text.find(track) != std::string::npos);
		return text.replace(text.find(track), track.size(), "trackName=\"NOBODY\"");
	}
	std::string const text = twoTracks();
	return next == Next::cutOff ? text.substr(0, text.size() / 2) : text;
}
InstrumentClip* clip(int index) {
	return static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(index));
}
int notes() {
	int n = 0;
	for (int c = 0; c < currentSong->sessionClips.getNumElements(); c++) {
		for (int r = 0; r < clip(c)->noteRows.getNumElements(); r++) {
			n += clip(c)->noteRows.getElement(r)->notes.getNumElements();
		}
	}
	return n;
}
size_t sounding() {
	size_t n = 0;
	for (Output* track = currentSong->firstOutput; track != nullptr; track = track->next) {
		n += static_cast<MelodicInstrument*>(track)->notesAuditioned.size();
	}
	return n;
}
TimelineCounter* theGoldKnobsAreOn() {
	return view.activeModControllableModelStack.getTimelineCounterAllowNull();
}
} // namespace

TEST_GROUP(HeldIntoALoad) {
	serial_ports::Plug* pic = nullptr;

	void teardown() override {
		if (pic == nullptr) {
			return;
		}
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		host_audio::stop();
		display->removeWorkingAnimation();
		display->cancelPopup();
		changeRootUI(&sessionView);
		delete pic;
		f_unlink(kPlays);
		f_unlink(kNext);
	}
	void run(int hundredths) {
		for (int i = 0; i < hundredths; i++) {
			serial_test_peer::drainAll(*pic, UART_ITEM_PIC);
			serial_test_peer::drainAll(*pic, UART_ITEM_PIC_PADS);
			host_main::run(0.01);
		}
	}
	void press(int x, int y) {
		serial_test_peer::press(*pic, Pad(x, y).toChar());
		run(3);
		CHECK(matrixDriver.isPadPressed(x, y));
	}
	void letGo(int x, int y) {
		serial_test_peer::release(*pic, Pad(x, y).toChar());
		run(3);
		CHECK_FALSE(matrixDriver.isPadPressed(x, y));
	}
	/// The song that plays, with this view of its first clip open, or of all, and the one after it on the card.
	void playIn(RootUI & view, Next next, SessionLayoutType layout = SessionLayoutType::SessionLayoutTypeRows) {
		mountTheCard();
		std::string const text = nextSong(next);
		writeCardFile(kNext, text.data(), text.size());
		std::string const plays = twoTracks();
		writeCardFile(kPlays, plays.data(), plays.size());
		loadSong(kPlays);
		display->cancelPopup();
		if (pic == nullptr) {
			pic = new serial_ports::Plug(serial_ports::Item::pic);
		}
		CHECK(host_audio::start("null"));
		currentSong->sessionLayout = layout;
		currentSong->setCurrentClip(clip(0));
		changeRootUI(&sessionView);
		playbackHandler.setupPlaybackUsingInternalClock();
		changeRootUI(&view); // once it plays: from the arranger its own arrangement would, which is empty
		run(10);
	}
	/// The next song in the folder, as MIDI asks for it, until it is up or refused.
	void askForTheNext(Next next) {
		static bool over;
		over = false;
		addOnceTask(
		    [] {
			    loadSongUI.queueLoadNextSongIfAvailable(1);
			    over = true;
		    },
		    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
		for (int i = 0; i < 1000 && !over; i++) {
			host_main::run(0.01);
		}
		CHECK(over);
		run(3);
		STRCMP_EQUAL_TEXT(next == Next::loads ? "ZZHELDB" : "ZZHELDA", currentSong->name.get(), name(next));
	}
	void nothingIsHeld(Next next) {
		LONGS_EQUAL_TEXT(UI_MODE_NONE, currentUIMode, name(next));
		CHECK_FALSE_TEXT(sessionView.gridFirstPadActive(), name(next));
		LONGS_EQUAL_TEXT(0, instrumentClipView.numEditPadPresses, name(next));
		LONGS_EQUAL_TEXT(0, instrumentClipView.getNumNoteRowsAuditioning(), name(next));
		LONGS_EQUAL_TEXT(0, sounding(), name(next));
		if (getRootUI() == &sessionView || getRootUI() == &arrangerView) {
			POINTERS_EQUAL_TEXT(nullptr, theGoldKnobsAreOn(), name(next));
		}
	}
	/// Holds this pad for longer than a tap as the next song is asked for, and lets it go.
	void hold(int x, int y, Next next) {
		press(x, y);
		run(60);
		uint32_t const mode = currentUIMode;
		TimelineCounter* const knobs = theGoldKnobsAreOn();
		UI* const open = getCurrentUI();
		size_t const heard = sounding();
		CHECK(mode != UI_MODE_NONE);
		askForTheNext(next);
		if (next == Next::cutOff) { // still held, and all as it was
			LONGS_EQUAL(mode, currentUIMode);
			POINTERS_EQUAL(knobs, theGoldKnobsAreOn());
			POINTERS_EQUAL(open, getCurrentUI());
			LONGS_EQUAL(heard, sounding());
		}
		int const written = notes();
		letGo(x, y);
		LONGS_EQUAL_TEXT(written, notes(), name(next));
		nothingIsHeld(next);
	}
	void stop() {
		playbackHandler.endPlayback();
		host_audio::stop();
	}
	int rowOf(Clip * wanted) {
		for (int y = 0; y < kDisplayHeight; y++) {
			if (sessionView.getClipOnScreen(y) == wanted) {
				return y;
			}
		}
		FAIL("the clip is on no row");
		return -1;
	}
};

TEST(HeldIntoALoad, AClipInTheRows) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : kEveryNext) {
		playIn(sessionView, next);
		hold(3, rowOf(clip(0)), next);
		stop();
	}
}

// Its press is remembered by its pad: the grid of the song after would take the next one for a second, to copy to.
TEST(HeldIntoALoad, AClipInTheGrid) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : kEveryNext) {
		playIn(sessionView, next, SessionLayoutType::SessionLayoutTypeGrid);
		hold(0, kDisplayHeight - 1, next);
		stop();
	}
}

TEST(HeldIntoALoad, ASectionsPad) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : kEveryNext) {
		playIn(sessionView, next);
		hold(kAudition, rowOf(clip(0)), next);
		stop();
	}
}

TEST(HeldIntoALoad, ANote) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : kEveryNext) {
		playIn(instrumentClipView, next);
		int const before = notes();
		hold(5, 3, next);
		LONGS_EQUAL_TEXT(next == Next::loads ? before : before + 1, notes(), name(next));
		stop();
	}
}

TEST(HeldIntoALoad, AnAuditionPad) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : kEveryNext) {
		playIn(instrumentClipView, next);
		hold(kAudition, 3, next);
		stop();
	}
}

// With nothing playing, and a song chosen in the browser: the old one is deleted first, so if the new one can't be read there
// is an empty one, in the view the pad was held in.
TEST(HeldIntoALoad, AnAuditionPadWithNothingPlaying) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : {Next::damaged, Next::loads}) {
		playIn(instrumentClipView, next);
		playbackHandler.endPlayback();
		run(3);
		press(kAudition, 3);
		LONGS_EQUAL(1, sounding());
		loadSong(kNext);
		run(3);
		STRCMP_EQUAL_TEXT(next == Next::loads ? "ZZHELDB" : "", currentSong->name.get(), name(next));
		LONGS_EQUAL_TEXT(0, instrumentClipView.getNumNoteRowsAuditioning(), name(next));
		letGo(kAudition, 3);
		nothingIsHeld(next);
		host_audio::stop();
	}
}

// The keyboard remembers which keys are down: one from before the load sounded with the first one pressed after it.
TEST(HeldIntoALoad, AKeyOfTheKeyboard) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : kEveryNext) {
		playIn(keyboardScreen, next);
		hold(4, 3, next);
		currentSong->setCurrentClip(clip(0));
		changeRootUI(&keyboardScreen);
		run(3);
		press(9, 5);
		LONGS_EQUAL_TEXT(1, sounding(), name(next));
		letGo(9, 5);
		nothingIsHeld(next);
		stop();
	}
}

// Stutter, a gold knob pressed with the clip held. Refused in the reading, the song view has the knobs on the song by the
// time the knob is let go of, which it takes for something else.
TEST(HeldIntoALoad, AStutter) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : kEveryNext) {
		playIn(sessionView, next);
		int const row = rowOf(clip(0));
		press(3, row);
		auto* const sound = static_cast<SoundInstrument*>(clip(0)->output);
		void* const stuttered = static_cast<ModControllableAudio*>(sound); // only compared: a load that succeeds frees it
		*sound->getModKnobMode() = 6;
		currentSong->globalEffectable.modKnobMode = 0;
		view.modEncoderButtonAction(1, true);
		CHECK(isUIModeActive(UI_MODE_STUTTERING));
		CHECK(stutterer.isStuttering(stuttered));
		run(60);
		askForTheNext(next);
		LONGS_EQUAL_TEXT(next == Next::cutOff, isUIModeActive(UI_MODE_STUTTERING), name(next));
		view.modEncoderButtonAction(1, false);
		CHECK_FALSE_TEXT(stutterer.isStuttering(stuttered), name(next));
		letGo(3, row);
		nothingIsHeld(next);
		stop();
	}
}

TEST(HeldIntoALoad, ATrackInTheArranger) {
	if (noRealCard()) {
		return;
	}
	for (Next const next : kEveryNext) {
		playIn(arrangerView, next);
		int row = 0;
		while (row < kDisplayHeight && arrangerView.outputsOnScreen[row] == nullptr) {
			row++;
		}
		hold(kAudition, row, next);
		stop();
	}
}
