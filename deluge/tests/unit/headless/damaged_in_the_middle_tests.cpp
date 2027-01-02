// A song file that is damaged in the middle, its start and end as they were: a card has lost a sector, or a copy went wrong.
// The firmware reads it without a word, and what it can't make out it skips, with every track after it perhaps; a save then
// makes the loss final. So its whole text is looked through before anything of the song that is there is given up
// (deluge/hosted/damaged_text.h, engine patch 0092). One with a zero byte in it is refused, as is one that the card can't
// read; one that only looks damaged loads, and the player is told. Presets too. What the look makes of the text alone is in
// ../share_sync/damaged_text_tests.cpp.
//
// The sweep damages songs at many places in several ways, holds what comes up against the whole song, by what a save of each
// would write, and prints a table. By itself it takes a few places of each song; DAMAGE_SWEEP=1 takes every sector, and
// DAMAGE_SONG=SONGS/X.XML a song of the card image's more, in JSON perhaps.
#include "card_by_hand.h"
#include "sampled_song.h"
#include "OSLikeStuff/scheduler_api.h"
#include "damaged_text.h"
#include "deluq_instance.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/display/display.h"
#include "host_audio.h"
#include "host_card.h"
#include "host_main.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/instrument.h"
#include "model/instrument/midi_instrument.h"
#include "model/model_stack.h"
#include "processing/sound/sound_drum.h"
#include "popup_text.h"
#include "simulated_time.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <regex>
#include <thread>
#include <utility>

using namespace sampled_song;

namespace {
constexpr char const* kBase = "SONGS/ZZHURTA.XML";
constexpr char const* kNext = "SONGS/ZZHURTB.XML";
constexpr char const* kJson = "SONGS/ZZHURTC.Json";
constexpr char const* kSynth = "SYNTHS/ZZHURT.XML";
constexpr char const* kSaved = "SONGS/ZZHURTS.XML";
constexpr size_t kSector = 512;
constexpr char const* kWarning = "FILE MAY BE DAMAGED";

void put(char const* path, std::string const& text) {
	writeCardFile(path, text.data(), text.size());
}
std::string popup() {
	popup_text::State const state = popup_text::slot().read();
	return state.kind == popup_text::Kind::popup ? std::string(state.text.data()) : std::string();
}
/// What a save of the song would write now, but for what the firmware draws at random or keeps from the song before: the
/// arpeggiators' patterns and the reverb's sidechain.
std::string asSaved(bool withChance = false) {
	f_unlink(kSaved);
	CHECK(StorageManager::createXMLFile(kSaved, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(kSaved, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n")
	      == Error::NONE);
	std::string text = readCardFile(kSaved);
	f_unlink(kSaved);
	if (!withChance) {
		text = std::regex_replace(text, std::regex(" ?notePattern=\"[0-9A-Fa-f]*\""), "");
		text = std::regex_replace(text, std::regex("preview=\"[0-9A-Fa-f]*\""), "");
		size_t const reverb = text.find("<reverb");
		size_t const end = text.find("</reverb>");
		if (reverb != std::string::npos && end != std::string::npos) {
			text.erase(reverb, end - reverb);
		}
	}
	return text;
}
/// The card's sector that this byte of the file is in.
uint64_t sectorOf(char const* path, size_t at) {
	FIL file;
	CHECK(f_open(&file, path, FA_READ) == FR_OK);
	char byte = 0;
	UINT got = 0;
	CHECK(f_lseek(&file, at) == FR_OK && f_read(&file, &byte, 1, &got) == FR_OK);
	uint64_t const sector = file.sect;
	f_close(&file);
	return sector;
}
/// From now on the card can't read this byte's sector, after so many reads that it can.
void cannotRead(char const* path, size_t at, int after = 0) {
	host_card::setBadSectors(nullptr);
	host_card::setBadSectors([bad = sectorOf(path, at), after](uint64_t sector) mutable { return sector == bad && after-- <= 0; });
}
std::string withZerosAt(std::string text, size_t at) {
	return text.replace(at, kSector, std::string(kSector, '\0'));
}
/// Three synths and an audio clip, with rows of many notes, as this firmware saves them.
std::string savedByThisFirmware() {
	std::vector<std::pair<int, int>> many;
	for (int i = 0; i < 64; i++) {
		many.emplace_back(i * 6, 5);
	}
	loadSong(SongFile(120)
	             .synth("type=\"sine\"", "", SongFile::row(60, many) + SongFile::row(64, {{192, 48}}))
	             .synth("type=\"saw\"", "", SongFile::row(67, {{0, 48}, {96, 48}, {192, 48}}))
	             .synth("type=\"square\"", "", SongFile::row(48, many))
	             .audioClip("", 0, 0, 384));
	return asSaved(true);
}

enum class Came { refused, same, changed };
struct Damage {
	char const* what;
	std::function<std::string(std::string const& whole, size_t at)> make; ///< Null: the card can't read it
};
std::vector<Damage> damages(std::string const& another) {
	auto const with = [](std::string text, size_t at, std::string const& sector) {
		return text.replace(at, kSector, sector);
	};
	return {{"zeros", [with](std::string const& t, size_t at) { return with(t, at, std::string(kSector, '\0')); }},
	        {"x", [with](std::string const& t, size_t at) { return with(t, at, std::string(kSector, 'x')); }},
	        {"another file's", [with, another](std::string const& t, size_t at) {
		         // Any of its sectors but the first and last, another for each place
		         size_t const sector = 1 + at / kSector * 37 % (another.size() / kSector - 2);
		         return with(t, at, another.substr(sector * kSector, kSector));
	         }},
	        {"the one before", [with](std::string const& t, size_t at) { return with(t, at, t.substr(at - kSector, kSector)); }},
	        {"unreadable", nullptr}};
}
} // namespace

TEST_GROUP(DamagedInTheMiddle) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	void setup() override {
		if (card) {
			mountTheCard();
		}
	}
	void teardown() override {
		if (card) {
			host_card::setBadSectors(nullptr);
			if (playbackHandler.isEitherClockActive()) {
				playbackHandler.endPlayback();
			}
			host_audio::stop();
			closeTheBrowser();
			clearPopup();
			for (char const* path : {kBase, kNext, kJson, kSynth, "SYNTHS/!HURT.XML", "SYNTHS/!LOOKS.XML", "SYNTHS/ZZHURU.XML"}) {
				f_unlink(path);
			}
		}
	}
	static void closeTheBrowser() {
		if (getCurrentUI() == &loadSongUI) {
			loadSongUI.close();
		}
	}
	static void clearPopup() {
		display->removeWorkingAnimation();
		display->cancelPopup();
		host_main::run(0.01);
	}
	/// Puts this on the card as the next song. Its path.
	static char const* putNext(std::string const& text) {
		closeTheBrowser();
		put(kNext, text);
		return kNext;
	}
	/// What came up: tracks, clips and notes, or what the firmware said.
	static std::string whatCameUp() {
		if (std::string("ZZHURTB") != currentSong->name.get()) {
			return popup();
		}
		int notes = 0;
		for (int c = 0; c < currentSong->sessionClips.getNumElements(); c++) {
			auto& rows = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(c))->noteRows;
			for (int r = 0; r < rows.getNumElements(); r++) {
				notes += rows.getElement(r)->notes.getNumElements();
			}
		}
		auto const [tracks, clips] = tracksAndClips();
		return std::to_string(tracks) + " tracks, " + std::to_string(clips) + " clips, " + std::to_string(notes) + " notes";
	}
	/// The next song in the folder, as MIDI asks for it with a song playing, until it is up or refused.
	static void nextSong() {
		static bool over;
		CHECK(host_audio::start("null")); // so that the engine's time goes on
		playbackHandler.setupPlaybackUsingInternalClock();
		host_main::run(0.05);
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
		playbackHandler.endPlayback();
		host_audio::stop();
	}
	/// Loads it over the base song. A song that comes up has the file's name.
	static Came load(char const* path, std::string const& wholeSaved) {
		closeTheBrowser();
		loadSong(kBase);
		clearPopup();
		if (std::string(path).ends_with(".Json")) { // the browser opens on XML ones only; by MIDI it is the one after the base song
			closeTheBrowser();
			nextSong();
		}
		else {
			loadSong(path);
		}
		warned_ = popup() == kWarning;
		std::string const name(path + 6, std::string(path).find('.') - 6);
		if (name != currentSong->name.get()) {
			return Came::refused;
		}
		return asSaved() == wholeSaved ? Came::same : Came::changed;
	}
	static inline bool warned_ = false; ///< The player was told as the last song was loaded
	std::string tooFew_;                ///< Where too few were told
	static std::pair<int, int> tracksAndClips() {
		return {currentSong->getNumOutputs(), currentSong->sessionClips.getNumElements()};
	}
	/// Damages one sector in so many, and prints what came of it.
	void sweep(char const* title, char const* path, std::string const& whole, std::string const& another) {
		bool const json = std::string(path).ends_with(".Json");
		bool const every = std::getenv("DAMAGE_SWEEP") != nullptr;
		size_t const sectors = whole.size() / kSector;
		size_t const step = every ? 1 : std::max<size_t>(1, sectors / 3);
		put(kBase, SongFile(97).synth("type=\"triangle\"", "", SongFile::row(50, {{0, 48}})).text());
		put(path, whole);
		CHECK_TEXT(load(path, "") == Came::changed, title); // it loads
		std::string const saved = asSaved();
		auto const has = tracksAndClips();
		CHECK_TEXT(load(path, saved) == Came::same, title); // the same each time
		for (Damage const& damage : damages(another)) {
			int places = 0;
			int refused = 0;
			int warnedChanged = 0;
			int silentChanged = 0;
			int warnedSame = 0;
			int silentSame = 0;
			int poorer = 0; // of the silent ones: with another number of tracks or clips
			std::string silent;
			for (size_t sector = 1; sector + 1 < sectors; sector += step) {
				size_t const at = sector * kSector;
				if (damage.make) {
					put(path, damage.make(whole, at));
				}
				else {
					put(path, whole);
					cannotRead(path, at);
				}
				Came const what = load(path, saved);
				host_card::setBadSectors(nullptr);
				places++;
				refused += what == Came::refused ? 1 : 0;
				(warned_ ? warnedSame : silentSame) += what == Came::same ? 1 : 0;
				(warned_ ? warnedChanged : silentChanged) += what == Came::changed ? 1 : 0;
				if (what == Came::changed && !warned_) {
					silent += " " + std::to_string(sector);
					poorer += tracksAndClips() != has ? 1 : 0;
				}
			}
			printf("%-22s %-15s refused %3d | changed: warned %3d, silent %3d (%d with tracks or clips lost) | same: warned %3d, "
			       "silent %3d |%s\n",
			       title, damage.what, refused, warnedChanged, silentChanged, poorer, warnedSame, silentSame, silent.c_str());
			fflush(stdout);
			// What the card's own faults leave is certain, wherever it is
			if (!damage.make || damage.what == std::string("zeros")) {
				if (refused != places) {
					tooFew_ += std::string(title) + ", " + damage.what + "; ";
				}
				continue;
			}
			// Of text in the place of text, what still reads as a song can't be: digits for digits, whole elements, attributes
			// gone. But most is: by the look alone, which takes no time, of every stretch a sector long, a quarter of one apart.
			// How many of the sectors themselves depends on where in the text they happen to begin, which a longer number moves
			int told = 0;
			int all = 0;
			for (size_t at = kSector; at + 2 * kSector <= whole.size(); at += kSector / 4) {
				hosted::DamagedText look;
				look.feed(damage.make(whole, at));
				told += look.look() != hosted::Look::whole ? 1 : 0;
				all++;
			}
			if (json ? 2 * told < all : 10 * told < 7 * all) { // JSON tells less
				tooFew_ += std::string(title) + ", " + damage.what + " " + std::to_string(told) + " of " + std::to_string(all) + "; ";
			}
		}
		f_unlink(path);
	}
};

TEST(DamagedInTheMiddle, Sweep) {
	if (!card) {
		return;
	}
	std::string const ours = savedByThisFirmware();
	std::string const theCards = readCardFile("SONGS/HEADLESS.XML");
	sweep("a song just saved", kNext, ours, theCards);
	sweep("the card's song", kNext, theCards, ours);
	if (char const* const more = std::getenv("DAMAGE_SONG")) {
		bool const json = std::string(more).ends_with(".Json");
		f_unlink(kNext);
		sweep(more, json ? kJson : kNext, readCardFile(more), ours);
	}
	STRCMP_EQUAL("", tooFew_.c_str());
}

// Nothing of the song that is there is given up, playing or not: not its undo steps, nor what is off in it; and the browser
// stays, to choose another.
TEST(DamagedInTheMiddle, ChosenInTheBrowserItIsRefusedAndNothingIsLost) {
	if (!card) {
		return;
	}
	std::string const text = savedByThisFirmware();
	std::string const damaged = withZerosAt(text, text.size() / 2);
	put(kBase, SongFile(97).synth("type=\"triangle\"", "", SongFile::row(50, {{0, 48}})).text());
	closeTheBrowser();
	loadSong(kBase);
	CHECK(host_audio::start("null")); // so that the engine's time goes on
	for (bool const playing : {false, true}) {
		if (playing) {
			playbackHandler.setupPlaybackUsingInternalClock();
			host_main::run(0.05);
		}
		std::string const before = asSaved();
		CHECK(actionLogger.getNewAction(ActionType::NOTE_EDIT) != nullptr);
		for (bool const readable : {true, false}) {
			put(kNext, readable ? damaged : text);
			clearPopup();
			Song const* const was = currentSong;
			currentSong->setSongFullPath(kNext); // where the browser opens
			CHECK(openUI(&loadSongUI));
			if (!readable) {
				cannotRead(kNext, text.size() / 2);
			}
			loadSongUI.performLoad();
			host_card::setBadSectors(nullptr);
			host_main::run(0.1);
			STRCMP_EQUAL(readable ? "SONG FILE DAMAGED" : "SD card error", popup().c_str());
			POINTERS_EQUAL(was, currentSong);
			CHECK_EQUAL(playing, playbackHandler.isEitherClockActive());
			CHECK(actionLogger.firstAction[BEFORE] != nullptr); // it can still be undone
			POINTERS_EQUAL(&loadSongUI, getCurrentUI());
			CHECK(readCardFile(kNext) == (readable ? damaged : text));
			loadSongUI.close();
			CHECK(asSaved() == before);
		}
	}
}

// Without the closing tag of <instruments> no clip is loaded: the reader takes all after it for more instruments. The song
// loads as far as it goes, and the player is told; and not of the good one right after it.
TEST(DamagedInTheMiddle, ASongWithoutOneOfItsClosingTagsLoadsWithAWarning) {
	if (!card) {
		return;
	}
	std::string const text = readCardFile("SONGS/HEADLESS.XML");
	put(kBase, SongFile(97).synth("type=\"triangle\"", "", SongFile::row(50, {{0, 48}})).text());
	put(kNext, text);
	CHECK(load(kNext, "") == Came::changed);
	CHECK_FALSE(warned_);
	auto const has = tracksAndClips();
	std::string const saved = asSaved();
	for (std::string const tag : {"</instruments>", "</sessionClips>", "</sections>", "</sound>", "</instrumentClip>", "</noteRows>"}) {
		size_t const at = text.find(tag);
		CHECK_TEXT(at != std::string::npos, tag.c_str());
		put(kNext, std::string(text).replace(at, tag.size(), tag.size(), ' '));
		CHECK_TEXT(load(kNext, saved) != Came::refused, tag.c_str());
		CHECK_TEXT(warned_, tag.c_str());
		CHECK_TEXT(tag != "</instruments>" || tracksAndClips() != has, tag.c_str());
	}
	put(kNext, text);
	CHECK(load(kNext, saved) == Came::same);
	CHECK_FALSE(warned_);
}

// What other programs may add or do, and the firmware's reader passes over: the song has all its tracks and clips.
TEST(DamagedInTheMiddle, SongsThatReadSoundlyLoadWhole) {
	if (!card) {
		return;
	}
	std::string const text = readCardFile("SONGS/HEADLESS.XML");
	put(kBase, SongFile(97).synth("type=\"triangle\"", "", SongFile::row(50, {{0, 48}})).text());
	put(kNext, text);
	CHECK(load(kNext, "") == Came::changed);
	auto const has = tracksAndClips();
	size_t const at = text.find("<instruments>");
	CHECK(at != std::string::npos);
	for (std::string const more :
	     {"<meta rootNote=\"C=60\"/>", "<meta><pan>0xG</pan></meta>", "<meta><a></b></c>", "<meta name='A\" y=\"=' />"}) {
		put(kNext, std::string(text).insert(at, more));
		CHECK_TEXT(load(kNext, "") != Came::refused, more.c_str());
		CHECK_TEXT(tracksAndClips() == has, more.c_str());
		printf("%s: %s\n", more.c_str(), warned_ ? "warned" : "no word");
	}
}

namespace {
/// Two synths with a clip of one note each, the second track and its clip after the one with the name.
std::string twoSynths() {
	return SongFile(120)
	    .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}))
	    .synth("type=\"saw\"", "", SongFile::row(64, {{0, 48}, {96, 48}}))
	    .text();
}
std::vector<std::string> oddNames() {
	std::string utf8;
	for (int i = 0; i < 300; i++) {
		utf8 += "\xC3\xA9";
	}
	return {"12\" Delay", "\"a\" b", "7\"", "a\"b", "a\" = b", "a\"='b", "a\" x=", "Ex" + std::string(509, 'g'),
	        "Ex" + std::string(510, 'g'), std::string(700, '-'), utf8, "it's", "A\" y=\"=", "A\" pan=\"0xG", "A\" y=\"0\"z", "A\"b><c"};
}
/// A name as it comes back from a save (engine patch 0147): one with both kinds of quote has single ones for its double
/// ones, and every other is as it was.
std::string onceSaved(std::string name) {
	if (name.find('\'') != std::string::npos) {
		std::replace(name.begin(), name.end(), '"', '\'');
	}
	return name;
}
} // namespace

// Whatever name is in a song, its save loads with all that follows the name, and the name comes back (engine patch 0147;
// before it, a double quote cut the name and lost what followed it, Dex b1j9sjrt). Names like these come from other
// programs' files and DX7 banks. The look tells only of a name with a tag's start in it.
TEST(DamagedInTheMiddle, WhateverNameIsInASongItsSaveLoads) {
	if (!card) {
		return;
	}
	for (std::string const& name : oddNames()) {
		for (int const where : {0, 3}) { // the clip's, or the track's and its folder's too
			std::string const what = std::to_string(where) + ", " + name.substr(0, 20);
			loadSong(putNext(twoSynths()));
			auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
			auto* const track = static_cast<Instrument*>(clip->output);
			clip->name.set(name.c_str());
			if (where == 3) {
				track->name.set(name.c_str());
				track->dirPath.set(name.c_str());
			}
			std::string const saved = asSaved(true);
			put(kNext, saved);
			closeTheBrowser();
			clearPopup();
			loadSong(kNext);
			STRCMP_EQUAL_TEXT("2 tracks, 2 clips, 3 notes", whatCameUp().c_str(), what.c_str());
			CHECK_EQUAL_TEXT(name.find('<') != std::string::npos, popup() == kWarning, what.c_str());
			auto* const back = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
			STRCMP_EQUAL_TEXT(onceSaved(name).c_str(), back->name.get(), what.c_str());
			if (where == 3) {
				STRCMP_EQUAL_TEXT(onceSaved(name).c_str(), back->output->name.get(), what.c_str());
			}
		}
	}
}

// Names from another program's file, in single quotes: loaded, saved by the firmware, and loaded again; and a sample's path.
TEST(DamagedInTheMiddle, NamesFromAnotherProgramsFileLoadAgainOnceSaved) {
	if (!card) {
		return;
	}
	std::string text = twoSynths();
	auto const replace = [&text](std::string const& what, std::string const& by) {
		size_t const at = text.find(what);
		CHECK_TEXT(at != std::string::npos, what.c_str());
		text.replace(at, what.size(), by);
	};
	replace("<instrumentClip ", "<instrumentClip clipName='say \"hi\" now' ");
	replace("type=\"saw\">", "type=\"sample\" fileName='SAMPLES/12\" KICK.WAV'>");
	loadSong(putNext(text));
	STRCMP_EQUAL("ZZHURTB", currentSong->name.get());
	STRCMP_EQUAL("say \"hi\" now",
	             static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0))->name.get());
	std::string const saved = asSaved(true);
	CHECK(saved.find("clipName='say \"hi\" now'") != std::string::npos);
	CHECK(saved.find("fileName='SAMPLES/12\" KICK.WAV'") != std::string::npos);
	put(kNext, saved);
	closeTheBrowser();
	loadSong(kNext);
	STRCMP_EQUAL("2 tracks, 2 clips, 3 notes", whatCameUp().c_str());
	STRCMP_EQUAL("say \"hi\" now",
	             static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0))->name.get());
	CHECK(asSaved(true).find("fileName='SAMPLES/12\" KICK.WAV'") != std::string::npos);
}

// XML, by the other ways in: the next song by MIDI, and the start song.
TEST(DamagedInTheMiddle, ByMidiAndAsTheStartSongToo) {
	if (!card) {
		return;
	}
	std::string const text = savedByThisFirmware();
	put(kBase, SongFile(97).synth("type=\"triangle\"", "", SongFile::row(50, {{0, 48}})).text());
	put(kNext, withZerosAt(text, text.size() / 2));
	closeTheBrowser();
	loadSong(kBase);
	clearPopup();
	nextSong();
	STRCMP_EQUAL("SONG FILE DAMAGED", popup().c_str());
	STRCMP_EQUAL("ZZHURTA", currentSong->name.get());
	clearPopup();
	Song const* const was = currentSong;
	CHECK(deluq::loadCardSong(kNext));
	STRCMP_EQUAL("SONG FILE DAMAGED", popup().c_str());
	POINTERS_EQUAL(was, currentSong);
	CHECK(getCurrentUI() != &loadSongUI);
	clearPopup();

	size_t const at = text.find("</sound>");
	put(kNext, std::string(text).replace(at, 8, 8, ' '));
	loadSong(kBase);
	clearPopup();
	nextSong(); // until it is up, at the end of the other's loop
	STRCMP_EQUAL("ZZHURTB", currentSong->name.get());
	STRCMP_EQUAL(kWarning, popup().c_str());
	clearPopup();
	loadSong(kBase);
	CHECK(deluq::loadCardSong(kNext));
	STRCMP_EQUAL("ZZHURTB", currentSong->name.get());
	STRCMP_EQUAL(kWarning, popup().c_str());
	host_main::run(0.3); // nor does anything take its place
	STRCMP_EQUAL(kWarning, popup().c_str());
}

namespace {
/// A card that takes 10 ms for each access, in simulated time, while the sound card's periods go by. The firmware's
/// thread is in the access meanwhile, where time moves only as it runs the audio routine: each call comes as long after the
/// one before as host_card.cpp waits between two. Without any the access would never end, so it is given up, and says so.
/// (That the calls come as often in real time is OwnCardReads' to check.)
class SlowCardInSimulatedTime {
public:
	static constexpr double kAccess = 0.010;
	static constexpr double kBetweenCalls = 0.000180;
	static constexpr std::chrono::seconds kGivesUp{10};
	SlowCardInSimulatedTime() : were_(host_main::audioRoutineHooks()) {
		here_ = this;
		host_main::setAudioRoutineHooks([] { here_->audioRoutineComes(); }, were_.after);
	}
	~SlowCardInSimulatedTime() {
		host_card::setBeforeOwnTransfer(nullptr);
		host_main::setAudioRoutineHooks(were_.before, were_.after);
		here_ = nullptr;
	}
	void run(double seconds) { time_.run(seconds); }
	/// From now on each access takes its time; or, false, none does.
	void slow(bool is) {
		if (is) {
			host_card::setBeforeOwnTransfer([this] { access(); });
		}
		else {
			host_card::setBeforeOwnTransfer(nullptr);
		}
	}
	static double now() { return double(SimulatedTime::nanoseconds()) * 1e-9; }
	int accesses = 0;              ///< Slow ones; on the card's thread, which the firmware's waits for
	std::atomic<bool> gaveUp{false}; ///< No audio routine came while an access waited

private:
	void access() { // on the card's thread
		accesses++;
		waiting_ = true;
		auto const end = std::chrono::steady_clock::now() + kGivesUp;
		while (waiting_ && !gaveUp) {
			if (std::chrono::steady_clock::now() > end) {
				gaveUp = true;
			}
			std::this_thread::sleep_for(std::chrono::microseconds(20));
		}
		waiting_ = false;
	}
	void audioRoutineComes() { // on the firmware's
		if (!waiting_) {
			return;
		}
		if (until_ == 0) {
			until_ = now() + kAccess;
		}
		time_.spend(kBetweenCalls);
		if (now() >= until_) {
			until_ = 0;
			waiting_ = false;
		}
	}
	static inline SlowCardInSimulatedTime* here_ = nullptr;
	host_main::AudioRoutineHooks were_;
	CardByHand card_;
	SimulatedTime time_{[this] { card_.takePeriod(); }};
	std::atomic<bool> waiting_{false};
	double until_ = 0;
};
} // namespace

// A card that takes 10 ms for each access, with a song playing: the look reads the file a piece at a time, and the audio
// routine runs all the while. In simulated time: by the clock, a busy machine that held one of the two threads off for a
// few milliseconds had a voice culled here now and then.
TEST(DamagedInTheMiddle, ASongPlaysOnWhileASlowCardIsLookedThrough) {
	if (!card) {
		return;
	}
	std::string const text = savedByThisFirmware();
	put(kBase, SongFile(97).synth("type=\"triangle\"", "", SongFile::row(50, {{0, 380}})).text());
	put(kNext, withZerosAt(text, text.size() - 3 * kSector)); // the look goes nearly to the end
	loadSong(kBase);
	clearPopup();
	SlowCardInSimulatedTime slowCard;
	playbackHandler.setupPlaybackUsingInternalClock();
	slowCard.run(0.1);
	currentSong->setSongFullPath(kNext);
	CHECK(openUI(&loadSongUI));
	auto const culled = [] {
		auto const& counts = AudioEngine::cullCounts;
		return unsigned(counts.hard + counts.released);
	};
	unsigned const culls = culled();
	uint32_t const from = AudioEngine::audioSampleTimer;
	double const before = slowCard.now();
	slowCard.slow(true);
	loadSongUI.performLoad();
	slowCard.slow(false);
	double const took = slowCard.now() - before;
	double const rendered = (AudioEngine::audioSampleTimer - from) / 44100.0;
	printf("a slow card: %d accesses in %.2f s, of them %.2f s rendered; culled %u\n", slowCard.accesses, took, rendered,
	       culled() - culls);
	CHECK_FALSE(slowCard.gaveUp);
	STRCMP_EQUAL("SONG FILE DAMAGED", popup().c_str());
	CHECK(took > 0.5);
	CHECK(rendered > took - 0.01); // all of it, but for what the ring holds
	CHECK_EQUAL(culls, culled());
	CHECK(playbackHandler.isEitherClockActive());
}

// The card reads the file as it is looked through, and fails as it is loaded: to the firmware's reader that was the end of
// the file.
TEST(DamagedInTheMiddle, ACardThatFailsOnlyLaterIsToldToo) {
	if (!card) {
		return;
	}
	std::string const text = savedByThisFirmware();
	put(kNext, text);
	closeTheBrowser();
	currentSong->setSongFullPath(kNext);
	CHECK(openUI(&loadSongUI));
	cannotRead(kNext, text.size() / 2, 1);
	loadSongUI.performLoad();
	host_card::setBadSectors(nullptr);
	CHECK(std::string("ZZHURTB") != currentSong->name.get());
	STRCMP_EQUAL("SD card error", popup().c_str());
}

TEST(DamagedInTheMiddle, AJsonSongIsRefusedToo) {
	if (!card) {
		return;
	}
	std::string const text = "{\"song\": {\n\t\"firmwareVersion\": \"c1.4.0\",\n\t\"rootNote\": 5,\n\t\"swingAmount\": 3,\n"
	                         "\t\"unknown\": [{\"notes\": \"0x"
	                         + std::string(4000, '0') + "\"}]\n}}";
	put(kBase, SongFile(97).synth("type=\"triangle\"", "", SongFile::row(50, {{0, 48}})).text());
	put(kJson, text);
	CHECK(load(kJson, "") == Came::changed); // it loads
	CHECK_EQUAL(5, currentSong->key.rootNote);
	CHECK_FALSE(warned_);
	put(kJson, std::string(text).replace(text.find("}]"), 2, " ]"));
	CHECK(load(kJson, "") == Came::changed);
	CHECK(warned_);
	put(kJson, withZerosAt(text, 1024));
	CHECK(load(kJson, "") == Came::refused);
	STRCMP_EQUAL("SONG FILE DAMAGED", popup().c_str());
}

namespace {
Error loadPreset(char const* path, OutputType type = OutputType::SYNTH, std::string const* label = nullptr) {
	FilePointer pointer{};
	CHECK(StorageManager::fileExists(path, &pointer));
	String name;
	String folder;
	name.set("ZZHURT");
	folder.set("SYNTHS");
	Instrument* loaded = nullptr;
	Error const error =
	    StorageManager::loadInstrumentFromFile(currentSong, nullptr, type, false, &loaded, &pointer, &name, &folder);
	CHECK_EQUAL(error == Error::NONE, loaded != nullptr);
	if (loaded != nullptr) {
		if (label != nullptr) { // of controller 7, and the one after it
			auto* const midi = static_cast<MIDIInstrument*>(loaded);
			STRCMP_EQUAL(label->c_str(), std::string(midi->getNameFromCC(7)).c_str());
			STRCMP_EQUAL("next", std::string(midi->getNameFromCC(8)).c_str());
		}
		currentSong->deleteOutput(loaded);
	}
	return error;
}
} // namespace

// Every load of a synth, a kit or a kit row's synth goes through one function; how each way in takes its refusal is in
// cut_preset_tests.cpp.
TEST(DamagedInTheMiddle, APresetIsRefused) {
	if (!card) {
		return;
	}
	f_mkdir("SYNTHS");
	for (char const* const which : {"SYNTHS/BELLS/B08 METAL HIT.XML", "KITS/DRUM KIT.XML"}) {
		OutputType const type = which[0] == 'K' ? OutputType::KIT : OutputType::SYNTH;
		std::string const text = readCardFile(which);
		put(kSynth, text);
		CHECK_TEXT(loadPreset(kSynth, type) == Error::NONE, which);
		for (size_t at = kSector; at + 2 * kSector < text.size(); at += 5 * kSector) {
			put(kSynth, withZerosAt(text, at));
			CHECK_TEXT(loadPreset(kSynth, type) == Error::PRESET_FILE_DAMAGED, which);
			put(kSynth, text);
			cannotRead(kSynth, at);
			CHECK_TEXT(loadPreset(kSynth, type) == Error::SD_CARD, which);
			cannotRead(kSynth, at, 1); // fine when looked through
			CHECK_TEXT(loadPreset(kSynth, type) == Error::SD_CARD, which);
			host_card::setBadSectors(nullptr);
		}
	}
}

// MIDI presets, whole: padded with zeros, as a copy may leave them, or with nothing in them. And with the labels of a
// device's controllers, which come back with the quotes in them, and the label after them too (engine patch 0147).
TEST(DamagedInTheMiddle, MidiPresetsLoad) {
	if (!card) {
		return;
	}
	f_mkdir("SYNTHS");
	std::string const header = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
	std::string const zeros(600, '\0');
	for (std::string const& text : {header + "<midi>\n</midi>\n", header + "<midi>\n</midi>\n" + zeros, header + "<midi />\n",
	                                header + "<midi />\n" + zeros}) {
		put(kSynth, text);
		CHECK_TEXT(loadPreset(kSynth, OutputType::MIDI_OUT) == Error::NONE, text.c_str());
	}
	for (std::string const& label : oddNames()) {
		auto* const midi =
		    static_cast<MIDIInstrument*>(StorageManager::createNewNonAudioInstrument(OutputType::MIDI_OUT, 3, -1));
		CHECK(midi != nullptr);
		midi->setNameForCC(7, label);
		midi->setNameForCC(8, "next");
		midi->editedByUser = true;
		f_unlink(kSynth);
		CHECK(StorageManager::createXMLFile(kSynth, smSerializer, true, false) == Error::NONE);
		midi->writeToFile(nullptr, currentSong);
		CHECK(GetSerializer().closeFileAfterWriting(kSynth, header.c_str(), "\n</midi>\n") == Error::NONE);
		void* const memory = dynamic_cast<void*>(midi);
		midi->~MIDIInstrument();
		delugeDealloc(memory);
		std::string const back = onceSaved(label);
		// The reader keeps the start of a longer label only, as it always has: those aren't held against what was set
		CHECK_TEXT(loadPreset(kSynth, OutputType::MIDI_OUT, back.size() < 256 ? &back : nullptr) == Error::NONE,
		           label.c_str());
	}
	std::string const text = readCardFile(kSynth);
	put(kSynth, withZerosAt(text, kSector));
	CHECK(loadPreset(kSynth, OutputType::MIDI_OUT) == Error::PRESET_FILE_DAMAGED);
	host_main::run(0.3);
	clearPopup();
	put(kSynth, header + "<midi presetName='A' channel='1'/>");
	CHECK(loadPreset(kSynth, OutputType::MIDI_OUT) == Error::NONE);
	host_main::run(0.3);
	STRCMP_EQUAL("", popup().c_str());
	size_t const at = text.find("</midiDevice>");
	CHECK(at != std::string::npos);
	put(kSynth, std::string(text).replace(at, 13, 13, ' '));
	CHECK(loadPreset(kSynth, OutputType::MIDI_OUT) == Error::NONE);
	host_main::run(0.3);
	STRCMP_EQUAL(kWarning, popup().c_str());
}

// A preset that looks damaged loads in every way, and the player is told once it has: in the browser as its cursor comes to
// the file, with Master and no browser, for a new track, and for a kit's row.
TEST(DamagedInTheMiddle, APresetThatLooksDamagedLoadsWithAWarning) {
	if (!card) {
		return;
	}
	std::string const text = readCardFile("SYNTHS/BELLS/B08 METAL HIT.XML");
	size_t const at = text.find("</defaultParams>");
	CHECK(at != std::string::npos);
	put(kSynth, text);
	put("SYNTHS/ZZHURU.XML", std::string(text).replace(at, 16, 16, ' '));
	loadSong(SongFile(97).synth("type=\"triangle\"", "", "").synth("type=\"sine\"", "", ""));
	CHECK(host_audio::start("null")); // so that the engine's time goes on
	auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
	auto const from = [clip](char const* name) {
		clip->output->name.set(name);
		static_cast<Instrument*>(clip->output)->dirPath.set("SYNTHS");
		currentSong->setCurrentClip(clip);
		changeRootUI(&instrumentClipView);
		host_main::run(0.1);
		clearPopup();
	};
	from("ZZHURT");
	loadInstrumentPresetUI.setupLoadInstrument(OutputType::SYNTH, static_cast<Instrument*>(clip->output), clip);
	CHECK(openUI(&loadInstrumentPresetUI));
	host_main::run(0.3);
	STRCMP_EQUAL("", popup().c_str());
	getCurrentUI()->selectEncoderAction(1);
	host_main::run(0.3);
	STRCMP_EQUAL("ZZHURU", clip->output->name.get());
	STRCMP_EQUAL(kWarning, popup().c_str());
	getCurrentUI()->close();

	from("ZZHURT");
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	view.navigateThroughPresetsForInstrumentClip(
	    1, setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(clip));
	host_main::run(0.3);
	STRCMP_EQUAL("ZZHURU", clip->output->name.get());
	STRCMP_EQUAL(kWarning, popup().c_str());
	clearPopup();

	FilePointer pointer{};
	CHECK(StorageManager::fileExists("SYNTHS/ZZHURU.XML", &pointer));
	String name;
	String folder;
	name.set("ZZHURU");
	folder.set("SYNTHS");
	SoundDrum* drum = nullptr;
	CHECK(StorageManager::loadSynthToDrum(currentSong, clip, false, &drum, &pointer, &name, &folder) == Error::NONE);
	currentSong->deleteBackedUpParamManagersForModControllable(drum);
	drum->~SoundDrum();
	delugeDealloc(drum);
	host_main::run(0.3);
	STRCMP_EQUAL(kWarning, popup().c_str());
}

// Nobody chose the preset of a new track: it is the next free one on the card. A damaged one is passed over, but not one that
// only looks so.
TEST(DamagedInTheMiddle, ANewTrackPassesOverADamagedPreset) {
	if (!card) {
		return;
	}
	std::string const text = readCardFile("SYNTHS/BELLS/B08 METAL HIT.XML");
	put("SYNTHS/!HURT.XML", withZerosAt(text, 4 * kSector));
	size_t const at = text.find("</defaultParams>");
	CHECK(at != std::string::npos);
	put("SYNTHS/!LOOKS.XML", std::string(text).replace(at, 16, 16, ' '));
	loadSong(SongFile(97).synth("type=\"triangle\"", "", "").synth("type=\"sine\"", "", ""));
	CHECK(host_audio::start("null")); // so that the engine's time goes on
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.1);
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	currentSong->songViewYScroll = 0;
	changeRootUI(&sessionView);
	static std::atomic<int> accesses;
	accesses = 0;
	host_card::setBeforeOwnTransfer([] { accesses++; });
	sessionView.padAction(3, 2, 127);
	sessionView.padAction(3, 2, 0);
	host_card::setBeforeOwnTransfer(nullptr);
	printf("a new track, past a damaged preset: %d accesses of the card\n", accesses.load());
	LONGS_EQUAL(3, currentSong->getNumOutputs());
	bool found = false;
	for (int i = 0; i < 3; i++) {
		found |= std::string("!LOOKS") == currentSong->sessionClips.getClipAtIndex(i)->output->name.get();
	}
	CHECK(found);
	host_main::run(0.3);
	STRCMP_EQUAL(kWarning, popup().c_str());
}

// What the look adds to the load of a song of some hundred kilobytes. Its samples, if it had any, would take longer yet.
TEST(DamagedInTheMiddle, TheLookAtABigSongIsShort) {
	if (!card) {
		return;
	}
	auto const ms = [](std::function<void()> const& what) {
		auto const before = std::chrono::steady_clock::now();
		what();
		return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
	};
	SongFile song(120);
	std::vector<std::pair<int, int>> many;
	for (int i = 0; i < 64; i++) {
		many.emplace_back(i * 6, 5);
	}
	for (int i = 0; i < 60; i++) {
		song.synth("type=\"sine\"", "", SongFile::row(48 + i % 24, many) + SongFile::row(36 + i % 24, many));
	}
	loadSong(song);
	put(kNext, asSaved(true));
	FIL file;
	double look = 1e9;
	double load = 1e9;
	unsigned size = 0;
	for (int i = 0; i < 5; i++) {
		CHECK_EQUAL(FR_OK, f_open(&file, kNext, FA_READ));
		size = static_cast<unsigned>(f_size(&file));
		look = std::min(look, ms([&file] { CHECK(hosted::lookThrough(file, [] {}) == hosted::Look::whole); }));
		CHECK_EQUAL(0, f_tell(&file));
		f_close(&file);
		closeTheBrowser();
		currentSong->setSongFullPath(kNext);
		CHECK(openUI(&loadSongUI));
		load = std::min(load, ms([] { loadSongUI.performLoad(); }));
		STRCMP_EQUAL("ZZHURTB", currentSong->name.get());
		CHECK_EQUAL(60, currentSong->sessionClips.getNumElements());
	}
	printf("a song of %u bytes: the look %.3f ms, the load with it %.1f ms\n", size, look, load);
	CHECK(look < 150); // a PC takes some ms, and an emulated ARM longer
}
