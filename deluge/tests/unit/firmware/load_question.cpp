#include "load_question.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/ui.h"
#include "hid/button.h"
#include "model/song/song.h"
#include "song_file_hooks.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <cstring>
#include <optional>
#include <string>

extern ::Song* currentSong;

namespace load_question {
namespace {

std::optional<song_changes::Song> asItsFile; ///< None before the first song is up: then nothing is asked
State question;
bool answered = false;  ///< The chosen song is being loaded by an answer: the browser doesn't ask again
bool savedNow = false;  ///< hosted::song_file::saved() came, during the save an answer asked for

template <size_t kBytes>
void put(char (&out)[kBytes], char const* text) {
	std::memset(out, 0, kBytes);
	std::strncpy(out, text != nullptr ? text : "", kBytes - 1);
}

void saved() {
	savedNow = true;
	songIsAsItsFile();
}

/// A song was chosen in the browser. True: the question is open, and nothing is loaded now.
bool asks() {
	if (answered || currentSong == nullptr || !asItsFile || question.open) {
		return question.open && !answered;
	}
	if (song_changes::now().work == asItsFile->work) {
		return false;
	}
	question = {};
	question.open = true;
	question.neverSaved = currentSong->name.isEmpty();
	put(question.song, currentSong->name.get());
	put(question.toLoad, QwertyUI::enteredText.get());
	return true;
}

/// The chosen song, loaded as the browser loads it on a press, without the question.
void load() {
	answered = true;
	question = {};
	// As a press of the select encoder and its release: let go, the load is armed or done at once
	loadSongUI.buttonAction(deluge::hid::button::SELECT_ENC, true, false);
	answered = false;
	if (getCurrentUI() == &loadSongUI) {
		loadSongUI.buttonAction(deluge::hid::button::SELECT_ENC, false, false);
	}
}

/// The song's path with the song browser's own name and folder put back after: the browser opens on the song the
/// current one is named as.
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

/// Saves under the name the save UI fills in for a new file, which is a free one; checked again here. Whether the file
/// was written.
Failed saveAsNew() {
	if (currentSong->hasAnyPendingNextOverdubs()) {
		return Failed::overdubsPending;
	}
	if (!openUI(&saveSongUI)) {
		return Failed::card;
	}
	String path;
	bool ok = saveSongUI.getCurrentFilePath(&path) == Error::NONE && !StorageManager::fileExists(path.get());
	savedNow = false;
	ok = ok && saveSongUI.performSave(false) && savedNow;
	if (getCurrentUI() == &saveSongUI) {
		saveSongUI.close();
	}
	return ok ? Failed::no : Failed::card;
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
	question = {};
}

void songIsAsItsFile() {
	asItsFile = song_changes::now();
}

Changed changed() {
	if (!asItsFile || currentSong == nullptr) {
		return {};
	}
	song_changes::Song const now = song_changes::now();
	return {.work = now.work != asItsFile->work, .performance = now.performance != asItsFile->performance};
}

State state() {
	if (question.open && getCurrentUI() != &loadSongUI) {
		question = {};
	}
	return question;
}

bool answer(Choice choice) {
	if (!state().open || currentSong == nullptr) {
		return false;
	}
	switch (choice) {
	case Choice::cancel:
		question = {};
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
		question.failed = Failed::card;
		question.first = Choice::cancel;
		return true;
	}
	State const asked = question;
	loadSongUI.close();
	Failed const failed = saveAsNew();
	NamedAs const own;
	currentSong->setSongFullPath(chosen.get());
	bool const browsing = openUI(&loadSongUI);
	own.back();
	if (!browsing) {
		question = {};
		return true;
	}
	if (failed != Failed::no) {
		question = asked;
		question.failed = failed;
		question.first = Choice::cancel;
		return true;
	}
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
