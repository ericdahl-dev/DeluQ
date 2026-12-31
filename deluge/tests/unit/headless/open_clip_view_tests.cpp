// The view of an overdub that waits to record, open as the overdub is deleted: by Stop, Record, the loop command, the bar's
// end or an undo (engine patch 0087). In the song view's grid an overdub that waits is on its source's pad, and a tap there
// opens it; in the rows a tap deletes it. And its pad held there, meanwhile (engine patch 0091). Needs the card image
// (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/context_menu/clip_settings/clip_settings.h"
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

// Not Record: it does nothing while a pad is held.
enum class Ends { stop, theLoopCommand, theBarsEnd, undo };
constexpr Ends kEveryEnd[] = {Ends::stop, Ends::theLoopCommand, Ends::theBarsEnd, Ends::undo};

/// Deletes the overdub that waits, with whatever is held held still.
void deleteWhatWaits(Player& player, Ends ends) {
	switch (ends) {
	case Ends::stop:
		player.tap(PLAY);
		break;
	case Ends::theLoopCommand:
		playbackHandler.loopCommand(OverDubType::Normal);
		break;
	case Ends::theBarsEnd: // Record goes off by itself as the last recording ends
		playbackHandler.recording = RecordingMode::OFF;
		for (int i = 0; i < 1000 && currentSong->sessionClips.getNumElements() > 2; i++) {
			player.run(1);
		}
		CHECK(playbackHandler.isEitherClockActive());
		break;
	case Ends::undo:
		currentSong->setBPM(130, true);
		player.tap(BACK);
		break;
	}
	player.run(5);
	LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
}
TimelineCounter* theGoldKnobsAreOn() {
	return view.activeModControllableModelStack.getTimelineCounterAllowNull();
}
/// The clip is held, and the gold knobs are on it.
void isHeld(Clip* clip) {
	LONGS_EQUAL(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode);
	POINTERS_EQUAL(clip, sessionView.getClipForLayout());
	POINTERS_EQUAL(clip, theGoldKnobsAreOn());
}
void nothingIsHeld() {
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	CHECK_FALSE(sessionView.gridFirstPadActive());
	POINTERS_EQUAL(nullptr, theGoldKnobsAreOn());
}
/// Presses the clip's pad in the grid, on the top row, and leaves it held: its column.
int holdInTheGrid(Clip* clip) {
	for (int x = 0; x < 2; x++) {
		sessionView.gridHandlePads(x, kDisplayHeight - 1, 127);
		if (sessionView.getClipForLayout() == clip) {
			isHeld(clip);
			return x;
		}
		AudioEngine::audioSampleTimer += kSampleRate; // no tap, which would open the clip
		sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
	}
	FAIL("the clip is on no pad");
	return -1;
}
} // namespace

TEST_GROUP(OpenClipView) {
	enum class Track { synth, audio, kit };

	/// An audio track and a kit of one drum, each with a clip.
	void loadASongWithAKit() {
		std::string text = SongFile().audioClip(putWav("OPENV", 0.5, sine(300)), 0, 22050, 384).text();
		text.insert(text.find("</instruments>"),
		            "<kit presetName=\"ONE\" presetFolder=\"KITS\">\n<soundSources>\n<sound name=\"DRUM\" "
		            "polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
		            "<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n</soundSources>\n"
		            "<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n");
		text.insert(text.find("</sessionClips>"),
		            "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"ONE\" "
		            "instrumentPresetFolder=\"KITS\" isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" "
		            "affectEntire=\"0\">\n<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
		            "<noteRow drumIndex=\"0\" noteData=\"0x00000000000000606414\">\n<soundParams "
		            "oscAVolume=\"0x7FFFFFFF\" volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\" />\n</noteRow>\n"
		            "</noteRows>\n</instrumentClip>\n");
		mountTheCard();
		writeCardFile("SONGS/DELUQTST.XML", text.data(), text.size());
		loadSong("SONGS/DELUQTST.XML");
	}
	/// A synth (or a kit) and an audio track in the grid, playing with Record on, and an overdub of one of them that waits,
	/// asked for by the learned MIDI command or the grid's own loop pad.
	Clip* anOverdubThatWaits(Player & player, Track track,
	                         SessionLayoutType layout = SessionLayoutType::SessionLayoutTypeGrid) {
		if (track == Track::kit) {
			loadASongWithAKit();
		}
		else {
			loadSong(SongFile()
			             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}))
			             .audioClip(putWav("OPENV", 0.5, sine(300)), 0, 22050, 384));
		}
		currentSong->sessionLayout = layout;
		Clip* const source = currentSong->sessionClips.getClipAtIndex(track == Track::synth ? 0 : 1);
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
	/// Holds the pad of an overdub that waits as the overdub is deleted, turns the gold knobs, lets go, and holds the pad again.
	void holdItsPad(Track track, Ends ends) {
		if (noRealCard()) {
			return;
		}
		Player player;
		Clip* const waits = anOverdubThatWaits(player, track);
		int const x = holdInTheGrid(waits);
		deleteWhatWaits(player, ends);
		nothingIsHeld();
		sessionView.modEncoderAction(0, 1);
		sessionView.modEncoderAction(1, -1);
		player.run(20);
		sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
		theSongViewIsUp(player);
		// The next press is of the clip that is there now
		LONGS_EQUAL(x, holdInTheGrid(currentSong->sessionClips.getClipAtIndex(track == Track::synth ? 0 : 1)));
		sessionView.modEncoderAction(0, 1);
		sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
		nothingIsHeld();
		theSongViewIsUp(player);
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

// The pad of an overdub that waits is held, not tapped, as the overdub is deleted: the pad and the gold knobs were its still,
// with its memory freed. Freeze E411 (engine patch 0091).
#define ITS_PAD_HELD(track, ends)                                                                                             \
	TEST(OpenClipView, ItsPadHeld_##track##_##ends) {                                                                         \
		holdItsPad(Track::track, Ends::ends);                                                                                 \
	}
ITS_PAD_HELD(synth, stop)
ITS_PAD_HELD(synth, theLoopCommand)
ITS_PAD_HELD(synth, theBarsEnd)
ITS_PAD_HELD(synth, undo)
ITS_PAD_HELD(kit, stop)
ITS_PAD_HELD(kit, theLoopCommand)
ITS_PAD_HELD(kit, theBarsEnd)
ITS_PAD_HELD(kit, undo)
ITS_PAD_HELD(audio, stop)
ITS_PAD_HELD(audio, theLoopCommand)
ITS_PAD_HELD(audio, theBarsEnd)
ITS_PAD_HELD(audio, undo)

TEST(OpenClipView, RecordDoesNothingWithItsPadHeld) {
	if (noRealCard()) {
		return;
	}
	Player player;
	Clip* const waits = anOverdubThatWaits(player, Track::synth);
	int const x = holdInTheGrid(waits);
	player.tap(RECORD);
	CHECK(playbackHandler.recording == RecordingMode::NORMAL);
	isHeld(waits);
	deleteWhatWaits(player, Ends::stop);
	sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
	theSongViewIsUp(player);
}

// In the grid's launch mode a pad held is its clip's too, but not the current clip until it has been held for half a second.
TEST(OpenClipView, ItsPadHeldInTheGridsLaunchMode) {
	if (noRealCard()) {
		return;
	}
	for (bool const long_enough : {false, true}) {
		Player player;
		Clip* const waits = anOverdubThatWaits(player, Track::synth);
		sessionView.gridHandlePads(kDisplayWidth + 1, GridMode::GREEN, 127); // and held, for as long as it is to last
		int const x = holdInTheGrid(waits);
		if (long_enough) {
			player.run(60);
			sessionView.markClipPressAsHold();
			POINTERS_EQUAL(waits, getCurrentClip());
		}
		deleteWhatWaits(player, Ends::stop);
		nothingIsHeld();
		sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
		sessionView.gridHandlePads(kDisplayWidth + 1, GridMode::GREEN, 0);
		theSongViewIsUp(player);
		LONGS_EQUAL(ArmState::OFF, currentSong->sessionClips.getClipAtIndex(0)->armState); // no tap of the clip now there
	}
}

// A second pad held with it asks for a copy of it. None is made: of nothing, or of the clip now on its pad.
TEST(OpenClipView, ItsPadHeldAndASecondOne) {
	if (noRealCard()) {
		return;
	}
	for (Ends const ends : kEveryEnd) {
		Player player;
		int const x = holdInTheGrid(anOverdubThatWaits(player, Track::synth));
		sessionView.gridHandlePads(x, kDisplayHeight - 2, 127);
		deleteWhatWaits(player, ends);
		nothingIsHeld();
		sessionView.gridHandlePads(x, kDisplayHeight - 2, 0);
		sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
		theSongViewIsUp(player);
	}
}

// The menu of the clip held, which the select encoder opens, and what is chosen there: its launch style, or a new name.
TEST(OpenClipView, ItsPadHeldWithTheClipsMenuOpen) {
	if (noRealCard()) {
		return;
	}
	for (int const chosen : {0, 1, 2}) { // 0: none yet. The menu's first line, not chosen here, converts the clip to audio
		Player player;
		int const x = holdInTheGrid(anOverdubThatWaits(player, Track::synth));
		player.tap(SELECT_ENC);
		CHECK(getCurrentUI() == &deluge::gui::context_menu::clip_settings::clipSettings);
		if (chosen != 0) {
			getCurrentUI()->selectEncoderAction(chosen);
			player.tap(SELECT_ENC);
			CHECK(getCurrentUI() != &deluge::gui::context_menu::clip_settings::clipSettings);
		}
		CHECK(getCurrentUI() != &sessionView);
		deleteWhatWaits(player, Ends::stop);
		POINTERS_EQUAL(&sessionView, getCurrentUI());
		sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
		theSongViewIsUp(player);
	}
}

// Another clip's pad held meanwhile stays held, with the gold knobs on it.
TEST(OpenClipView, AnotherClipsPadHeldInTheGridStaysHeld) {
	if (noRealCard()) {
		return;
	}
	for (Track const track : {Track::synth, Track::kit, Track::audio}) {
		for (Ends const ends : kEveryEnd) {
			Player player;
			anOverdubThatWaits(player, track);
			Clip* const other = currentSong->sessionClips.getClipAtIndex(track == Track::synth ? 2 : 0);
			int const x = holdInTheGrid(other);
			deleteWhatWaits(player, ends);
			isHeld(other);
			sessionView.modEncoderAction(0, 1);
			player.run(5);
			sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
			nothingIsHeld();
			theSongViewIsUp(player);
		}
	}
}

// In the rows a press of its pad deletes it, so only another clip can be held as it goes: above it here.
TEST(OpenClipView, AClipHeldInTheRowsStaysHeld) {
	if (noRealCard()) {
		return;
	}
	for (Ends const ends : kEveryEnd) {
		for (int const held : {1, 2}) { // the overdub's source, and the other track's
			Player player;
			anOverdubThatWaits(player, Track::synth, SessionLayoutType::SessionLayoutTypeRows);
			Clip* const clip = currentSong->sessionClips.getClipAtIndex(held);
			int const y = held - currentSong->songViewYScroll;
			sessionView.padAction(3, y, 127);
			isHeld(clip);
			deleteWhatWaits(player, ends);
			isHeld(clip);
			sessionView.modEncoderAction(0, 1);
			player.run(5);
			sessionView.padAction(3, y, 0);
			nothingIsHeld();
			theSongViewIsUp(player);
		}
	}
}
// Below the overdub, the held clip moves up a row as the overdub goes, and the hold with it (engine patch 0152). The loop command
// then makes an overdub of that clip, below it, which moves it up once more; letting go of the pad it was pressed on ends the hold.
TEST(OpenClipView, AClipHeldInTheRowsBelowIsStillHeldARowHigher) {
	if (noRealCard()) {
		return;
	}
	for (Ends const ends : kEveryEnd) {
		std::string const when = "ended by " + std::to_string(int(ends));
		Player player;
		anOverdubThatWaits(player, Track::audio, SessionLayoutType::SessionLayoutTypeRows);
		Clip* const below = currentSong->sessionClips.getClipAtIndex(0);
		CHECK(currentSong->sessionClips.getClipAtIndex(1)->isPendingOverdub);
		int const y = -currentSong->songViewYScroll;
		sessionView.padAction(3, y, 127);
		LONGS_EQUAL_TEXT(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode, when.c_str());
		isHeld(below);
		AudioEngine::audioSampleTimer += kSampleRate; // no tap, which would open the clip
		deleteWhatWaits(player, ends);
		LONGS_EQUAL_TEXT(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode, when.c_str());
		isHeld(below);
		if (ends == Ends::theLoopCommand) {
			below->armedForRecording = true;
			playbackHandler.recording = RecordingMode::NORMAL;
			playbackHandler.loopCommand(OverDubType::Normal);
			LONGS_EQUAL(3, currentSong->sessionClips.getNumElements());
			CHECK(currentSong->sessionClips.getClipAtIndex(0)->isPendingOverdub);
			POINTERS_EQUAL(below->output, currentSong->sessionClips.getClipAtIndex(0)->output);
			POINTERS_EQUAL(below, currentSong->sessionClips.getClipAtIndex(1));
			isHeld(below);
			playbackHandler.loopCommand(OverDubType::Normal); // and deletes it again
			LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
			isHeld(below);
		}
		sessionView.modEncoderAction(0, 1);
		player.run(5);
		sessionView.padAction(3, y, 0);
		nothingIsHeld();
		theSongViewIsUp(player);
	}
}
// An overdub that has begun to record is taken away by an undo itself, and not as one that waits.
TEST(OpenClipView, AClipHeldInTheRowsBelowIsStillHeldAsARecordingIsUndone) {
	if (noRealCard()) {
		return;
	}
	Player player;
	Clip* const overdub = anOverdubThatWaits(player, Track::audio, SessionLayoutType::SessionLayoutTypeRows);
	for (int i = 0; i < 1000 && overdub->isPendingOverdub; i++) {
		player.run(1);
	}
	CHECK_FALSE(overdub->isPendingOverdub);
	Clip* const below = currentSong->sessionClips.getClipAtIndex(0);
	int const y = -currentSong->songViewYScroll;
	sessionView.padAction(3, y, 127);
	isHeld(below);
	AudioEngine::audioSampleTimer += kSampleRate; // no tap
	player.tap(BACK);
	LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
	isHeld(below);
	sessionView.padAction(3, y, 0);
	nothingIsHeld();
}
// Save then deletes the clip held, not the one in the row it was pressed in.
TEST(OpenClipView, SaveDeletesTheClipHeldThoughItHasMovedUp) {
	if (noRealCard()) {
		return;
	}
	Player player;
	anOverdubThatWaits(player, Track::audio, SessionLayoutType::SessionLayoutTypeRows);
	Clip* const below = currentSong->sessionClips.getClipAtIndex(0);
	Clip* const other = currentSong->sessionClips.getClipAtIndex(2);
	int const y = -currentSong->songViewYScroll;
	sessionView.padAction(3, y, 127);
	isHeld(below);
	deleteWhatWaits(player, Ends::stop);
	isHeld(below);
	player.tap(SAVE);
	LONGS_EQUAL(1, currentSong->sessionClips.getNumElements());
	POINTERS_EQUAL(other, currentSong->sessionClips.getClipAtIndex(0));
	nothingIsHeld();
	sessionView.padAction(3, y, 0);
	nothingIsHeld();
}
TEST(OpenClipView, ItsPadPressedInTheRowsDeletesIt) {
	if (noRealCard()) {
		return;
	}
	Player player;
	anOverdubThatWaits(player, Track::synth, SessionLayoutType::SessionLayoutTypeRows);
	int const y = -currentSong->songViewYScroll;
	sessionView.padAction(3, y, 127);
	player.run(5);
	theSongViewIsUp(player);
	sessionView.padAction(3, y, 0);
	theSongViewIsUp(player);
}

// Save pressed with a pad held deletes its clip, as it did: an overdub that waits, or any other.
TEST(OpenClipView, SavePressedWithAPadHeldDeletesItsClip) {
	if (noRealCard()) {
		return;
	}
	for (bool const one_that_waits : {true, false}) {
		Player player;
		Clip* const waits = anOverdubThatWaits(player, Track::synth);
		Clip* const other = currentSong->sessionClips.getClipAtIndex(2);
		int const x = holdInTheGrid(one_that_waits ? waits : other);
		player.tap(SAVE);
		nothingIsHeld();
		LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
		LONGS_EQUAL(one_that_waits ? -1 : 0, currentSong->sessionClips.getIndexForClip(waits));
		LONGS_EQUAL(one_that_waits ? 1 : -1, currentSong->sessionClips.getIndexForClip(other));
		sessionView.gridHandlePads(x, kDisplayHeight - 1, 0);
		theSongViewIsUp(player);
	}
}
