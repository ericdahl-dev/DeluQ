// The question before a song is loaded over work that isn't saved (../firmware/load_question.h; docs/ux/push-everyday.md,
// section 5): on a song in the running engine, chosen in the song browser as a press of the select encoder chooses it.
#include "sampled_song.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/ui.h"
#include "hid/button.h"
#include "load_question.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "playback/mode/session.h"
#include "song_changes.h"
#include <set>
#include <string>

using namespace sampled_song;
using load_question::Choice;

namespace {
char const* const kOurs = "SONGS/DELUQTST.XML";
char const* const kOther = "SONGS/DELUQLQB.XML";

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
		if (name.starts_with("DELUQTST") || name.starts_with("DELUQLQB")) {
			f_unlink(("SONGS/" + name).c_str());
		}
	}
	writeCardFile(kOther, other.data(), other.size());
	loadSong(SongFile(120)
	             .synth(osc, zone, SongFile::row(60, {{0, 96}, {192, 96}}))
	             .synth(osc, zone, SongFile::row(64, {{96, 96}})));
	host_main::run(0.1);
}

/// The song browser open on the other song, and the select encoder pressed on it.
void chooseTheOther() {
	String name, dir;
	name.set(&currentSong->name);
	dir.set(&currentSong->dirPath);
	currentSong->setSongFullPath(kOther);
	CHECK(openUI(&loadSongUI));
	currentSong->name.set(&name);
	currentSong->dirPath.set(&dir);
	loadSongUI.buttonAction(deluge::hid::button::SELECT_ENC, true, false);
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
			load_question::install();
			loadOursWithAnotherOnTheCard();
		}
	}
	void teardown() override {
		if (card) {
			if (getCurrentUI() == &loadSongUI) {
				loadSongUI.close();
			}
			load_question::uninstall();
		}
	}
};

// Nothing done to the song: the other loads at the press, as it always did.
TEST(LoadQuestion, ASongWithNothingChangedLoadsAtOnce) {
	if (!card) {
		return;
	}
	CHECK_FALSE(load_question::changed().work);
	chooseTheOther();
	CHECK_FALSE(load_question::state().open);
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
	chooseTheOther();
	CHECK_FALSE(load_question::state().open);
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
	CHECK(asked.open);
	CHECK(asked.first == Choice::saveThenLoad);
	CHECK(asked.failed == load_question::Failed::no);
	CHECK_FALSE(asked.neverSaved);
	STRCMP_EQUAL("DELUQTST", asked.song);
	STRCMP_EQUAL("DELUQLQB", asked.toLoad);
	CHECK_EQUAL(2, tracks());
	// a second press by habit, of the firmware's own button, is still the question
	loadSongUI.buttonAction(deluge::hid::button::SELECT_ENC, true, false);
	CHECK(load_question::state().open);
	CHECK_EQUAL(2, tracks());
	CHECK(load_question::answer(Choice::cancel));
	CHECK_FALSE(load_question::state().open);
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
	CHECK_EQUAL(2, tracks());
	CHECK(edited == song_changes::now());
	CHECK_FALSE(load_question::answer(Choice::loadAnyway)); // no question, no answer
	CHECK_EQUAL(2, tracks());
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
	CHECK(load_question::state().open);
	CHECK(command_path::act(command_path::AnswerLoad{.choice = uint8_t(Choice::loadAnyway)}));
	host_main::run(0.2);
	CHECK_FALSE(load_question::state().open);
	CHECK_EQUAL(1, tracks());
	CHECK(files == songFiles());
	CHECK(ours == readCardFile(kOurs));
	CHECK_FALSE(load_question::changed().work); // the new song is as its file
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
	CHECK_FALSE(load_question::state().open);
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
	CHECK(made.starts_with("DELUQTST"));
	loadSong("SONGS/" + made);
	host_main::run(0.2);
	CHECK_EQUAL(2, tracks());
	CHECK_EQUAL(edited.work, song_changes::now().work);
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
	CHECK(failed.open);
	CHECK(failed.failed == load_question::Failed::overdubsPending);
	CHECK(failed.first == Choice::cancel);
	STRCMP_EQUAL("DELUQLQB", failed.toLoad);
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
	CHECK_FALSE(load_question::state().open);
	host_main::run(0.2);
	CHECK_EQUAL(1, tracks());
}

// The MIDI command for the next song (LoadSongUI::queueLoadNextSongIfAvailable()) never asks.
TEST(LoadQuestion, TheNextSongCommandNeverAsks) {
	if (!card) {
		return;
	}
	editANote();
	loadSongUI.queueLoadNextSongIfAvailable(1);
	host_main::run(0.5);
	CHECK_FALSE(load_question::state().open);
	CHECK(tracks() != 2 || !load_question::changed().work); // another song, or ours again from its file
}
