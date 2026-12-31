// A song file that is whole to look at, but turns out damaged as it is read: a clip on a track the song hasn't got, say. It
// is refused, and the song that plays plays on; but what of that one didn't sound (clips switched off, their tracks, drums
// with no notes), and its undo steps, had been deleted by then to make room. Unsaved work in them was gone, and a save then
// wrote the smaller song. Now the new song is read first, and room made only if it doesn't fit (engine patch 0089).
//
// What a song is worth is what a save of it would write. Files cut off never come this far (cut_song_tests.cpp).
#include "sampled_song.h"
#include "OSLikeStuff/scheduler_api.h"
#include "gui/views/arranger_view.h"
#include "gui/views/session_view.h"
#include "hid/display/display.h"
#include "host_audio.h"
#include "hosted_slot.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include "popup_text.h"
#include "room_for_a_song.h"
#include <algorithm>
#include <regex>

using namespace sampled_song;

namespace {
constexpr char const* kPlays = "SONGS/ZZDAMA.XML"; ///< The last in the folder but one, and
constexpr char const* kNext = "SONGS/ZZDAMB.XML";  ///< the one after it
constexpr char const* kSaved = "SONGS/DAMSAVED.XML";

/// text with its nth `what` made `by`.
std::string with(std::string text, std::string const& what, std::string const& by, int nth = 1) {
	size_t at = text.find(what);
	for (int i = 1; i < nth && at != std::string::npos; i++) {
		at = text.find(what, at + 1);
	}
	CHECK_TEXT(at != std::string::npos, what.c_str());
	return text.replace(at, what.size(), by);
}

/// The song with a kit of two drums more, the second with no notes, which plays.
std::string withAKit(std::string text) {
	std::string drums;
	std::string rows;
	for (char const* const n : {"0", "1"}) {
		drums += std::string("<sound name=\"DRUM") + n + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
		         "lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
		rows += std::string("<noteRow colourOffset=\"0\" drumIndex=\"") + n + "\""
		        + (*n == '0' ? " noteData=\"0x00000000000000306414\"" : "")
		        + ">\n<soundParams volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\" />\n</noteRow>\n";
	}
	text.insert(text.find("</instruments>"), "<kit presetName=\"TWO\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                                             + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n");
	text.insert(text.find("</sessionClips>"),
	            "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"TWO\" instrumentPresetFolder=\"KITS\" "
	            "isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" affectEntire=\"0\">\n"
	            "<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	                + rows + "</noteRows>\n</instrumentClip>\n");
	return text;
}

/// Of three synths and a kit only the first synth and the kit play: that synth's second clip is off, as are the other
/// synths, and one drum has no notes.
std::string songThatPlays() {
	std::string text = SongFile(120)
	                       .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}, {96, 48}}))
	                       .synth("type=\"square\"", "", SongFile::row(64, {{0, 48}, {192, 48}}))
	                       .synth("type=\"saw\"", "", SongFile::row(67, {{48, 48}}))
	                       .text();
	std::string const on = "isPlaying=\"1\"";
	size_t const clip = text.find("<instrumentClip ");
	size_t const end = text.find("</instrumentClip>\n") + std::string("</instrumentClip>\n").size();
	std::string const second = with(with(text.substr(clip, end - clip), on, "isPlaying=\"0\""), "y=\"60\"", "y=\"72\"");
	text.insert(end, second);
	text = with(with(text, on, "isPlaying=\"0\"", 3), on, "isPlaying=\"0\"", 2);
	// In the arrangement, the clip that plays for 16 bars and then its track's other one
	text = with(text, "<sound ", "<sound clipInstances=\"0x000000000000180000000000000018000000018000000001\" ");
	return withAKit(text);
}

struct Damage {
	char const* what;
	std::string text;
};
/// Songs closed at their end, each with a fault that the firmware finds only as it reads.
std::vector<Damage> damages() {
	std::string const whole = SongFile(90)
	                              .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}))
	                              .synth("type=\"sine\"", "", SongFile::row(62, {{0, 48}}))
	                              .audioClip("", 0, 0, 384)
	                              .text();
	std::string const twoAlike = "<sampleRanges>\n<sampleRange rangeTopNote=\"60\" fileName=\"\" />\n"
	                             "<sampleRange rangeTopNote=\"60\" fileName=\"\" />\n</sampleRanges>\n";
	return {
	    {"an audio clip on a track that isn't there", with(whole, "trackName=\"AUDIO3\"", "trackName=\"NOBODY\"")},
	    {"a synth's clip on one that isn't there", with(whole, "instrumentPresetName=\"1\"", "instrumentPresetName=\"9\"")},
	    {"a clip of another's track, which isn't there",
	     with(whole, "<soundParams ", "<instrument>\n<referToTrackId>7</referToTrackId>\n</instrument>\n<soundParams ")},
	    {"two sample ranges up to the same note",
	     SongFile(90).synth("type=\"sample\"", twoAlike, SongFile::row(60, {{0, 48}})).text()},
	};
}

void put(char const* path, std::string const& text) {
	writeCardFile(path, text.data(), text.size());
}
/// What a save of the song would write now.
std::string asSaved() {
	f_unlink(kSaved);
	CHECK(StorageManager::createXMLFile(kSaved, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(kSaved, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n")
	      == Error::NONE);
	std::string const text = readCardFile(kSaved);
	f_unlink(kSaved);
	return text;
}

/// What a save would write, but for what the songs here don't say and the firmware fills in as it likes: the arpeggiators'
/// patterns are drawn at random, and the reverb's sidechain is as the last song left it.
std::string asSavedButForChance() {
	std::string text = std::regex_replace(asSaved(), std::regex("notePattern=\"[0-9A-Fa-f]*\""), "");
	size_t const reverb = text.find("<reverb");
	size_t const end = text.find("</reverb>");
	CHECK(reverb != std::string::npos && end != std::string::npos);
	return text.erase(reverb, end - reverb);
}
} // namespace

TEST_GROUP(DamagedSong) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	void setup() override {
		if (card) {
			mountTheCard();
			put(kPlays, songThatPlays());
			loadSong(kPlays);
			CHECK(host_audio::start("null")); // so that the engine's time goes on
			host_main::run(0.1);
			clearPopup();
			CHECK_EQUAL(5, currentSong->sessionClips.getNumElements());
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
			clearPopup();
			for (char const* path : {kPlays, kNext, kSaved}) {
				f_unlink(path);
			}
		}
	}
	void clearPopup() {
		display->removeWorkingAnimation();
		display->cancelPopup();
		host_main::run(0.1);
	}
	void play() {
		playbackHandler.setupPlaybackUsingInternalClock();
		host_main::run(0.05);
	}
	InstrumentClip* clip(int index) {
		return static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(index));
	}
	/// Work in clips that are off, which no file has yet, and a step to undo.
	void workOnWhatIsOff() {
		clip(1)->noteRows.getElement(0)->notes.getElement(0)->setVelocity(31);
		clip(2)->noteRows.getElement(0)->notes.getElement(1)->setLength(17);
		CHECK(actionLogger.getNewAction(ActionType::NOTE_EDIT) != nullptr);
	}
	/// The song now is `whole`, as a save tells; if not, says where it first differs.
	static void same(std::string const& whole, std::string const& what) {
		std::string const is = asSavedButForChance();
		size_t const at = std::mismatch(whole.begin(), whole.end(), is.begin(), is.end()).first - whole.begin();
		if (whole != is) {
			size_t const from = at < 60 ? 0 : at - 60;
			FAIL((what + ": expected ..." + whole.substr(from, 120) + "...\nbut was ..." + is.substr(from, 120)).c_str());
		}
	}
	void nextSong() {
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
	}
	void chosenInTheBrowser() {
		String name;
		name.set(&currentSong->name);
		currentSong->setSongFullPath(kNext); // where the browser opens
		CHECK(openUI(&loadSongUI));
		currentSong->name.set(&name);
		loadSongUI.performLoad();
	}
};

TEST(DamagedSong, ItCostsTheSongThatPlaysNothing) {
	if (!card) {
		return;
	}
	workOnWhatIsOff();
	play();
	Song const* const was = currentSong;
	std::string const before = asSaved();
	STRCMP_EQUAL(before.c_str(), asSaved().c_str()); // which playing on doesn't change
	for (bool const byMidi : {false, true}) {
		for (Damage const& damage : damages()) {
			put(kNext, damage.text);
			byMidi ? nextSong() : chosenInTheBrowser();
			POINTERS_EQUAL_TEXT(was, currentSong, damage.what);
			CHECK_TEXT(playbackHandler.isEitherClockActive(), damage.what);
			CHECK_EQUAL_TEXT(5, currentSong->sessionClips.getNumElements(), damage.what);
			STRCMP_EQUAL_TEXT(before.c_str(), asSaved().c_str(), damage.what);
			CHECK_TEXT(actionLogger.firstAction[BEFORE] != nullptr, damage.what); // it can still be undone
			POINTERS_EQUAL_TEXT(&sessionView, getCurrentUI(), damage.what);
			clearPopup();
		}
	}
}

// A song refused because a hosted engine in it gets no memory (engine patch 0112) was read a second time, with room made by
// deleting the clips that are off, the arrangement and the undo steps of the song that plays. An engine's memory is the
// host's, which none of that gives back (engine patch 0143).
TEST(DamagedSong, OneWhoseEngineGetsNoMemoryCostsTheSongThatPlaysNothing) {
	if (!card) {
		return;
	}
	workOnWhatIsOff();
	play();
	Song const* const was = currentSong;
	std::string const before = asSaved();
	auto const next = [](char const* engine) {
		return SongFile(90)
		    .hosted(std::string("hostedEngine=\"") + engine + "\"", SongFile::row(60, {{0, 48}}))
		    .text();
	};
	struct Case {
		char const* what;
		std::string text;
		hosted::Slot::Lack lack;
	};
	for (Case const& c :
	     {Case{"an engine", next("fm1-8p"), hosted::Slot::Lack::ENGINES},
	      Case{"the name of a later one", next("later"), hosted::Slot::Lack::TEXTS}}) {
		put(kNext, c.text);
		for (bool const byMidi : {false, true}) {
			hosted::Slot::NoMemoryForTest const none(c.lack);
			byMidi ? nextSong() : chosenInTheBrowser();
			popup_text::State const said = popup_text::slot().read();
			STRCMP_EQUAL_TEXT("Insufficient RAM", said.text.data(), c.what);
			POINTERS_EQUAL_TEXT(was, currentSong, c.what);
			CHECK_TEXT(playbackHandler.isEitherClockActive(), c.what);
			CHECK_EQUAL_TEXT(5, currentSong->sessionClips.getNumElements(), c.what);
			STRCMP_EQUAL_TEXT(before.c_str(), asSaved().c_str(), c.what);
			CHECK_TEXT(actionLogger.firstAction[BEFORE] != nullptr, c.what);
			clearPopup();
		}
	}
	// With memory again it loads
	put(kNext, next("fm1-8p"));
	chosenInTheBrowser();
	STRCMP_EQUAL("ZZDAMB", currentSong->name.get());
}

namespace {
/// As many synths, each with one clip of four rows, on or off.
std::string manySynths(int howMany, bool on) {
	SongFile song(960); // whose loop, which the next song waits for, is short
	for (int i = 0; i < howMany; i++) {
		std::string rows;
		for (int row = 0; row < 4; row++) {
			rows += SongFile::row(48 + i % 12 + 3 * row, {{0, 24}, {48, 24}, {96, 24}, {192, 24}});
		}
		song.synth("type=\"sine\"", "", rows);
	}
	std::string text = song.text();
	std::string const playing = "isPlaying=\"1\"";
	for (size_t at = text.find(playing); !on && at != std::string::npos; at = text.find(playing, at + 1)) {
		text.replace(at, playing.size(), "isPlaying=\"0\"");
	}
	return text;
}
} // namespace

// With too little memory for both songs, what won't sound of the playing one goes first, as it always did, and the new one
// loads whole. Under some 200 KiB the firmware freezes as it deletes clips (E170), with this patch or without.
TEST(DamagedSong, AWholeSongThatDoesNotFitBesideTheOtherLoadsAllTheSame) {
	if (!card) {
		return;
	}
	put(kNext, withAKit(with(manySynths(12, false), "isPlaying=\"0\"", "isPlaying=\"1\"")));
	loadSong(kNext);
	std::string const whole = asSavedButForChance();
	put(kPlays, with(manySynths(40, false), "isPlaying=\"0\"", "isPlaying=\"1\""));
	for (size_t const spare : {250, 360, 500, 700, 1000, 2000, 5000}) { // KiB
		loadSong(kPlays);
		clearPopup();
		play();
		{
			Blocks taken;
			takeAllMemoryBut(spare, taken);
			chosenInTheBrowser();
		}
		std::string const what = std::to_string(spare) + " KiB";
		STRCMP_EQUAL_TEXT("ZZDAMB", currentSong->name.get(), what.c_str());
		same(whole, what);
		playbackHandler.endPlayback();
		clearPopup();
	}
}

// A song in a file so terse that the size of it promises too little: it is read once more, with room made.
TEST(DamagedSong, AWholeSongThatTurnsOutNotToFitLoadsAllTheSame) {
	if (!card) {
		return;
	}
	put(kNext, with(manySynths(260, false), "isPlaying=\"0\"", "isPlaying=\"1\""));
	loadSong(kNext);
	std::string const whole = asSavedButForChance();
	put(kPlays, with(manySynths(170, false), "isPlaying=\"0\"", "isPlaying=\"1\""));
	loadSong(kPlays);
	clearPopup();
	play();
	CHECK(hosted::roomForASong(readCardFile(kNext).size()));
	chosenInTheBrowser();
	STRCMP_EQUAL("ZZDAMB", currentSong->name.get());
	same(whole, "read again");
}

// With little memory a damaged one costs what it always did, and no more.
TEST(DamagedSong, WithLittleMemoryItCostsWhatIsOff) {
	if (!card) {
		return;
	}
	play();
	Song const* const was = currentSong;
	put(kNext, damages()[0].text);
	{
		Blocks taken;
		takeAllMemoryBut(1000, taken);
		chosenInTheBrowser();
	}
	POINTERS_EQUAL(was, currentSong);
	CHECK(playbackHandler.isEitherClockActive());
	CHECK_EQUAL(2, currentSong->sessionClips.getNumElements());
	POINTERS_EQUAL(&sessionView, getCurrentUI());
}

// The arranger went over to the session, and Record off, before the file was read.
TEST(DamagedSong, TheArrangementPlaysOnAndRecordStaysOn) {
	if (!card) {
		return;
	}
	changeRootUI(&arrangerView);
	play();
	CHECK(arrangement.hasPlaybackActive());
	put(kNext, damages()[0].text);
	chosenInTheBrowser();
	CHECK(arrangement.hasPlaybackActive());
	playbackHandler.endPlayback();
	clearPopup();

	changeRootUI(&sessionView);
	playbackHandler.recording = RecordingMode::NORMAL;
	play();
	chosenInTheBrowser();
	CHECK(playbackHandler.isEitherClockActive());
	CHECK(playbackHandler.recording == RecordingMode::NORMAL);
	playbackHandler.recording = RecordingMode::OFF;
}
