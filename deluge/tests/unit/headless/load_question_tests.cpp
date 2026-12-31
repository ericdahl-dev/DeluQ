// The question before a song is loaded over work that isn't saved (../firmware/load_question.h; docs/ux/push-everyday.md,
// section 5): on a song in the running engine, chosen in the song browser as a press of the select encoder chooses it.
#include "sampled_song.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "gui/context_menu/clear_song.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "OSLikeStuff/scheduler_api.h"
#include "hid/button.h"
#include "host_audio.h"
#include "load_question.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "popup_text.h"
#include "hid/display/display.h"
#include "model/sample/sample.h"
#include "model/sample/sample_recorder.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_instrument.h"
#include "storage/multi_range/multi_range.h"
#include "host_main.h"
#include "song_changes.h"
#include "song_file_hooks.h"
#include "simulated_song_wait.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace sampled_song;
using load_question::Choice;

namespace {
char const* const kOurs = "SONGS/DELUQTST.XML";
char const* const kOther = "SONGS/DELUQLQB.XML";
char const* const kNext = "SONGS/DELUQTSU.XML"; ///< The one after ours in the folder

InstrumentClip& clip(int n) {
	return *static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(n));
}

/// The song files on the card.
std::set<std::string> songFiles() {
	std::set<std::string> names;
	DIR dir;
	FILINFO info;
	if (f_opendir(&dir, "SONGS") == FR_OK) {
		while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0) {
			names.insert(info.fname);
		}
		f_closedir(&dir);
	}
	return names;
}

/// Two songs on the card, the first loaded: the second has one track, the first two.
void loadOursWithAnotherOnTheCard() {
	auto const path = putWav("QUESTION", 1, sine(441));
	std::string const osc = "type=\"sample\" loopMode=\"2\" fileName=\"" + path + "\"";
	std::string const zone = "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n";
	std::string const other = SongFile(100).synth(osc, zone, SongFile::row(67, {{0, 48}})).text();
	mountTheCard();
	for (std::string const& name : songFiles()) {
		if (name.starts_with("DELUQTST") || name.starts_with("DELUQLQB") || name.starts_with("DELUQTSU")) {
			f_unlink(("SONGS/" + name).c_str());
		}
	}
	writeCardFile(kOther, other.data(), other.size());
	writeCardFile(kNext, other.data(), other.size());
	loadSong(SongFile(120)
	             .synth(osc, zone, SongFile::row(60, {{0, 96}, {192, 96}}))
	             .synth(osc, zone, SongFile::row(64, {{96, 96}})));
	host_main::run(0.1);
}

/// The song browser open on the other song.
void browseToTheOther() {
	String name, dir;
	name.set(&currentSong->name);
	dir.set(&currentSong->dirPath);
	currentSong->setSongFullPath(kOther);
	CHECK(openUI(&loadSongUI));
	currentSong->name.set(&name);
	currentSong->dirPath.set(&dir);
	for (int i = 0; i < 30 && currentUIMode != UI_MODE_NONE; i++) {
		host_main::run(0.1); // the browser scrolls in, and takes no press until it has
	}
	STRCMP_EQUAL("DELUQLQB", QwertyUI::enteredText.get());
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
	CHECK_EQUAL(0, int(currentUIMode));
}
void pressSelect() {
	loadSongUI.buttonAction(deluge::hid::button::SELECT_ENC, true, false);
	loadSongUI.buttonAction(deluge::hid::button::SELECT_ENC, false, false);
}
void chooseTheOther() {
	browseToTheOther();
	pressSelect();
}

/// Shift + Browse in song view: the Deluge's own question before a new song.
void askForANewSong() {
	changeRootUI(&sessionView);
	for (int i = 0; i < 30 && currentUIMode != UI_MODE_NONE; i++) {
		host_main::run(0.1);
	}
	CHECK_EQUAL(0, int(currentUIMode));
	CHECK(deluge::gui::context_menu::clearSong.setupAndCheckAvailability());
	CHECK(openUI(&deluge::gui::context_menu::clearSong));
	host_main::run(0.05);
}

void editANote() {
	clip(0).noteRows.getElement(0)->notes.getElement(1)->setLength(48);
}

int tracks() {
	int n = 0;
	for (Output* o = currentSong->firstOutput; o != nullptr; o = o->next) {
		n++;
	}
	return n;
}
} // namespace

TEST_GROUP(LoadQuestion) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	void setup() override {
		if (card) {
			command_path::install(); // with the question's hooks, and its look at each turn of the firmware's loop
			loadOursWithAnotherOnTheCard();
			// An output, so that the firmware's time goes on: its timers, which the browser's scrolling in waits for,
			// count the samples rendered
			CHECK(host_audio::start("null"));
			host_main::run(0.05);
		}
	}
	void teardown() override {
		if (card) {
			if (getCurrentUI() == &loadSongUI) {
				loadSongUI.close();
			}
			if (playbackHandler.isEitherClockActive()) {
				playbackHandler.endPlayback();
			}
			host_audio::stop();
			command_path::uninstall();
		}
	}
};

// A song just loaded doesn't change by itself: what a save would write of its work is the same right after the load and
// a while later, stopped and playing.
TEST(LoadQuestion, ASongLoadedStaysAsItsFile) {
	if (!card) {
		return;
	}
	auto const values = [] {
		std::map<std::string, std::string> all;
		song_changes::now([&](song_changes::Kind kind, std::string const& where, std::string const& value) {
			if (kind == song_changes::Kind::work) {
				all[where + "#" + std::to_string(all.count(where))] += value + "|";
			}
		});
		return all;
	};
	loadSong(kOurs);
	auto const loaded = values();
	uint64_t const sum = song_changes::now().work;
	host_main::run(0.3);
	playbackHandler.playButtonPressed(0);
	host_main::run(0.3);
	playbackHandler.endPlayback();
	host_main::run(0.1);
	std::string differs;
	auto const later = values();
	for (auto const& [where, value] : later) {
		auto const was = loaded.find(where);
		if (was == loaded.end() || was->second != value) {
			differs += where + ": " + (was == loaded.end() ? "(none)" : was->second) + " -> " + value + "\n";
		}
	}
	STRCMP_EQUAL("", differs.c_str());
	CHECK_EQUAL(loaded.size(), later.size());
	CHECK(sum == song_changes::now().work);
	CHECK_FALSE(load_question::changed().work);
}

// Nothing done to the song: the other loads at the press, as it always did.
TEST(LoadQuestion, ASongWithNothingChangedLoadsAtOnce) {
	if (!card) {
		return;
	}
	CHECK_FALSE(load_question::changed().work);
	chooseTheOther();
	CHECK_FALSE(load_question::state().open());
	host_main::run(0.2);
	CHECK_EQUAL(1, tracks());
}

// A clip switched off is performance: the browser can say so, and nobody is asked.
TEST(LoadQuestion, PerformanceAloneNeverAsks) {
	if (!card) {
		return;
	}
	session.toggleClipStatus(&clip(1), nullptr, true, 0);
	host_main::run(0.1);
	CHECK_FALSE(load_question::changed().work);
	CHECK(load_question::changed().performance);
	// the browser says what a load would lose, from when it opens
	String name, dir;
	name.set(&currentSong->name);
	dir.set(&currentSong->dirPath);
	currentSong->setSongFullPath(kOther);
	CHECK(openUI(&loadSongUI));
	currentSong->name.set(&name);
	currentSong->dirPath.set(&dir);
	CHECK_FALSE(load_question::state().mutes); // not while it scrolls in
	for (int i = 0; i < 30 && currentUIMode != UI_MODE_NONE; i++) {
		host_main::run(0.1);
	}
	load_question::State const browser = load_question::state();
	CHECK(browser.phase == load_question::Phase::none);
	CHECK(browser.mutes);
	CHECK_FALSE(browser.volume);
	CHECK_FALSE(browser.tempo);
	loadSongUI.close();
	CHECK_FALSE(load_question::state().mutes);
	chooseTheOther();
	CHECK_FALSE(load_question::state().open());
	host_main::run(0.2);
	CHECK_EQUAL(1, tracks());
}

// A note changed: the press asks, with SAVE, THEN LOAD first, and loads nothing. Cancel leaves the browser on the song
// chosen and the song as it was.
TEST(LoadQuestion, WorkChangedAsksAndCancelChangesNothing) {
	if (!card) {
		return;
	}
	editANote();
	CHECK(load_question::changed().work);
	song_changes::Song const edited = song_changes::now();
	chooseTheOther();
	load_question::State const asked = load_question::state();
	CHECK(asked.open());
	CHECK(asked.first == Choice::saveThenLoad);
	CHECK(asked.failed == load_question::Failed::no);
	CHECK_FALSE(asked.neverSaved);
	STRCMP_EQUAL("DELUQTST", asked.song.data());
	STRCMP_EQUAL("DELUQTST 2", asked.saveAs.data());
	STRCMP_EQUAL("DELUQLQB", asked.toLoad.data());
	CHECK(load_question::said() == asked); // as the surface reads it
	CHECK_EQUAL(2, tracks());
	// a second press by habit, of the firmware's own button, is still the question
	loadSongUI.buttonAction(deluge::hid::button::SELECT_ENC, true, false);
	CHECK(load_question::state().open());
	CHECK_EQUAL(2, tracks());
	CHECK(load_question::answer(Choice::cancel));
	CHECK_FALSE(load_question::state().open());
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
	CHECK_EQUAL(2, tracks());
	CHECK(edited == song_changes::now());
	CHECK_FALSE(load_question::answer(Choice::loadAnyway)); // no question, no answer
	CHECK_EQUAL(2, tracks());
}

// The firmware's Select encoder can move the browser before an answer or before its load task. Neither may use that file.
TEST(LoadQuestion, MovingTheBrowserCancelsTheQuestion) {
	if (!card) {
		return;
	}
	editANote();
	auto const files = songFiles();
	struct How {
		Choice choice;
		bool beforeTurn;
	};
	for (How const how : {How{Choice::loadAnyway, false}, How{Choice::saveThenLoad, false}, How{Choice::loadAnyway, true}}) {
		chooseTheOther();
		CHECK(load_question::state().open());
		command_path::AnswerLoad const answer{.choice = uint8_t(how.choice)};
		if (how.beforeTurn) {
			CHECK(command_path::act(answer));
			CHECK(load_question::said().phase == load_question::Phase::loading);
		}
		loadSongUI.selectEncoderAction(1);
		CHECK(std::string(QwertyUI::enteredText.get()) != "DELUQLQB");
		if (!how.beforeTurn) {
			CHECK_FALSE(command_path::act(answer));
		}
		host_main::run(0.2);
		CHECK(load_question::said().phase == load_question::Phase::none);
		POINTERS_EQUAL(&loadSongUI, getCurrentUI());
		CHECK_EQUAL(2, tracks());
		CHECK(load_question::changed().work);
		CHECK(files == songFiles());
		loadSongUI.close();
	}
}

// LOAD ANYWAY, as the command the Push sends: the other song, and no file written.
TEST(LoadQuestion, LoadAnywayLoadsAndWritesNothing) {
	if (!card) {
		return;
	}
	editANote();
	auto const files = songFiles();
	std::string const ours = readCardFile(kOurs);
	chooseTheOther();
	CHECK(load_question::state().open());
	CHECK(command_path::act(command_path::AnswerLoad{.choice = uint8_t(Choice::loadAnyway)}));
	host_main::run(0.2);
	CHECK_FALSE(load_question::state().open());
	CHECK_EQUAL(1, tracks());
	CHECK(files == songFiles());
	CHECK(ours == readCardFile(kOurs));
	CHECK_FALSE(load_question::changed().work); // the new song is as its file
}

// With the song playing the load waits for the loop's end. The answer doesn't: it comes back at once, the old song
// plays on with LOADING said, and the firmware's loop, the Push's commands in it, goes on until the new song is up.
TEST(LoadQuestion, AnAnswerDoesNotWaitForThePlayingSongsLoopToEnd) {
	if (!card) {
		return;
	}
	editANote();
	chooseTheOther();
	CHECK(load_question::state().open());
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.1);
	CHECK(load_question::answer(Choice::loadAnyway));
	CHECK_EQUAL(2, tracks());
	CHECK(load_question::said().phase == load_question::Phase::loading);
	CHECK(load_question::said().playing);
	for (int i = 0; i < 1000 && tracks() != 1; i++) {
		host_main::run(0.01);
	}
	host_main::run(0.1);
	CHECK_EQUAL(1, tracks());
	CHECK(load_question::said().phase == load_question::Phase::none);
}

// A song chosen while one plays, with nothing to ask about: LOADING is said, then how many loops until it starts, which
// Master sets meanwhile as the Deluge's select knob does; and once it is up, nothing.
TEST(LoadQuestion, ALoadThatWaitsForTheLoopsEndSaysHowManyAndMasterSetsThem) {
	if (!card) {
		return;
	}
	using load_question::Phase;
	browseToTheOther();
	host_audio::stop();
	SongWaitLoop loop;
	playbackHandler.setupPlaybackUsingInternalClock(); // the loop is 2 s: most of it is left once the song is read
	loop.run(0.02);
	// As the press asks, before the load, which may be too short for any other task to see
	CHECK_FALSE(hosted::song_file::asksBeforeLoad());
	bool const loading = load_question::said().phase == Phase::loading;
	// The press's task goes on until the new song is up, and the test with it: a hand of its own looks, and turns Master
	static struct {
		load_question::State armed;
		std::vector<int> loops; ///< One at first, then three asked for and seen, then one again
		int tracks = 0;         ///< The old song's, still, at the last
	} seen;
	seen = {};
	addOnceTask(&pressSelect, 100, 0, "press", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	TaskID const hand = addRepeatingTask(
	    [] {
		    auto const said = load_question::said();
		    size_t const step = seen.loops.size();
		    constexpr int kAwaited[] = {1, 3, 1}; // a detent at a time, so two is seen on the way or not
		    if (said.phase != Phase::armed || step == std::size(kAwaited) || (step != 0 && said.loops != kAwaited[step])) {
			    return;
		    }
		    seen.loops.push_back(said.loops);
		    if (step == 0) {
			    seen.armed = said;
		    }
		    if (step < 2) {
			    int const steps = step == 0 ? 16 : -16;
			    command_path::act(command_path::TurnMaster{.grip = 1, .steps = steps}, false);
		    }
		    else {
			    seen.tracks = tracks();
		    }
	    },
	    50, 0.0005, 0.0005, 0.01, "hand", RESOURCE_NONE);
	for (int i = 0; i < 1000 && tracks() != 1; i++) {
		loop.run(0.01);
	}
	loop.run(0.1);
	removeTask(hand);
	loop.checkWait();
	CHECK(loading);
	CHECK(seen.armed.playing);
	STRCMP_EQUAL("DELUQTST", seen.armed.song.data());
	STRCMP_EQUAL("DELUQLQB", seen.armed.toLoad.data());
	CHECK((seen.loops == std::vector<int>{1, 3, 1}));
	CHECK_EQUAL(2, seen.tracks);
	CHECK_EQUAL(1, tracks());
	CHECK(load_question::said().phase == Phase::none);
}

// The chosen song can't be loaded, with one playing: that plays on, and the display doesn't go on saying LOADING.
TEST(LoadQuestion, ALoadThatFailsGivesTheDisplayBack) {
	if (!card) {
		return;
	}
	std::string broken = SongFile().audioClip("", 0, 0, 384).text(); // a clip on a track there isn't
	std::string const track = "trackName=\"AUDIO1\"";
	CHECK(broken.find(track) != std::string::npos);
	broken.replace(broken.find(track), track.size(), "trackName=\"NOBODY\"");
	editANote();
	writeCardFile(kOther, broken.data(), broken.size());
	chooseTheOther();
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.1);
	CHECK(load_question::answer(Choice::loadAnyway));
	host_main::run(0.5);
	CHECK_EQUAL(2, tracks());
	CHECK(load_question::said().phase == load_question::Phase::none);
	POINTERS_EQUAL(&sessionView, getCurrentUI()); // no UI was open after it (engine patch 0063)
}

// The file chosen is no song at all: nothing of the one that plays is lost, nor its edits, and the browser is still up.
TEST(LoadQuestion, AFileThatIsNoSongCostsNothing) {
	if (!card) {
		return;
	}
	std::string const none = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound>\n</sound>\n";
	editANote();
	song_changes::Song const edited = song_changes::now();
	writeCardFile(kOther, none.data(), none.size());
	chooseTheOther();
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.1);
	CHECK(load_question::answer(Choice::loadAnyway));
	host_main::run(0.5);
	CHECK(load_question::said().phase == load_question::Phase::none);
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
	CHECK_EQUAL(2, tracks());
	CHECK(edited == song_changes::now());
	CHECK(load_question::changed().work); // still not saved, and asked about again
}

// SAVE, THEN LOAD: one new file, the old one as it was, the other song loaded; and the new file holds the edit.
TEST(LoadQuestion, SaveThenLoadSavesUnderANewNameAndLoads) {
	if (!card) {
		return;
	}
	editANote();
	song_changes::Song const edited = song_changes::now();
	auto const files = songFiles();
	std::string const ours = readCardFile(kOurs);
	chooseTheOther();
	CHECK(load_question::answer(Choice::saveThenLoad));
	host_main::run(0.2);
	CHECK_FALSE(load_question::state().open());
	CHECK_EQUAL(1, tracks());
	CHECK(ours == readCardFile(kOurs));
	auto const after = songFiles();
	CHECK_EQUAL(files.size() + 1, after.size());
	std::string made;
	for (std::string const& name : after) {
		if (!files.contains(name)) {
			made = name;
		}
	}
	STRCMP_EQUAL("DELUQTST 2.XML", made.c_str());
	loadSong("SONGS/" + made);
	host_main::run(0.2);
	CHECK_EQUAL(2, tracks());
	CHECK_EQUAL(edited.work, song_changes::now().work);
}

// A recording of the song's can't be moved out of TEMP, as another file has its name: the song is saved with it where it is,
// which is said, and the next one loaded.
TEST(LoadQuestion, ARecordingThatCannotBeMovedIsInTheSongSaved) {
	if (!card) {
		return;
	}
	auto* const synth = static_cast<SoundInstrument*>(clip(0).output);
	auto* const sample = static_cast<Sample*>(synth->sources[0].ranges.getElement(0)->getAudioFileHolder()->audioFile);
	CHECK(sample != nullptr);
	std::string const place = sample->filePath.get();
	for (char const* folder : {"SAMPLES/CLIPS", "SAMPLES/CLIPS/TEMP"}) {
		f_mkdir(folder);
	}
	char const* const kTemp = "SAMPLES/CLIPS/TEMP/REC00099.WAV";
	writeCardFile(kTemp, "the recording", 13);
	sample->tempFilePathForRecording.set(kTemp); // and its place is taken
	editANote();
	chooseTheOther();
	CHECK(load_question::answer(Choice::saveThenLoad));
	std::string const popup = popup_text::slot().read().text.data();
	std::string const saved = readCardFile("SONGS/DELUQTST 2.XML");
	f_unlink(kTemp);
	host_main::run(0.2);
	display->cancelPopup();
	CHECK(popup.find("error moving temp files") != std::string::npos);
	CHECK(saved.find(kTemp) != std::string::npos);
	CHECK(saved.find(place) == std::string::npos);
	CHECK_EQUAL(1, tracks()); // the other song
}

// The card has failed a take that is still made: the song is saved without the rest of it. It is said, and the song isn't thrown
// away for the next one.
TEST(LoadQuestion, ATakeTheCardFailedKeepsTheSong) {
	if (!card) {
		return;
	}
	SampleRecorder* const recorder = AudioEngine::getNewRecorder(2, AudioRecordingFolder::CLIPS, AudioInputChannel::MIX, false,
	                                                             false, 0, false, nullptr, {.neverUseThreshold = true});
	CHECK(recorder != nullptr);
	recorder->hadCardError = true;
	editANote();
	chooseTheOther();
	CHECK(load_question::answer(Choice::saveThenLoad));
	load_question::State const after = load_question::state();
	std::string const popup = popup_text::slot().read().text.data();
	AudioEngine::discardRecorder(recorder);
	CHECK(after.open());
	host_main::run(0.2);
	display->cancelPopup();
	CHECK_EQUAL(2, tracks()); // the song that was
	CHECK(after.failed == load_question::Failed::recording);
	CHECK(after.first == Choice::cancel);
	STRCMP_EQUAL("DELUQTST 3", after.saveAs.data()); // DELUQTST 2 is written
	CHECK(popup.find("error moving temp files") != std::string::npos);
	CHECK(load_question::changed().work);
}

// With DELUQTST 2 on the card already, the save goes to DELUQTST 3: never over a file.
TEST(LoadQuestion, TheNameIsTheNextOneFree) {
	if (!card) {
		return;
	}
	std::string const taken = "as it was";
	writeCardFile("SONGS/DELUQTST 2.XML", taken.data(), taken.size());
	editANote();
	chooseTheOther();
	STRCMP_EQUAL("DELUQTST 3", load_question::state().saveAs.data());
	CHECK(load_question::answer(Choice::saveThenLoad));
	host_main::run(0.2);
	CHECK_EQUAL(1, tracks());
	CHECK(taken == readCardFile("SONGS/DELUQTST 2.XML"));
	CHECK(songFiles().contains("DELUQTST 3.XML"));
}

// A song saved as JSON has the name too (engine patch 0133: a song file is .XML or .Json): with DELUQTST 2.Json on the
// card the save goes to DELUQTST 3, not to a DELUQTST 2.XML beside it, two songs of one name in the browser.
TEST(LoadQuestion, ANameASongInJsonHasIsNotFree) {
	if (!card) {
		return;
	}
	std::string const taken = "as it was";
	writeCardFile("SONGS/DELUQTST 2.Json", taken.data(), taken.size());
	editANote();
	chooseTheOther();
	STRCMP_EQUAL("DELUQTST 3", load_question::state().saveAs.data());
	CHECK(load_question::answer(Choice::saveThenLoad));
	host_main::run(0.2);
	CHECK_EQUAL(1, tracks());
	CHECK(taken == readCardFile("SONGS/DELUQTST 2.Json"));
	CHECK(songFiles().contains("DELUQTST 3.XML"));
	CHECK_FALSE(songFiles().contains("DELUQTST 2.XML"));
}

// A save that can't be made (overdubs pending): nothing is loaded, the question stays and says why, and CANCEL is first.
TEST(LoadQuestion, ASaveThatFailsLoadsNothingAndPutsCancelFirst) {
	if (!card) {
		return;
	}
	editANote();
	clip(1).isPendingOverdub = true;
	auto const files = songFiles();
	chooseTheOther();
	CHECK(load_question::answer(Choice::saveThenLoad));
	load_question::State const failed = load_question::state();
	clip(1).isPendingOverdub = false;
	CHECK(failed.open());
	CHECK(failed.failed == load_question::Failed::overdubsPending);
	CHECK(failed.first == Choice::cancel);
	STRCMP_EQUAL("DELUQLQB", failed.toLoad.data());
	CHECK_EQUAL(2, tracks());
	CHECK(files == songFiles());
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
	// and from there LOAD ANYWAY still loads the song that was chosen
	CHECK(load_question::answer(Choice::loadAnyway));
	host_main::run(0.2);
	CHECK_EQUAL(1, tracks());
}

// A save by the Deluge's own SAVE makes the song as its file again: nothing to ask about.
TEST(LoadQuestion, ASavedSongIsNotAskedAbout) {
	if (!card) {
		return;
	}
	editANote();
	CHECK(load_question::changed().work);
	CHECK(openUI(&saveSongUI));
	CHECK(saveSongUI.performSave(true));
	host_main::run(0.1);
	CHECK_FALSE(load_question::changed().work);
	chooseTheOther();
	CHECK_FALSE(load_question::state().open());
	host_main::run(0.2);
	CHECK_EQUAL(1, tracks());
}

// The MIDI command for the next song (LoadSongUI::queueLoadNextSongIfAvailable()) never asks.
TEST(LoadQuestion, TheNextSongCommandNeverAsks) {
	if (!card) {
		return;
	}
	editANote();
	CHECK(load_question::changed().work);
	playbackHandler.setupPlaybackUsingInternalClock(); // the command is for a song that plays
	host_main::run(0.1);
	static bool loaded;
	loaded = false;
	addOnceTask(
	    [] {
		    loadSongUI.queueLoadNextSongIfAvailable(1);
		    loaded = true;
	    },
	    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	for (int i = 0; i < 1000 && !loaded; i++) {
		host_main::run(0.01);
		CHECK_FALSE(load_question::said().open());
	}
	host_main::run(0.1);
	CHECK(loaded);
	CHECK_FALSE(load_question::state().open());
	CHECK_EQUAL(1, tracks()); // the next song, and nobody was asked
	CHECK_FALSE(load_question::changed().work);
}

// A song loaded while one plays waits in the song browser for the loop's end, and the firmware's loop goes on meanwhile:
// the question's look at each turn must leave the songs alone then, the old one half gone and the new one not yet up
// (found by the stress test: a crash in Song::writeToFile() from the look).
TEST(LoadQuestion, TheLookTakesNoSumsWhileASongLoads) {
	if (!card) {
		return;
	}
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.2);
	// A clip off: were the sums taken for the browser's NOT SAVED line while the load runs, it would say MUTES
	session.toggleClipStatus(&clip(1), nullptr, true, 0);
	host_main::run(0.1);
	static bool loaded;
	static bool told;
	loaded = told = false;
	addOnceTask(
	    [] {
		    loadSong(kOther);
		    loaded = true;
	    },
	    100, 0, "load", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	TaskID const watcher = addRepeatingTask([] { told = told || load_question::said().mutes; }, 50, 0.001, 0.001, 0.01,
	                                        "watch", RESOURCE_NONE);
	for (int i = 0; i < 1000 && !loaded; i++) {
		host_main::run(0.01);
	}
	removeTask(watcher);
	CHECK_FALSE(told);
	host_main::run(0.1);
	CHECK(loaded);
	CHECK_EQUAL(1, tracks());
	CHECK_FALSE(load_question::changed().work);
}

// What it costs while a song plays: the sums of a big song (24 tracks, 4600 notes) are taken at the press, and the audio
// routine must go on meanwhile. It is called between every 32 values (song_changes.cpp), so the longest time without
// it doesn't grow with the song: here it must stay under a third of the 2.9 ms the output ring holds, by the thread's own
// CPU time. A busy test machine stretches that too, now and then (an emulator does its own work in it). But a gap that the
// sums make is there each time they are taken, so the best of ten is what counts.
TEST(LoadQuestion, TheSumsOfABigSongPlayingLeaveNoGapInTheAudio) {
	if (!card) {
		return;
	}
	SongFile big(120);
	for (int track = 0; track < 24; track++) {
		std::string rows;
		for (int row = 0; row < 12; row++) {
			std::vector<std::pair<int, int>> notes;
			for (int step = 0; step < 16; step++) {
				notes.emplace_back(step * 24 + (row % 3) * 6, 6);
			}
			rows += SongFile::row(36 + track + row * 2, notes);
		}
		big.synth("type=\"sine\"", "", rows);
	}
	loadSong(big);
	host_main::run(0.1);
	playbackHandler.playButtonPressed(0);
	host_main::run(0.5);
	size_t values = 0;
	song_changes::now([&](song_changes::Kind, std::string const&, std::string const&) { values++; });
	host_main::run(0.2);
	double worstGap = 0, worstCpu = 0, longest = 0;
	double bestCpu = 1; ///< Of the ten, the least of their longest gaps' CPU time
	uint64_t calls = 0;
	for (int i = 0; i < 10; i++) {
		host_main::resetAudioRoutineTiming();
		auto const start = std::chrono::steady_clock::now();
		song_changes::now();
		longest = std::max(longest, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
		host_main::AudioRoutineTiming const timing = host_main::audioRoutineTiming();
		worstGap = std::max(worstGap, timing.longestGapSeconds);
		worstCpu = std::max(worstCpu, timing.longestGapCpuSeconds);
		bestCpu = std::min(bestCpu, timing.longestGapCpuSeconds);
		calls = std::max(calls, timing.calls);
		host_main::run(0.05);
	}
	playbackHandler.endPlayback();
	printf("\nload question: a big song's sums, playing: %zu values, %.2f ms at most; the audio routine up to %llu times "
	       "in it, the longest gap %.3f ms (%.3f ms of CPU time, %.3f ms in the best of ten)\n",
	       values, longest * 1000, static_cast<unsigned long long>(calls), worstGap * 1000, worstCpu * 1000, bestCpu * 1000);
	CHECK(values > 1000);
	CHECK(bestCpu < 0.001);
}

// Before a new song (Shift + Browse): with work changed the question, in the place of the Deluge's own Clear song?, and
// CANCEL goes back to the view with nothing changed. With nothing to lose the Deluge's own stays.
TEST(LoadQuestion, ANewSongOverChangedWorkIsAskedAboutToo) {
	if (!card) {
		return;
	}
	using load_question::Phase;
	askForANewSong();
	POINTERS_EQUAL(&deluge::gui::context_menu::clearSong, getCurrentUI());
	CHECK(load_question::said().phase == Phase::none);
	deluge::gui::context_menu::clearSong.close();
	host_main::run(0.05);
	editANote();
	auto const files = songFiles();
	askForANewSong();
	auto const asked = load_question::said();
	CHECK(asked.open());
	CHECK(asked.newSong);
	STRCMP_EQUAL("DELUQTST", asked.song.data());
	STRCMP_EQUAL("DELUQTST 2", asked.saveAs.data());
	CHECK(load_question::answer(Choice::cancel));
	host_main::run(0.05);
	CHECK(load_question::said().phase == Phase::none);
	POINTERS_EQUAL(&sessionView, getCurrentUI());
	CHECK_EQUAL(2, tracks());
	CHECK(load_question::changed().work);
	CHECK(files == songFiles());
}

// NEW ANYWAY, stopped and playing: a new song, no file written, and it is as its own start.
TEST(LoadQuestion, NewAnywayMakesANewSongAndWritesNothing) {
	if (!card) {
		return;
	}
	auto const files = songFiles();
	for (bool const playing : {false, true}) {
		if (playing) {
			loadOursWithAnotherOnTheCard();
			playbackHandler.setupPlaybackUsingInternalClock();
		}
		editANote();
		askForANewSong();
		CHECK(load_question::said().open());
		CHECK(load_question::answer(Choice::loadAnyway));
		host_main::run(0.3);
		CHECK(load_question::said().phase == load_question::Phase::none);
		CHECK_TRUE(currentSong->name.isEmpty());
		CHECK_EQUAL(1, tracks());
		CHECK_FALSE(load_question::changed().work);
		CHECK(files == songFiles());
	}
}

// SAVE, THEN NEW: one new file that holds the edit, the old one as it was, then the new song. A save that fails makes no
// new song: the question stays, with CANCEL first.
TEST(LoadQuestion, SaveThenNewSavesUnderANewNameFirst) {
	if (!card) {
		return;
	}
	editANote();
	auto files = songFiles();
	std::string const ours = readCardFile(kOurs);
	askForANewSong();
	CHECK(load_question::said().open());
	CHECK(load_question::answer(Choice::saveThenLoad));
	host_main::run(0.3);
	files.insert("DELUQTST 2.XML");
	CHECK(files == songFiles());
	CHECK(ours == readCardFile(kOurs));
	CHECK(readCardFile("SONGS/DELUQTST 2.XML") != ours);
	CHECK_TRUE(currentSong->name.isEmpty());
	CHECK(load_question::said().phase == load_question::Phase::none);
}

TEST(LoadQuestion, ASaveThatFailsMakesNoNewSong) {
	if (!card) {
		return;
	}
	editANote();
	askForANewSong();
	std::string const taken = "taken meanwhile";
	writeCardFile("SONGS/DELUQTST 2.XML", taken.data(), taken.size());
	CHECK(load_question::answer(Choice::saveThenLoad));
	host_main::run(0.3);
	auto const failed = load_question::said();
	CHECK(failed.open());
	CHECK(failed.newSong);
	CHECK(failed.failed == load_question::Failed::card);
	CHECK(failed.first == Choice::cancel);
	CHECK_EQUAL(2, tracks());
	CHECK(taken == readCardFile("SONGS/DELUQTST 2.XML"));
	CHECK(load_question::answer(Choice::cancel));
	host_main::run(0.1);
	POINTERS_EQUAL(&sessionView, getCurrentUI());
}

namespace {
/// The MIDI command for the next song, as its task gives it. Before it returns, if it loads a song: once that one is armed,
/// the question is answered, by the task that does the Push's commands also while a load waits.
void midiNextSong(std::optional<Choice> answerInTheWait = std::nullopt) {
	static bool returned;
	static std::optional<Choice> toAnswer;
	returned = false;
	toAnswer = answerInTheWait;
	TaskID const answers = addRepeatingTask(
	    [] {
		    if (toAnswer && currentUIMode == UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED) {
			    load_question::answer(*std::exchange(toAnswer, std::nullopt));
		    }
	    },
	    21, 0.002, 0.004, 0.01, "answers", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	addOnceTask(
	    [] {
		    loadSongUI.queueLoadNextSongIfAvailable(1);
		    returned = true;
	    },
	    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	for (int i = 0; i < 1000 && !returned; i++) {
		host_main::run(0.01);
	}
	removeTask(answers);
	CHECK(returned);
}
} // namespace

// The MIDI command for the next song comes while the question before a new song is open: it does nothing, and the answer is
// still the player's. (It loaded, with the question left on the display, and an answer crashed.)
TEST(LoadQuestion, TheNextSongCommandWaitsForTheNewSongQuestionsAnswer) {
	if (!card) {
		return;
	}
	for (Choice const choice : {Choice::cancel, Choice::saveThenLoad, Choice::loadAnyway}) {
		loadOursWithAnotherOnTheCard();
		playbackHandler.setupPlaybackUsingInternalClock();
		host_main::run(0.1);
		editANote();
		askForANewSong();
		auto const asked = load_question::said();
		CHECK(asked.open());
		auto files = songFiles();
		midiNextSong(choice);
		CHECK_EQUAL(2, tracks()); // still our song
		CHECK(load_question::state() == asked);
		CHECK(load_question::answer(choice));
		host_main::run(0.3);
		CHECK(load_question::said().phase == load_question::Phase::none);
		if (choice == Choice::saveThenLoad) {
			files.insert("DELUQTST 2.XML");
		}
		CHECK(files == songFiles());
		if (choice == Choice::cancel) {
			POINTERS_EQUAL(&sessionView, getCurrentUI());
			CHECK_EQUAL(2, tracks());
			CHECK(load_question::changed().work); // still there to be saved
			midiNextSong(); // and with the question gone the command is as it was
			CHECK_EQUAL(1, tracks());
			STRCMP_EQUAL("DELUQTSU", currentSong->name.get());
		}
		else {
			CHECK_TRUE(currentSong->name.isEmpty());
		}
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
	}
}

// And right after NEW ANYWAY, before the new song is made: that is the song that comes.
TEST(LoadQuestion, TheNextSongCommandDoesNotCutInOnANewSong) {
	if (!card) {
		return;
	}
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.1);
	editANote();
	askForANewSong();
	CHECK(load_question::said().open());
	CHECK(load_question::answer(Choice::loadAnyway));
	loadSongUI.queueLoadNextSongIfAvailable(1);
	CHECK_EQUAL(2, tracks()); // it has loaded nothing
	host_main::run(0.3);
	CHECK_TRUE(currentSong->name.isEmpty());
	CHECK(load_question::said().phase == load_question::Phase::none);
	CHECK_EQUAL(1, tracks());
}
