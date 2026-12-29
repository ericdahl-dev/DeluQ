// The Push's Delete and Duplicate on Session's clips (command_path::DeleteClip, DuplicateClip), from the Push 2 through to
// the running firmware: Delete held and a clip's pad deletes it, Duplicate held and two pads copy one, and an undo takes
// either back, which on a Deluge it doesn't. Needs the card's song (HEADLESS_CARD): two synth clips.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path_engine.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "headless_song.h"
#include "hid/led/pad_leds.h"
#include "host_main.h"
#include "hid/matrix/matrix_driver.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_engine.h"
#include "io/midi/midi_follow.h"
#include "load_question.h"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/instrument/melodic_instrument.h"
#include "model/note/note_row.h"
#include "model/output.h"
#include "model/song/song.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "popup_text.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_drum.h"
#include "push_on_link.h"
#include "sampled_song.h"
#include "simulated_time.h"
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

using namespace sampled_song;

namespace {
constexpr uint8_t kShift = 49;
constexpr uint8_t kDelete = 118;
constexpr uint8_t kDuplicate = 88;
constexpr uint8_t kUndo = 119;

/// A song of a kit with two drums, OWN and SHARED, and two clips: one with both in it, one with SHARED alone.
std::string kitSong() {
	std::string drums, both, shared;
	for (int drum = 0; drum < 2; drum++) {
		drums += std::string("<sound name=\"") + (drum == 0 ? "OWN" : "SHARED")
		         + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" "
		           "modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
		std::string const row = "<noteRow drumIndex=\"" + std::to_string(drum)
		                        + "\" noteData=\"0x000000000000006064140000006000000060"
		                          "6414\">\n<soundParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" "
		                          "volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\">\n<envelope1 attack=\"0x80000000\" "
		                          "decay=\"0xE6666654\" sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n</soundParams>\n"
		                          "</noteRow>\n";
		both += row;
		shared += drum == 1 ? row : "";
	}
	auto const clip = [](std::string const& rows, bool on) {
		return "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"TWO\" instrumentPresetFolder=\"KITS\" "
		       "isPlaying=\"" + std::to_string(on)
		       + "\" isSoloing=\"0\" length=\"384\" section=\"0\" affectEntire=\"0\">\n<kitParams volume=\"0x00000000\" "
		         "pan=\"0x00000000\" />\n<noteRows>\n" + rows + "</noteRows>\n</instrumentClip>\n";
	};
	std::string text = SongFile().text();
	text.insert(text.find("</instruments>"), "<kit presetName=\"TWO\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                                             + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n");
	text.insert(text.find("</sessionClips>"), clip(both, true) + clip(shared, false));
	return text;
}
} // namespace

TEST_GROUP(ClipCommands) {
	std::unique_ptr<PushOnLink> link;
	std::optional<SimulatedTime> time;
	std::optional<LearnedMIDI> followWas;
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		host_main::run(0); // The scheduler's tasks, which simulated time needs there
		time.emplace([] {});
		link = std::make_unique<PushOnLink>();
		command_path::install();
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
		currentSong->songViewYScroll = 0;
		changeRootUI(&sessionView);
		runFirmware();
		ready = true;
		CHECK_EQUAL(2, clips().size());
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		if (followWas) {
			midiEngine.midiFollowChannelType[0] = *followWas;
			midiFollow.clearStoredClips();
		}
		actionLogger.deleteAllLogs();
		command_path::uninstall();
		link.reset();
		time.reset();
		AudioEngine::killAllVoices();
		AudioEngine::voices_started_this_render = 0;
	}
	void runFirmware(int slices = 5) {
		for (int i = 0; i < slices; i++) {
			link->pump();
			time->run(0.01);
			AudioEngine::audioSampleTimer += 441;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
	}
	void press(uint8_t cc, bool down) {
		link->fromPush({0xB0, cc, uint8_t(down ? 127 : 0)});
		runFirmware(2);
	}
	/// A pad of this row pressed and let go.
	void tapRow(int row) {
		link->fromPush({0x90, uint8_t(36 + 8 * row + 3), 100});
		link->fromPush({0x80, uint8_t(36 + 8 * row + 3), 0});
		runFirmware();
	}
	static std::vector<Clip*> clips() {
		std::vector<Clip*> all;
		for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
			all.push_back(currentSong->sessionClips.getClipAtIndex(i));
		}
		return all;
	}
	static std::string popup() { return popup_text::slot().read().text.data(); }
	void deleteRow(int row) {
		press(kDelete, true);
		tapRow(row);
		press(kDelete, false);
	}
	void undo() {
		press(kUndo, true);
		press(kUndo, false);
	}
	void redo() {
		press(kShift, true);
		undo();
		press(kShift, false);
	}
};

TEST(ClipCommands, DeleteHeldAndAClipsPadDeletesItAndUndoBringsItBack) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	Output* const track = before[1]->output;
	deleteRow(1);
	CHECK((clips() == std::vector<Clip*>{before[0]}));
	CHECK(isNoUIModeActive());
	POINTERS_EQUAL(&sessionView, getCurrentUI());
	actionLogger.undo();
	runFirmware();
	CHECK((clips() == before)); // the very clip, in its place
	POINTERS_EQUAL(track, before[1]->output);
	actionLogger.redo();
	runFirmware();
	CHECK_EQUAL(1, clips().size());
	actionLogger.undo();
	runFirmware();
	CHECK((clips() == before));
}

// A MIDI Follow key held across Delete is let go at deletion, not at the physical key-up. Another clip keeps its note.
TEST(ClipCommands, DeleteAndRedoReleaseOnlyTheDeletedClipsMidiFollowNotes) {
	if (!ready) {
		return;
	}
	loadSong(SongFile().synth("type=\"sine\"", "", "").synth("type=\"sine\"", "", ""));
	PadLEDs::skipGreyoutFade();
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	currentSong->songViewYScroll = 0;
	changeRootUI(&sessionView);
	runFirmware();
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	auto const before = clips();
	CHECK_EQUAL(2, before.size());
	CHECK(before[0]->output->type == OutputType::SYNTH && before[1]->output->type == OutputType::SYNTH);
	auto* const other = static_cast<MelodicInstrument*>(before[0]->output);
	auto* const deleted = static_cast<MelodicInstrument*>(before[1]->output);
	CHECK(other != deleted);

	auto& followA = midiEngine.midiFollowChannelType[0];
	followWas = followA;
	followA.cable = &MIDIDeviceManager::dinMIDIPorts;
	followA.channelOrZone = 0;
	auto const key = [](bool on, int note) {
		bool thru = false;
		playbackHandler.noteMessageReceived(MIDIDeviceManager::dinMIDIPorts, on, 0, note, on ? 100 : kDefaultLiftValue, &thru);
	};
	currentSong->setCurrentClip(before[0]);
	key(true, 64);
	currentSong->setCurrentClip(before[1]);
	key(true, 60);
	CHECK(other->isNoteAuditioning(64));
	CHECK(deleted->isNoteAuditioning(60));
	deleteRow(1);
	CHECK_EQUAL(1, clips().size());
	CHECK_FALSE(deleted->isNoteAuditioning(60));
	CHECK(other->isNoteAuditioning(64));
	key(false, 60);

	undo();
	CHECK((clips() == before));
	currentSong->setCurrentClip(before[1]);
	key(true, 60);
	CHECK(deleted->isNoteAuditioning(60));
	redo();
	CHECK_EQUAL(1, clips().size());
	CHECK_FALSE(deleted->isNoteAuditioning(60));
	CHECK(other->isNoteAuditioning(64));
	key(false, 60);
	key(false, 64);
	CHECK_FALSE(other->isNoteAuditioning(64));
}

TEST(ClipCommands, UndoRestoresTheDeletedClipsLaunchMacros) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	Clip* const clip = before[1];
	auto& macros = currentSong->sessionMacros;
	macros[0] = macros[7] = {CLIP_LAUNCH, clip, clip->output, clip->section};
	macros[3] = {CLIP_LAUNCH, before[0], before[0]->output, before[0]->section};
	deleteRow(1);
	CHECK_EQUAL(1, clips().size());
	CHECK_EQUAL(NO_MACRO, macros[0].kind);
	CHECK_EQUAL(NO_MACRO, macros[7].kind);
	CHECK_EQUAL(CLIP_LAUNCH, macros[3].kind);
	POINTERS_EQUAL(before[0], macros[3].clip);

	undo();
	CHECK((clips() == before));
	for (int const slot : {0, 7}) {
		CHECK_EQUAL(CLIP_LAUNCH, macros[slot].kind);
		POINTERS_EQUAL(clip, macros[slot].clip);
	}
	bool const wasActive = clip->activeIfNoSolo;
	view.activateMacro(0);
	CHECK_EQUAL(!wasActive, clip->activeIfNoSolo);

	redo();
	CHECK_EQUAL(1, clips().size());
	CHECK_EQUAL(NO_MACRO, macros[0].kind);
	CHECK_EQUAL(NO_MACRO, macros[7].kind);
	macros[7] = macros[3]; // That slot was assigned to another clip while the deleted clip was away.
	undo();
	CHECK((clips() == before));
	CHECK_EQUAL(CLIP_LAUNCH, macros[0].kind);
	POINTERS_EQUAL(clip, macros[0].clip);
	CHECK_EQUAL(CLIP_LAUNCH, macros[7].kind);
	POINTERS_EQUAL(before[0], macros[7].clip);
}

// While the song plays, the clip among those that sound: deleted, brought back sounding, and the song goes on.
TEST(ClipCommands, WhilePlayingToo) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	playbackHandler.playButtonPressed(0);
	runFirmware(10);
	int row = before[1]->activeIfNoSolo ? 1 : 0;
	CHECK(before[size_t(row)]->activeIfNoSolo);
	deleteRow(row);
	CHECK_EQUAL(1, clips().size());
	runFirmware(20);
	actionLogger.undo();
	runFirmware(20);
	CHECK((clips() == before));
	CHECK_TRUE(before[size_t(row)]->activeIfNoSolo);
	CHECK_TRUE(playbackHandler.isEitherClockActive());
}

// An empty row makes no track, which a press there does without Delete; and the last clip stays, as on the Deluge.
TEST(ClipCommands, DeleteMakesNoTrackAndLeavesTheLastClip) {
	if (!ready) {
		return;
	}
	deleteRow(5);
	CHECK_EQUAL(2, clips().size());
	CHECK_FALSE(matrixDriver.isPadPressed(3, 5));
	deleteRow(1);
	deleteRow(0);
	CHECK_EQUAL(1, clips().size());
	STRCMP_EQUAL("Can't remove final clip", popup().c_str());
	press(kDelete, true);
	press(kDelete, false);
	STRCMP_EQUAL("Hold and press a clip", popup().c_str());
}

// A clip the arrangement plays stays there, as the Deluge has it, and that can't be undone: it says so.
TEST(ClipCommands, AClipInTheArrangementIsKeptThere) {
	if (!ready) {
		return;
	}
	Clip* const clip = clips()[1];
	int32_t const index = clip->output->clipInstances.insertAtKey(0);
	ClipInstance* const instance = clip->output->clipInstances.getElement(index);
	instance->clip = clip;
	instance->length = clip->loopLength;
	deleteRow(1);
	CHECK_EQUAL(1, clips().size());
	CHECK_EQUAL(1, currentSong->arrangementOnlyClips.getNumElements());
	STRCMP_EQUAL("Kept in arranger. No undo", popup().c_str());
}

TEST(ClipCommands, DuplicateHeldAClipThenARowCopiesItAndUndoTakesTheCopyAway) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	for (auto const [from, to] : {std::pair{0, 1}, std::pair{1, 0}, std::pair{1, 6}}) {
		press(kDuplicate, true);
		tapRow(from);
		CHECK((clips() == before));
		tapRow(to);
		press(kDuplicate, false);
		auto const after = clips();
		CHECK_EQUAL(3, after.size());
		int copies = 0;
		for (Clip* const clip : after) {
			if (clip != before[0] && clip != before[1]) {
				copies++;
				POINTERS_EQUAL(before[size_t(from)]->output, clip->output);
			}
		}
		CHECK_EQUAL(1, copies);
		int const scrollAfter = to < from ? 1 : 0;
		CHECK_EQUAL(scrollAfter, currentSong->songViewYScroll);
		undo();
		CHECK((clips() == before));
		CHECK_EQUAL(0, currentSong->songViewYScroll);
		redo();
		CHECK((clips() == after));
		CHECK_EQUAL(scrollAfter, currentSong->songViewYScroll);
		undo();
		CHECK((clips() == before));
		CHECK_EQUAL(0, currentSong->songViewYScroll);
	}
}

// Wherever the copy goes, the view scrolled or not: undo takes away the copy, never one of the player's own clips. Twelve
// clips, more than the eight rows show.
TEST(ClipCommands, UndoOfACopyNeverTakesTheWrongClip) {
	if (!ready) {
		return;
	}
	while (clips().size() < 12) {
		sessionView.cloneClip(0, 1);
		currentSong->songViewYScroll = 0;
	}
	actionLogger.deleteAllLogs();
	auto const before = clips();
	for (int const scroll : {0, 2, 4, -3, 7}) { // 4: the last clip in the top row; -3 and 7: empty rows below and above
		for (int const from : {0, 3, 4, 7}) {
			for (int const to : {0, 1, 4, 6, 7}) {
				currentSong->songViewYScroll = scroll;
				int const index = from + scroll;
				if (from == to || index < 0 || index >= int(before.size())) {
					continue;
				}
				press(kDuplicate, true);
				tapRow(from);
				tapRow(to);
				press(kDuplicate, false);
				auto after = clips();
				CHECK_EQUAL(13, after.size());
				std::erase_if(after, [&before](Clip* clip) { return std::ranges::find(before, clip) == before.end(); });
				CHECK((after == before)); // the player's own, in their order, and one more
				actionLogger.undo();
				runFirmware();
				CHECK((clips() == before));
			}
		}
	}
}

// The view scrolled between the two presses, by the touch strip say: the clip pressed first is copied, wherever it is by
// then, not the one in the row it had. The copy comes up in the row pressed.
TEST(ClipCommands, DuplicateCopiesTheClipPressedThoughTheViewScrollsBetween) {
	if (!ready) {
		return;
	}
	while (clips().size() < 12) {
		sessionView.cloneClip(0, 1);
		currentSong->songViewYScroll = 0;
	}
	actionLogger.deleteAllLogs();
	auto const before = clips();
	for (size_t i = 0; i < before.size(); i++) {
		before[i]->section = uint8_t(i); // a copy is in the section after its clip's, which tells whose it is
	}
	int const source = 4;
	for (int const scroll : {0, 2, 3, 5, 9, -2}) {
		for (int const to : {0, 1, 2, 7}) {
			currentSong->songViewYScroll = 3;
			press(kDuplicate, true);
			tapRow(source - 3);
			currentSong->songViewYScroll = scroll;
			tapRow(to);
			press(kDuplicate, false);
			if (scroll + to == source) { // the clip itself: still nowhere to copy it to
				CHECK((clips() == before));
				continue;
			}
			auto const after = clips();
			CHECK_EQUAL(13, after.size());
			auto const copy = std::ranges::find_if(
			    after, [&before](Clip* clip) { return std::ranges::find(before, clip) == before.end(); });
			CHECK_EQUAL(source + 1, (*copy)->section);
			if (scroll + to >= 0 && scroll + to < 12) {
				CHECK_EQUAL(to, int(copy - after.begin()) - currentSong->songViewYScroll);
			}
			undo();
			CHECK((clips() == before));
			CHECK_EQUAL(scroll, currentSong->songViewYScroll);
		}
	}
}

// The clip pressed first is deleted before the second press, and another may have its memory by then: nothing is copied, and
// it says so. The next press is a first one again.
TEST(ClipCommands, DuplicateCopiesNothingOnceTheClipPressedIsGone) {
	if (!ready) {
		return;
	}
	sessionView.cloneClip(0, 1);
	currentSong->songViewYScroll = 0;
	runFirmware();
	press(kDuplicate, true);
	tapRow(1);
	sessionView.removeClip(clips()[1]);
	sessionView.cloneClip(0, 1);
	currentSong->songViewYScroll = 0;
	auto const before = clips();
	tapRow(5);
	CHECK((clips() == before));
	STRCMP_EQUAL("That clip is gone", popup().c_str());
	tapRow(0);
	STRCMP_EQUAL("Now press where to", popup().c_str());
	tapRow(5);
	press(kDuplicate, false);
	CHECK_EQUAL(before.size() + 1, clips().size());
}

// Another song comes up between the presses: nothing of it is copied by a press meant for the last one's clip.
TEST(ClipCommands, DuplicateForgetsTheClipWithItsSong) {
	if (!ready) {
		return;
	}
	press(kDuplicate, true);
	tapRow(0);
	loadHeadlessSong();
	PadLEDs::skipGreyoutFade();
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	currentSong->songViewYScroll = 0;
	changeRootUI(&sessionView);
	runFirmware();
	auto const before = clips();
	tapRow(1);
	press(kDuplicate, false);
	CHECK((clips() == before));
}

// Duplicate let go and held again: the first press of the last time is forgotten.
TEST(ClipCommands, DuplicateHeldAgainStartsAgain) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	press(kDuplicate, true);
	tapRow(0);
	press(kDuplicate, false);
	press(kDuplicate, true);
	tapRow(1);
	press(kDuplicate, false);
	CHECK((clips() == before));
}

// A pending overdub on the clip's track: the firmware deletes it when playback stops, and the track with it if no clip is
// left there, but not the undo history. So that delete is no step of it, and what was in it is gone, as on the Deluge.
TEST(ClipCommands, AClipWithAPendingOverdubOnItsTrackIsDeletedForGood) {
	if (!ready) {
		return;
	}
	Clip* const clip = clips()[1];
	Output* const track = clip->output;
	sessionView.cloneClip(1, 2);
	currentSong->songViewYScroll = 0;
	for (Clip* const other : clips()) {
		if (other != clip && other->output == track) {
			other->isPendingOverdub = true;
		}
	}
	actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	auto const all = clips();
	deleteRow(int(std::ranges::find(all, clip) - all.begin()));
	CHECK_EQUAL(2, clips().size());
	STRCMP_EQUAL("Clip deleted. No undo", popup().c_str());
	POINTERS_EQUAL(nullptr, actionLogger.firstAction[BEFORE]);
	currentSong->deletePendingOverdubs(); // as playback's stop does
	runFirmware();
	actionLogger.undo();
	CHECK_EQUAL(1, clips().size());
}

// Where the firmware only says why it won't, the undo history is left alone: the last clip, and the one the tempo is tied to.
TEST(ClipCommands, ARefusedDeleteKeepsTheUndoHistory) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	currentSong->setInputTickScaleClip(before[1]);
	Action* const earlier = actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	deleteRow(1);
	CHECK((clips() == before));
	POINTERS_EQUAL(earlier, actionLogger.firstAction[BEFORE]);
	currentSong->setInputTickScaleClip(nullptr);
	deleteRow(1);
	Action* const deletion = actionLogger.firstAction[BEFORE];
	CHECK(deletion != nullptr && deletion != earlier);
	deleteRow(0);
	CHECK_EQUAL(1, clips().size());
	POINTERS_EQUAL(deletion, actionLogger.firstAction[BEFORE]);
	actionLogger.undo();
	runFirmware();
	CHECK((clips() == before));
}

// A save frees each drum of a kit that no clip of the song uses, as its place would shift the others' (Kit's
// writeDataToFile()): one that only a deleted clip has, which the undo history still holds, among them. Then the clip can't
// come back with a row for a drum that is gone. A plain drum and one with a hosted engine; stopped and playing; the
// deleted clip the kit's active one or not.
TEST(ClipCommands, AKitsClipDeletedThenTheSongSavedComesBackWithNoFreedDrum) {
	if (!ready) {
		return;
	}
	for (bool const isHosted : {false, true}) {
		for (bool const playing : {false, true}) {
			for (bool const active : {true, false}) {
				mountTheCard();
				std::string const text = kitSong();
				writeCardFile("SONGS/DELUQKIT.XML", text.data(), text.size());
				loadSong("SONGS/DELUQKIT.XML");
				PadLEDs::skipGreyoutFade();
				currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
				currentSong->songViewYScroll = 0;
				changeRootUI(&sessionView);
				runFirmware();
				auto const before = clips();
				CHECK_EQUAL(2, before.size());
				size_t const own = static_cast<InstrumentClip*>(before[0])->noteRows.getNumElements() == 2 ? 0 : 1;
				auto* const kit = static_cast<Kit*>(before[own]->output);
				CHECK(kit->type == OutputType::KIT);
				Drum* const drum = kit->getDrumFromName("OWN");
				CHECK(static_cast<InstrumentClip*>(before[own])->getNoteRowForDrum(drum) != nullptr);
				CHECK(static_cast<InstrumentClip*>(before[1 - own])->getNoteRowForDrum(drum) == nullptr);
				if (isHosted) {
					static_cast<SoundDrum*>(drum)->hosted_.set(hosted::Kind::FM1_8P);
				}
				if (!active) {
					session.toggleClipStatus(before[1 - own], nullptr, true, 0);
				}
				if (playing) {
					playbackHandler.playButtonPressed(0);
				}
				runFirmware(10);
				actionLogger.deleteAllLogs();
				deleteRow(int(own));
				CHECK_EQUAL(1, clips().size());
				CHECK(actionLogger.firstAction[BEFORE] != nullptr);
				runFirmware(10);

				char const* const path = "SONGS/DELUQKI2.XML";
				f_unlink(path);
				CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
				currentSong->writeToFile();
				CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n",
				                                            "\n</song>\n")
				      == Error::NONE);
				CHECK_EQUAL(-1, kit->getDrumIndex(drum)); // or this test shows nothing
				actionLogger.undo();
				runFirmware(10);
				for (Clip* const clip : clips()) {
					auto& rows = static_cast<InstrumentClip*>(clip)->noteRows;
					for (int row = 0; row < rows.getNumElements(); row++) {
						CHECK(kit->getDrumIndex(rows.getElement(row)->drum) != -1);
					}
				}
				CHECK_EQUAL(1, clips().size()); // the step is dropped, and with it what the history held
				POINTERS_EQUAL(nullptr, actionLogger.firstAction[BEFORE]);
				actionLogger.redo();
				runFirmware(20);
				CHECK_EQUAL(1, clips().size());
				if (playbackHandler.isEitherClockActive()) {
					playbackHandler.endPlayback();
				}
			}
		}
	}
	f_unlink("SONGS/DELUQKIT.XML");
	f_unlink("SONGS/DELUQKI2.XML");
}

// The song browser asks whether there is unsaved work, by what a save would write (song_changes.h). That is no save: with the
// browser closed again, undo brings back the clip that alone had one of its kit's drums, and that drum with it.
TEST(ClipCommands, AKitsClipDeletedComesBackAfterTheSongBrowserWasOpen) {
	if (!ready) {
		return;
	}
	mountTheCard();
	std::string const text = kitSong();
	writeCardFile("SONGS/DELUQKIT.XML", text.data(), text.size());
	loadSong("SONGS/DELUQKIT.XML");
	PadLEDs::skipGreyoutFade();
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	currentSong->songViewYScroll = 0;
	changeRootUI(&sessionView);
	runFirmware(10);
	auto const before = clips();
	CHECK_EQUAL(2, before.size());
	size_t const own = static_cast<InstrumentClip*>(before[0])->noteRows.getNumElements() == 2 ? 0 : 1;
	auto* const kit = static_cast<Kit*>(before[own]->output);
	Drum* const drum = kit->getDrumFromName("OWN");
	actionLogger.deleteAllLogs();
	deleteRow(int(own));
	CHECK_EQUAL(1, clips().size());
	runFirmware(10);

	CHECK(openUI(&loadSongUI));
	for (int i = 0; i < 100 && currentUIMode != UI_MODE_NONE; i++) {
		runFirmware(5); // the browser scrolls in
	}
	runFirmware(10); // and its look at the song
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
	CHECK(load_question::changed().work);
	loadSongUI.close();
	runFirmware(10);
	POINTERS_EQUAL(&sessionView, getCurrentUI());
	CHECK(kit->getDrumIndex(drum) != -1);
	CHECK(actionLogger.firstAction[BEFORE] != nullptr);
	undo();
	runFirmware(10);
	CHECK((clips() == before));
	CHECK(static_cast<InstrumentClip*>(before[own])->getNoteRowForDrum(drum) != nullptr);
	CHECK_FALSE(load_question::changed().work); // the song is as its file again
	f_unlink("SONGS/DELUQKIT.XML");
}

// The kit's only clip deleted, the kit stays with no clip, and a save keeps its drums: undo still works after it.
TEST(ClipCommands, AKitsOnlyClipComesBackAfterASaveToo) {
	if (!ready) {
		return;
	}
	mountTheCard();
	SongFile song;
	song.synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}}));
	std::string text = song.text();
	std::string const kits = kitSong();
	size_t const kitAt = kits.find("<kit ");
	text.insert(text.find("</instruments>"), kits.substr(kitAt, kits.find("</instruments>") - kitAt));
	size_t const clipAt = kits.find("<instrumentClip ");
	size_t const clipEnd = kits.find("</instrumentClip>\n") + 18;
	text.insert(text.find("</sessionClips>"), kits.substr(clipAt, clipEnd - clipAt));
	writeCardFile("SONGS/DELUQKIT.XML", text.data(), text.size());
	loadSong("SONGS/DELUQKIT.XML");
	PadLEDs::skipGreyoutFade();
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	currentSong->songViewYScroll = 0;
	changeRootUI(&sessionView);
	runFirmware();
	auto const before = clips();
	CHECK_EQUAL(2, before.size());
	size_t const kitsClip = before[0]->output->type == OutputType::KIT ? 0 : 1;
	auto* const kit = static_cast<Kit*>(before[kitsClip]->output);
	Drum* const drum = kit->getDrumFromName("OWN");
	actionLogger.deleteAllLogs();
	deleteRow(int(kitsClip));
	CHECK_EQUAL(1, clips().size());
	char const* const path = "SONGS/DELUQKI2.XML";
	f_unlink(path);
	CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n")
	      == Error::NONE);
	CHECK(kit->getDrumIndex(drum) != -1);
	actionLogger.undo();
	runFirmware(10);
	CHECK((clips() == before));
	CHECK(static_cast<InstrumentClip*>(before[kitsClip])->getNoteRowForDrum(drum) != nullptr);
	f_unlink("SONGS/DELUQKIT.XML");
	f_unlink("SONGS/DELUQKI2.XML");
}
