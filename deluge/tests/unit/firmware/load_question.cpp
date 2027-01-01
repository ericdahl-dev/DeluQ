#include "load_question.h"
#include "OSLikeStuff/scheduler_api.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "gui/context_menu/clear_song.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/ui.h"
#include "hid/display/display.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "song_file_hooks.h"
#include "storage/file_item.h"
#include "storage/flash_storage.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <utility>
#include <string>

extern ::Song* currentSong;

namespace load_question {
namespace {

using deluge::gui::context_menu::clearSong;

std::optional<song_changes::Song> asItsFile; ///< None before the first song is up: then nothing is asked
State question;
String chosenDir, chosenFile; ///< The directory and on-card filename the question was asked for
bool savedNow = false; ///< hosted::song_file::saved() came, during the save an answer asked for
bool browsing = false; ///< The song browser was the UI on top at the last look
bool clearSeen = false; ///< The Deluge's Clear song? is up, and has been looked at
bool lineTold = false; ///< The browser's NOT SAVED line has been worked out since it opened
/// A song has come up and its sums aren't taken yet: they are once the load has settled, at the next look with the
/// song browser gone, or before anything is compared with them
bool unsettled = false;

/// An answer's load is asked of the scheduler and hasn't begun; or its new song, until that is up.
bool loadAsked = false;

void settle() {
	if (std::exchange(unsettled, false)) {
		asItsFile = song_changes::now();
	}
}

void show(State const& state) {
	question = state;
	say(question);
}

void saved() {
	savedNow = true;
	unsettled = false;
	asItsFile = song_changes::now();
}

/// The song's name with the next number after it that no song file in its folder has, in XML or in JSON: NIGHT BUS,
/// NIGHT BUS 2, NIGHT BUS 3.
/// Empty for a song with no name, and when none is free.
std::string nextFreeName() {
	std::string base = currentSong->name.get();
	if (base.empty()) {
		return {};
	}
	int from = 2;
	if (size_t const space = base.rfind(' '); space != std::string::npos && space + 1 < base.size()
	                                           && base.find_first_not_of("0123456789", space + 1) == std::string::npos
	                                           && base.size() - space < 6) {
		from = std::atoi(base.c_str() + space + 1) + 1;
		base.resize(space);
	}
	std::string const dir = currentSong->dirPath.get();
	for (int n = from; n < from + 500; n++) {
		std::string const name = base + " " + std::to_string(n);
		// A song's file is .XML or .Json (engine patch 0133, hasSongExtension()); the card's names have no case
		bool taken = false;
		for (char const* const extension : {".XML", ".JSON"}) {
			auto const exists = StorageManager::fileExists((dir + "/" + name + extension).c_str());
			if (!exists) {
				return {};
			}
			taken = taken || *exists;
		}
		if (!taken) {
			return name;
		}
	}
	return {};
}

/// What is told of a load as it begins: the names, and that a song plays on.
State loadingNow() {
	State now;
	now.phase = Phase::loading;
	now.playing = playbackHandler.isEitherClockActive();
	now.neverSaved = currentSong->name.isEmpty();
	State::put(now.song, currentSong->name.get());
	State::put(now.toLoad, QwertyUI::enteredText.get());
	return now;
}

/// The question, over the state so far.
void ask(State asked) {
	asked.phase = Phase::asking;
	asked.failed = Failed::no;
	asked.first = Choice::saveThenLoad;
	asked.neverSaved = currentSong->name.isEmpty();
	asked.playing = playbackHandler.isEitherClockActive();
	State::put(asked.song, currentSong->name.get());
	State::put(asked.saveAs, nextFreeName().c_str());
	show(asked);
}

bool stillChosen() {
	FileItem* const item = loadSongUI.getCurrentFileItem();
	return item && !item->isFolder && chosenDir.equalsCaseIrrespective(&loadSongUI.currentDir)
	       && chosenFile.equalsCaseIrrespective(&item->filename);
}

/// A song was chosen in the browser. True: the question is open, and nothing is loaded now.
bool asks() {
	if (loadAsked || (question.open() && state().open())) {
		return true; // another press of the firmware's own button isn't an answer or another load
	}
	settle();
	FileItem const* const item = loadSongUI.getCurrentFileItem();
	if (currentSong == nullptr || !asItsFile || !item) {
		return false;
	}
	if (song_changes::now().work == asItsFile->work) {
		show(loadingNow()); // the load begins as this returns
		return false;
	}
	chosenDir.set(&loadSongUI.currentDir);
	chosenFile.set(&item->filename);
	State asked = question; // with the browser's NOT SAVED line as it is
	State::put(asked.toLoad, QwertyUI::enteredText.get());
	ask(asked);
	return true;
}

/// The song browser with no question over it: its NOT SAVED line stays.
State browserOnly(State const& state) {
	State back;
	back.mutes = state.mutes;
	back.volume = state.volume;
	back.tempo = state.tempo;
	return back;
}

/// The chosen song, loaded as LoadSongUI::enterKeyPress() goes on for a file. With LOAD not held, a song that plays is
/// armed for the swap at once; and the browser's scrolling in, after a save, is no reason to wait (as
/// deluq::loadMounted()).
void loadNow() {
	loadAsked = false;
	if (getCurrentUI() != &loadSongUI || question.phase != Phase::loading) {
		state(); // the browser was left meanwhile
		return;
	}
	if (!stillChosen()) {
		show(browserOnly(question)); // the browser moved before the deferred load began
		return;
	}
	loadSongUI.performLoad();
	if (getCurrentUI() == &loadSongUI) {
		state(); // It failed, with a song playing on
		return;
	}
	if (FlashStorage::defaultStartupSongMode == StartupSongMode::LASTOPENED) {
		runtimeFeatureSettings.writeSettingsToFile();
	}
	state();
}

/// The chosen song, loaded without the question: in a task of its own, not in the command that answered. With a song
/// playing the load waits for its loop's end, for bars, and the Push's other commands must go on meanwhile.
void load() {
	State loading = question;
	loading.phase = Phase::loading;
	loading.playing = playbackHandler.isEitherClockActive();
	show(loading);
	loadAsked = true;
	addOnceTask(&loadNow, 100, 0, "load asked", RESOURCE_SD | RESOURCE_SD_ROUTINE);
}

/// The new song, as the Deluge's own question makes it once it is answered.
void newNow() {
	if (getCurrentUI() == &clearSong && question.newSong && question.phase == Phase::loading) {
		clearSong.acceptCurrentOption();
	}
	loadAsked = false;
	state();
}

/// The new song without the question, in a task of its own as load().
void makeNew() {
	State making = question;
	making.phase = Phase::loading;
	show(making);
	loadAsked = true;
	addOnceTask(&newNow, 100, 0, "new song asked", RESOURCE_SD | RESOURCE_SD_ROUTINE);
}

/// The song's own name and folder, to put back: the browser opens on the song the current one is named as.
struct NamedAs {
	String name, dir;
	NamedAs() {
		name.set(&currentSong->name);
		dir.set(&currentSong->dirPath);
	}
	void back() const {
		if (currentSong != nullptr) {
			currentSong->name.set(&name);
			currentSong->dirPath.set(&dir);
		}
	}
};

/// Saves under the question's name, or for a song never saved the one the save UI fills in; neither over a file.
Failed saveAsNew(State const& asked) {
	if (currentSong->hasAnyPendingNextOverdubs()) {
		return Failed::overdubsPending;
	}
	if (!asked.neverSaved && asked.saveAs[0] == 0) {
		return Failed::card;
	}
	if (!openUI(&saveSongUI)) {
		return Failed::card;
	}
	if (asked.saveAs[0] != 0) {
		QwertyUI::enteredText.set(asked.saveAs.data());
	}
	String path;
	bool ok = !QwertyUI::enteredText.isEmpty() && saveSongUI.getCurrentFilePath(&path) == Error::NONE
	          && StorageManager::fileExists(path.get()) == false;
	savedNow = false;
	bool const written = ok && saveSongUI.performSave(false);
	ok = written && savedNow;
	// Not called saved though its file is there: the firmware has said that the song lacks a recording (patches 0070 and 0120)
	bool const withoutRecording = written && !ok && StorageManager::fileExists(path.get()) == true;
	if (getCurrentUI() == &saveSongUI) {
		saveSongUI.close();
	}
	return ok ? Failed::no : withoutRecording ? Failed::recording : Failed::card;
}

} // namespace

void install() {
	hosted::song_file::asksBeforeLoad = &asks;
	hosted::song_file::saved = &saved;
}

void uninstall() {
	hosted::song_file::asksBeforeLoad = nullptr;
	hosted::song_file::saved = nullptr;
	asItsFile.reset();
	chosenDir.clear();
	chosenFile.clear();
	unsettled = false;
	browsing = lineTold = loadAsked = clearSeen = false;
	show({});
}

void songIsUp() {
	unsettled = true;
}

Changed changed() {
	settle();
	if (!asItsFile || currentSong == nullptr) {
		return {};
	}
	song_changes::Song const now = song_changes::now();
	return {.work = now.work != asItsFile->work, .performance = now.performance != asItsFile->performance};
}

bool holdsNextSong() {
	State const now = state();
	if (!now.newSong || now.phase == Phase::none) {
		return false;
	}
	if (now.open()) {
		display->displayPopup("Answer first");
	}
	return true;
}

State state() {
	bool const browser = getCurrentUI() == &loadSongUI;
	// Sums only with nothing under way: while a song loads the firmware's loop goes on (LoadSongUI::performLoad() waits
	// in it for the loop's end), with the old song half gone and the new one not yet up. Then the UI mode says so.
	bool const quiet = currentUIMode == UI_MODE_NONE && currentSong != nullptr;
	if (question.newSong && loadAsked) {
		return question; // until the new song is up
	}
	if (getCurrentUI() == &clearSong) {
		if (!clearSeen && quiet) {
			clearSeen = true;
			if (changed().work) {
				State asked;
				asked.newSong = true;
				ask(asked);
			}
		}
		return question; // Or the Deluge's own: there is nothing to lose
	}
	clearSeen = false;
	if (!browser) {
		if (quiet) {
			settle();
		}
		if (browsing || question.phase != Phase::none) {
			show({});
		}
		browsing = lineTold = false;
		return question;
	}
	browsing = true;
	if (question.open() && !stillChosen()) {
		show(browserOnly(question));
	}
	if (question.phase == Phase::loading || question.phase == Phase::armed) {
		if (currentUIMode == UI_MODE_NONE && !loadAsked) {
			// It failed, with a song playing on: the firmware has said why, and the display is the browser's again
			show(browserOnly(question));
			return question;
		}
		State now = question;
		bool const armed = isUIModeActive(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED);
		now.phase = armed ? Phase::armed : Phase::loading;
		now.loops = armed ? uint16_t(std::clamp<int32_t>(session.numRepeatsTilLaunch, 1, 9999)) : 0;
		show(now);
		return question;
	}
	if (!lineTold && quiet && question.phase == Phase::none && asItsFile && !unsettled) {
		// Once the browser has scrolled in: what of the performance a load would lose
		song_changes::Song const now = song_changes::now();
		State told;
		told.mutes = now.mutes != asItsFile->mutes;
		told.volume = now.volume != asItsFile->volume;
		told.tempo = now.tempo != asItsFile->tempo;
		show(told);
		lineTold = true;
	}
	return question;
}

bool answer(Choice choice) {
	if (!state().open() || currentSong == nullptr) {
		return false;
	}
	State const asked = question;
	auto const fails = [&asked](Failed why) {
		State failed = asked;
		failed.failed = why;
		if (why == Failed::recording) { // its file is written, and the next is another
			State::put(failed.saveAs, nextFreeName().c_str());
		}
		failed.first = Choice::cancel;
		show(failed);
		return true;
	};
	if (asked.newSong) {
		switch (choice) {
		case Choice::cancel:
			clearSong.close(); // back in the view
			show({});
			return true;
		case Choice::loadAnyway: // NEW ANYWAY
			makeNew();
			return true;
		case Choice::saveThenLoad: break;
		}
		State saving = asked;
		saving.phase = Phase::saving;
		show(saving);
		clearSong.close(); // The save UI opens over the view, and the Deluge's question again after
		Failed const failed = saveAsNew(asked);
		if (!clearSong.setupAndCheckAvailability() || !openUI(&clearSong)) {
			show({});
			return true;
		}
		if (failed != Failed::no) {
			return fails(failed);
		}
		makeNew();
		return true;
	}
	switch (choice) {
	case Choice::cancel:
		show(browserOnly(asked));
		return true;
	case Choice::loadAnyway:
		load();
		return true;
	case Choice::saveThenLoad: break;
	}
	// The save UI is a browser too and takes the song browser's place and its list: remember the song chosen, and open
	// the song browser on it again after
	String chosen;
	if (loadSongUI.getCurrentFilePath(&chosen) != Error::NONE) {
		return fails(Failed::card);
	}
	State saving = asked;
	saving.phase = Phase::saving;
	show(saving);
	loadSongUI.close();
	Failed const failed = saveAsNew(asked);
	NamedAs const own;
	currentSong->setSongFullPath(chosen.get());
	bool const again = openUI(&loadSongUI);
	own.back();
	browsing = lineTold = again;
	if (!again) {
		show({});
		return true;
	}
	if (failed != Failed::no) {
		return fails(failed);
	}
	show(saving);
	load();
	return true;
}

} // namespace load_question

namespace command_path {
bool act(AnswerLoad const& command) {
	using load_question::Choice;
	return command.choice <= uint8_t(Choice::cancel) && load_question::answer(Choice(command.choice));
}
} // namespace command_path

// The MIDI command for the next song, LoadSongUI::queueLoadNextSongIfAvailable(int8_t), by the compiler's name for it,
// wrapped at link time (CMakeLists.txt). The firmware ignores it with a browser open; the question before a new song is
// over the Deluge's Clear song?, which is none. Were it to change, LoadQuestion's
// TheNextSongCommandWaitsForTheNewSongQuestionsAnswer would fail.
// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
extern "C" {
void __real__ZN6deluge3gui10LoadSongUI28queueLoadNextSongIfAvailableEa(LoadSongUI* ui, int8_t offset);
void __wrap__ZN6deluge3gui10LoadSongUI28queueLoadNextSongIfAvailableEa(LoadSongUI* ui, int8_t offset);
void __wrap__ZN6deluge3gui10LoadSongUI28queueLoadNextSongIfAvailableEa(LoadSongUI* ui, int8_t offset) {
	if (!load_question::holdsNextSong()) {
		__real__ZN6deluge3gui10LoadSongUI28queueLoadNextSongIfAvailableEa(ui, offset);
	}
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
