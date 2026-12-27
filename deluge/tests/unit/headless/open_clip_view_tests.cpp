// The view of an overdub that waits to record, open as the overdub is deleted: by Stop, Record, the loop command, the bar's
// end or an undo (engine patch 0087). In the song view's grid an overdub that waits is on its source's pad, and a tap there
// opens it; in the rows a tap deletes it. Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/sound_editor.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/button.h"
#include "host_audio.h"
#include "model/action/action_logger.h"
#include "model/clip/audio_clip.h"
#include "model/clip/instrument_clip.h"
#include "processing/audio_output.h"
#include "serial_test_peer.h"

using namespace sampled_song;
using namespace deluge::hid::button;

namespace {
/// The main loop with the sound going and the pads read.
class Player {
public:
	Player() { CHECK(host_audio::start("null")); }
	~Player() {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
		host_audio::stop();
	}
	Player(Player const&) = delete;
	Player& operator=(Player const&) = delete;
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
		run(5);
	}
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

TEST_GROUP(OpenClipView) {
	enum class Track { synth, audio };

	/// A synth and an audio track in the grid, playing with Record on, and an overdub of one of them that waits, asked for by
	/// the learned MIDI command or the grid's own loop pad.
	Clip* anOverdubThatWaits(Player & player, Track track) {
		loadSong(SongFile()
		             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}))
		             .audioClip(putWav("OPENV", 0.5, sine(300)), 0, 22050, 384));
		currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeGrid;
		Clip* const source = currentSong->sessionClips.getClipAtIndex(track == Track::audio ? 1 : 0);
		currentSong->setCurrentClip(source);
		changeRootUI(&sessionView);
		if (track == Track::audio) {
			static_cast<AudioOutput*>(source->output)->inputChannel = AudioInputChannel::LEFT;
		}
		source->armedForRecording = true;
		playbackHandler.recording = RecordingMode::NORMAL;
		playbackHandler.setupPlaybackUsingInternalClock();
		player.run(5);
		playbackHandler.loopCommand(OverDubType::Normal);
		Clip* const waits = currentSong->getPendingOverdubWithOutput(source->output);
		CHECK(waits != nullptr);
		return waits;
	}
	/// A tap of its pad in the grid.
	void tapItsPad(Player & player, Clip const* waits) {
		for (int x = 0; x < 2 && getCurrentClip() != waits; x++) { // section 1 is the top row
			sessionView.gridHandlePads(x, kDisplayHeight - 1, 127);
			player.run(1);
			if (getCurrentClip() != waits) {
				AudioEngine::audioSampleTimer += kSampleRate; // held, so no tap, which would open the clip
			}
			sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
		}
		POINTERS_EQUAL(waits, getCurrentClip());
	}
	Clip* openAnOverdubThatWaits(Player & player, Track track) {
		Clip* const waits = anOverdubThatWaits(player, track);
		tapItsPad(player, waits);
		player.runUntilStill();
		CHECK(getRootUI()->toClipMinder() != nullptr);
		CHECK(waits->isPendingOverdub);
		return waits;
	}
	/// Only the two clips of the song are left, and the song view is up, with nothing held.
	void theSongViewIsUp(Player & player) {
		LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
		POINTERS_EQUAL(&sessionView, getRootUI());
		POINTERS_EQUAL(&sessionView, getCurrentUI());
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
		view.modEncoderAction(0, 1); // the gold knobs aren't the deleted clip's
		player.run(50);
		POINTERS_EQUAL(&sessionView, getRootUI());
	}
	void openThenTap(Track track, deluge::hid::Button ends) {
		if (noRealCard()) {
			return;
		}
		Player player;
		openAnOverdubThatWaits(player, track);
		player.tap(ends);
		player.run(20);
		theSongViewIsUp(player);
	}
};

TEST(OpenClipView, ASynthsOverdubThenStop) {
	openThenTap(Track::synth, PLAY);
}
TEST(OpenClipView, ASynthsOverdubThenRecordOff) {
	openThenTap(Track::synth, RECORD);
}
TEST(OpenClipView, AnAudioTracksOverdubThenStop) {
	openThenTap(Track::audio, PLAY);
}
TEST(OpenClipView, AnAudioTracksOverdubThenRecordOff) {
	openThenTap(Track::audio, RECORD);
}

// The keyboard, and a clip's automation view, which asks the current clip what kind of view it is.
TEST(OpenClipView, OnTheKeyboardOrInItsAutomationView) {
	if (noRealCard()) {
		return;
	}
	for (Track const track : {Track::synth, Track::audio}) {
		for (UI* const itsView : {static_cast<UI*>(&keyboardScreen), static_cast<UI*>(&automationView)}) {
			if (track == Track::audio && itsView == &keyboardScreen) {
				continue;
			}
			Player player;
			openAnOverdubThatWaits(player, track);
			changeRootUI(itsView);
			player.run(5);
			player.tap(PLAY);
			player.run(20);
			theSongViewIsUp(player);
		}
	}
}

// Stop while the view is still opening: it opened on no clip. (An audio track's opens at once: it has no sample yet.)
TEST(OpenClipView, StillOpening) {
	if (noRealCard()) {
		return;
	}
	Player player;
	tapItsPad(player, anOverdubThatWaits(player, Track::synth));
	LONGS_EQUAL(UI_MODE_EXPLODE_ANIMATION, currentUIMode);
	player.tap(PLAY);
	player.run(100);
	theSongViewIsUp(player);
}

// A menu of the clip's sound over its view.
TEST(OpenClipView, WithAMenuOverIt) {
	if (noRealCard()) {
		return;
	}
	Player player;
	openAnOverdubThatWaits(player, Track::synth);
	CHECK(soundEditor.setup(getCurrentClip()));
	CHECK(openUI(&soundEditor));
	player.run(5);
	player.tap(PLAY);
	player.run(20);
	theSongViewIsUp(player);
}

// A pad held as the view goes: an audition pad's or the keyboard's note stops, and in the next clip opened none is held.
TEST(OpenClipView, WithAPadHeld) {
	if (noRealCard()) {
		return;
	}
	struct {
		UI* view;
		int x;
		uint32_t mode;
	} const pads[] = {{&instrumentClipView, kDisplayWidth + 1, UI_MODE_AUDITIONING},
	                  {&instrumentClipView, 2, UI_MODE_NOTES_PRESSED},
	                  {&keyboardScreen, 3, UI_MODE_AUDITIONING}};
	for (auto const& pad : pads) {
		Player player;
		openAnOverdubThatWaits(player, Track::synth);
		changeRootUI(pad.view);
		player.run(5);
		getCurrentUI()->padAction(pad.x, 3, 100);
		player.run(5);
		LONGS_EQUAL(pad.mode, currentUIMode);
		player.tap(PLAY);
		player.run(20);
		getCurrentUI()->padAction(pad.x, 3, 0);
		theSongViewIsUp(player);
		player.run(100);
		LONGS_EQUAL(0, AudioEngine::getNumVoices());
		LONGS_EQUAL(0, instrumentClipView.numEditPadPresses);
		currentSong->setCurrentClip(currentSong->sessionClips.getClipAtIndex(0));
		changeRootUI(pad.view);
		player.run(5);
		int const another = kDisplayWidth + 1 - (pad.view == &keyboardScreen ? 10 : 0);
		getCurrentUI()->padAction(another, 5, 100);
		player.run(5);
		LONGS_EQUAL(1, AudioEngine::getNumVoices());
		getCurrentUI()->padAction(another, 5, 0);
		player.run(100);
		LONGS_EQUAL(0, AudioEngine::getNumVoices());
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	}
}

// Record goes off by itself as the last recording ends: then the overdub is deleted at the bar's end, in the song's tick.
TEST(OpenClipView, AtTheBarsEndWithRecordOff) {
	if (noRealCard()) {
		return;
	}
	for (Track const track : {Track::synth, Track::audio}) {
		Player player;
		openAnOverdubThatWaits(player, track);
		playbackHandler.recording = RecordingMode::OFF;
		player.run(1000);
		CHECK(playbackHandler.isEitherClockActive());
		theSongViewIsUp(player);
	}
}

TEST(OpenClipView, TheLoopCommandAgain) {
	if (noRealCard()) {
		return;
	}
	Player player;
	openAnOverdubThatWaits(player, Track::synth);
	playbackHandler.loopCommand(OverDubType::Normal);
	player.run(20);
	theSongViewIsUp(player);
}

// An undo deletes the overdubs that wait first. What was done in the view of one is not undone after: its clip is gone.
TEST(OpenClipView, UndoOfSomethingDoneInItThereOrAfterStop) {
	if (noRealCard()) {
		return;
	}
	for (bool const stopFirst : {true, false}) {
		Player player;
		openAnOverdubThatWaits(player, Track::synth);
		instrumentClipView.padAction(2, 3, 100);
		instrumentClipView.padAction(2, 3, 0);
		player.run(5);
		CHECK(actionLogger.firstAction[BEFORE] != nullptr);
		if (stopFirst) {
			player.tap(PLAY);
		}
		player.tap(BACK);
		player.run(20);
		theSongViewIsUp(player);
	}
}

// An overdub that has begun to record in its view is undone, there or from another view: that takes the clip away. A redo
// brings it back.
TEST(OpenClipView, UndoOfTheOverdubItselfOnceItRecords) {
	if (noRealCard()) {
		return;
	}
	struct {
		Track track;
		UI* recordedIn;
		UI* undoneFrom;
	} const cases[] = {{Track::synth, &instrumentClipView, &instrumentClipView},
	                   {Track::synth, &instrumentClipView, &automationView},
	                   {Track::synth, &instrumentClipView, &keyboardScreen},
	                   {Track::synth, &instrumentClipView, &arrangerView},
	                   {Track::synth, &automationView, &automationView},
	                   {Track::synth, &automationView, &instrumentClipView},
	                   {Track::synth, &automationView, &arrangerView},
	                   {Track::synth, &keyboardScreen, &keyboardScreen},
	                   {Track::synth, &keyboardScreen, &instrumentClipView},
	                   {Track::audio, &audioClipView, &audioClipView},
	                   {Track::audio, &automationView, &audioClipView}};
	for (auto const& c : cases) {
		Player player;
		Clip* const overdub = openAnOverdubThatWaits(player, c.track);
		changeRootUI(c.recordedIn);
		for (int i = 0; i < 1000 && overdub->isPendingOverdub; i++) {
			player.run(1);
		}
		CHECK_FALSE(overdub->isPendingOverdub);
		player.run(20);
		POINTERS_EQUAL(overdub, getCurrentClip());
		POINTERS_EQUAL(c.recordedIn, getRootUI());
		changeRootUI(c.undoneFrom);
		player.run(5);
		actionLogger.undo();
		player.runUntilStill();
		POINTERS_EQUAL(nullptr, getCurrentClip());
		theSongViewIsUp(player);
		actionLogger.redo();
		player.runUntilStill();
		player.run(20);
		LONGS_EQUAL(3, currentSong->sessionClips.getNumElements());
		POINTERS_EQUAL(overdub, getCurrentClip());
		POINTERS_EQUAL(&sessionView, getRootUI());
	}
}
