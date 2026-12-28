// A song file that was cut off, by a copy that broke off, say: it loaded as far as it went, without a word, and a save then
// made the loss final. Now it is refused before anything of the song that is there is given up, and the player is told
// (deluge/hosted/cut_off.h, engine patch 0080). In the running engine, by each way a song comes in: chosen in the browser,
// as the start song, and as the next song by MIDI. The share sync's part is in ../share_sync/share_sync_tests.cpp.
#include "sampled_song.h"
#include "OSLikeStuff/scheduler_api.h"
#include "cut_off.h"
#include "deluq_instance.h"
#include "gui/views/session_view.h"
#include "hid/display/display.h"
#include "host_audio.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note_row.h"
#include "popup_text.h"
#include <chrono>
#include <cstdio>
#include <ctime>

using namespace sampled_song;

namespace {
constexpr char const* kPlays = "SONGS/ZZCUTA.XML"; ///< The last in the folder but one, and
constexpr char const* kNext = "SONGS/ZZCUTB.XML";  ///< the one after it
constexpr char const* kJson = "SONGS/ZZCUTC.Json";

/// Two tracks, a clip in each, three notes in each.
std::string wholeSong() {
	return SongFile(120)
	    .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}, {96, 48}}) + SongFile::row(64, {{192, 48}}))
	    .synth("type=\"sine\"", "", SongFile::row(67, {{0, 48}, {96, 48}, {192, 48}}))
	    .text();
}
/// The song up to its nth `what`, and this many characters more.
std::string upTo(std::string const& text, std::string const& what, int nth, size_t more) {
	size_t at = text.find(what);
	for (int i = 1; i < nth; i++) {
		at = text.find(what, at + 1);
	}
	CHECK(at != std::string::npos);
	return text.substr(0, at + more);
}
struct Cut {
	char const* where;
	std::string text;
};
std::vector<Cut> cuts() {
	std::string const whole = wholeSong();
	return {{"in a tag", upTo(whole, "<osc1 type", 2, 7)},
	        {"between two tracks", upTo(whole, "</sound>", 1, 9)},
	        {"between two clips", upTo(whole, "</instrumentClip>", 1, 18)},
	        {"in the notes", upTo(whole, "noteData=\"0x", 1, 20)},
	        {"before the last closing tag", upTo(whole, "</song>", 1, 0)},
	        {"in the last closing tag", upTo(whole, "</song>", 1, 4)}};
}
void put(char const* path, std::string const& text) {
	writeCardFile(path, text.data(), text.size());
}
int notes() {
	int n = 0;
	for (int c = 0; c < currentSong->sessionClips.getNumElements(); c++) {
		auto& rows = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(c))->noteRows;
		for (int r = 0; r < rows.getNumElements(); r++) {
			n += rows.getElement(r)->notes.getNumElements();
		}
	}
	return n;
}
std::string popup() {
	host_main::run(0.1);
	popup_text::State const state = popup_text::slot().read();
	return state.kind == popup_text::Kind::popup ? std::string(state.text.data()) : std::string();
}
} // namespace

TEST_GROUP(CutSong) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	void setup() override {
		if (card) {
			mountTheCard();
			put(kPlays, wholeSong());
			loadSong(kPlays);
			CHECK(host_audio::start("null")); // so that the engine's time goes on
			host_main::run(0.1);
			clearPopup();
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
			for (char const* path : {kPlays, kNext, kJson}) {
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
	/// The next song in the folder, as MIDI asks for it, until it is up or refused.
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
	/// The song that was there is, whole; the player was told; and the file is as it was.
	void refused(Cut const& cut, Song const* was) {
		STRCMP_EQUAL_TEXT("SONG FILE CUT OFF", popup().c_str(), cut.where);
		POINTERS_EQUAL_TEXT(was, currentSong, cut.where);
		STRCMP_EQUAL_TEXT("ZZCUTA", currentSong->name.get(), cut.where);
		CHECK_EQUAL_TEXT(6, notes(), cut.where);
		CHECK_TEXT(cut.text == readCardFile(kNext), cut.where);
	}
};

TEST(CutSong, ChosenInTheBrowserItIsRefusedAndNothingIsLost) {
	if (!card) {
		return;
	}
	for (bool const playing : {false, true}) {
		if (playing) {
			play();
		}
		CHECK(actionLogger.getNewAction(ActionType::NOTE_EDIT) != nullptr);
		for (Cut const& cut : cuts()) {
			put(kNext, cut.text);
			Song const* const was = currentSong;
			String name;
			name.set(&currentSong->name);
			currentSong->setSongFullPath(kNext); // where the browser opens
			CHECK(openUI(&loadSongUI));
			currentSong->name.set(&name);
			loadSongUI.performLoad();
			refused(cut, was);
			CHECK_EQUAL_TEXT(playing, playbackHandler.isEitherClockActive(), cut.where);
			CHECK_TEXT(actionLogger.firstAction[BEFORE] != nullptr, cut.where); // it can still be undone
			POINTERS_EQUAL_TEXT(&loadSongUI, getCurrentUI(), cut.where); // to choose another
			loadSongUI.close();
			clearPopup();
		}
	}
}

TEST(CutSong, AsTheNextSongByMidiItIsRefusedAndTheOtherPlaysOn) {
	if (!card) {
		return;
	}
	play();
	for (Cut const& cut : cuts()) {
		put(kNext, cut.text);
		Song const* const was = currentSong;
		nextSong();
		refused(cut, was);
		CHECK_TEXT(playbackHandler.isEitherClockActive(), cut.where);
		CHECK_TEXT(getCurrentUI() != nullptr && getCurrentUI() != &loadSongUI, cut.where);
		clearPopup();
	}
}

// DeluQ starts all the same, with the song there is before one is loaded, a blank one, and not under the file's name.
TEST(CutSong, AsTheStartSongItLeavesTheBlankOne) {
	if (!card) {
		return;
	}
	for (Cut const& cut : cuts()) {
		put(kNext, cut.text);
		Song const* const was = currentSong;
		CHECK_TEXT(deluq::loadCardSong(kNext), cut.where);
		STRCMP_EQUAL_TEXT("SONG FILE CUT OFF", popup().c_str(), cut.where);
		POINTERS_EQUAL_TEXT(was, currentSong, cut.where);
		CHECK_TEXT(currentSong->name.isEmpty(), cut.where);
		CHECK_TEXT(getCurrentUI() != &loadSongUI, cut.where);
		clearPopup();
	}
}

// What a Deluge wrote completely loads, however it ends.
TEST(CutSong, WholeSongsLoad) {
	if (!card) {
		return;
	}
	std::string const whole = wholeSong();
	std::string const bare = whole.substr(0, whole.size() - 1); // no last line end
	std::string old = whole; // its versions as elements before the song, as old firmware wrote them
	std::string const versions = " firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\"";
	CHECK(old.find(versions) != std::string::npos);
	old.erase(old.find(versions), versions.size());
	old.insert(old.find("<song"), "<firmwareVersion>1.2.0</firmwareVersion>\n<earliestCompatibleFirmware>1.2.0"
	                              "</earliestCompatibleFirmware>\n");
	for (Cut const& song : {Cut{"as written", whole}, Cut{"no last line end", bare}, Cut{"blanks", bare + "  \r\n\r\n\t"},
	                        Cut{"zeros", whole + std::string(3000, '\0')}, Cut{"old firmware", old}}) {
		put(kNext, song.text);
		loadSong(kNext);
		CHECK_TEXT(popup() != "SONG FILE CUT OFF", song.where);
		STRCMP_EQUAL_TEXT("ZZCUTB", currentSong->name.get(), song.where);
		CHECK_EQUAL_TEXT(6, notes(), song.where);
	}
	saveAndLoadAgain(); // as the firmware writes it now
	STRCMP_EQUAL("DELUQTS2", currentSong->name.get());
	CHECK_EQUAL(6, notes());
}

// The browser lists songs in JSON too, which this firmware reads but doesn't write. By MIDI, as the browser opens on XML ones.
TEST(CutSong, AJsonSongLoadsWholeAndIsRefusedCutOff) {
	if (!card) {
		return;
	}
	std::string const whole =
	    "{\"song\": {\n\t\"firmwareVersion\": \"c1.4.0\",\n\t\"rootNote\": 5,\n\t\"swingAmount\": 3}}";
	play();
	put(kJson, whole.substr(0, whole.size() - 3));
	nextSong();
	STRCMP_EQUAL("SONG FILE CUT OFF", popup().c_str());
	STRCMP_EQUAL("ZZCUTA", currentSong->name.get());
	clearPopup();
	put(kJson, whole);
	nextSong();
	STRCMP_EQUAL("ZZCUTC", currentSong->name.get());
	CHECK_EQUAL(5, currentSong->key.rootNote);
}

namespace {
/// The processor time this thread has used, in milliseconds. What the look costs the audio is the work it does: a wall
/// clock adds whatever time the thread is not on a core (the runner's other jobs, under qemu the emulator's own), which
/// no length of the look in the engine has a part in. The wall time is printed beside it. (Not shown to be what failed
/// CI once: on black2 under qemu the two agree to within 0.1 ms, 2.4 to 4.8 ms, and the failure was not reproduced.)
double cpuMilliseconds() {
	timespec now{};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
	return (double)now.tv_sec * 1e3 + (double)now.tv_nsec * 1e-6;
}
} // namespace

// The look at the end of a song of 4 MB, many times a real one's size. The load reads the file in pieces of 32 KB with
// nothing between; the look reads 3 KB at most, so it holds the audio up less than one of those.
TEST(CutSong, TheLookAtALongSongIsShort) {
	if (!card) {
		return;
	}
	std::string text = wholeSong();
	text.insert(text.find("<instruments>"), "<!-- " + std::string(4 << 20, 'A') + " -->\n");
	put(kNext, text);
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, kNext, FA_READ));
	double worst = 0;
	double worstWall = 0;
	for (int i = 0; i < 20; i++) {
		auto const before = std::chrono::steady_clock::now();
		double const cpuBefore = cpuMilliseconds();
		CHECK_FALSE(hosted::cutOff(file));
		worst = std::max(worst, cpuMilliseconds() - cpuBefore);
		worstWall = std::max(
		    worstWall, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count());
		CHECK_EQUAL(0, f_tell(&file));
	}
	static char piece[32768];
	UINT got = 0;
	auto const before = std::chrono::steady_clock::now();
	CHECK_EQUAL(FR_OK, f_read(&file, piece, sizeof piece, &got));
	double const read = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
	f_close(&file);
	printf("the look at a song of 4 MB: %.3f ms of processor time at most (%.3f ms by the wall clock); one piece of the "
	       "load: %.3f ms\n",
	       worst, worstWall, read);
	CHECK(worst < 20);
}
