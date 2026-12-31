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
#include "host_card.h"
#include "host_audio.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note_row.h"
#include "popup_text.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace sampled_song;

namespace {
constexpr char const* kPlays = "SONGS/ZZCUTA.XML"; ///< The last in the folder but one, and
constexpr char const* kNext = "SONGS/ZZCUTB.XML";  ///< the one after it
constexpr char const* kJson = "SONGS/ZZCUTC.Json";
constexpr int kMostTransfers = 200; ///< The look is 138 on a card of 512-byte clusters: the file's FAT, twice, to its tail.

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

TEST(CutSong, AJsonSongLoadsInAnyCase) {
	if (!card) {
		return;
	}
	for (char const* path : {"SONGS/SONG.JSON", "SONGS/song.json", "SONGS/SONG.jSoN"}) {
		put(path, R"({"song": {"firmwareVersion": "c1.4.0", "rootNote": 5, "swingAmount": 3}})");
		loadSong(path);
		CHECK_EQUAL_TEXT(FR_OK, f_unlink(path), path);
		CHECK_TEXT(currentSong->name.equalsCaseIrrespective("SONG"), path);
		CHECK_EQUAL_TEXT(5, currentSong->key.rootNote, path);
	}
}

TEST(CutSong, JsonInTheMiddleOfAnXmlNameDoesNotChooseTheReader) {
	if (!card) {
		return;
	}
	for (char const* path : {"SONGS/MY.JSON SONG.XML", "SONGS/MY.Json SONG.XML"}) {
		put(path, wholeSong());
		loadSong(path);
		CHECK_EQUAL_TEXT(FR_OK, f_unlink(path), path);
		CHECK_TEXT(currentSong->name.equalsCaseIrrespective("MY.JSON SONG"), path);
		CHECK_EQUAL_TEXT(6, notes(), path);
	}
}

// The browser lists songs in JSON too, which this firmware reads but doesn't write.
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

// The look at the end of a song of 4 MB, many times a real one's size. The load reads the file in pieces of 32 KB with
// nothing between; the look reads 3 KB at most, so it holds the audio up less than one of those. What it costs the audio is
// the work it does, so the test counts that work (what the look asks of the file, and what the file asks of the card), not
// the time it takes: a clock also counts whatever time the thread is not on a core (a busy runner, under qemu the emulator's
// own), which no length of the look in the engine has a part in. (A limit of 20 ms of wall time failed CI in 2 of 3 shuffled
// armhf runs under qemu; the one of the thread's processor time that replaced it was not shown to be what failed.)
TEST(CutSong, TheLookAtALongSongIsShort) {
	if (!card) {
		return;
	}
	std::string text = wholeSong();
	text.insert(text.find("<instruments>"), "<!-- " + std::string(4 << 20, 'A') + " -->\n");
	put(kNext, text);

	// What the look asks of the file: pieces of at most 1 KB, as many as the head, the blanks at the tail and its end take.
	size_t asked = 0;
	size_t reads = 0;
	CHECK_FALSE(hosted::cutOff(text.size(), [&](uint64_t offset, char* to, size_t size) {
		asked += size;
		reads++;
		memcpy(to, text.data() + offset, size);
		return true;
	}));
	CHECK(reads <= 3);
	CHECK(asked <= 3 * 1024);

	// What the file asks of the card: each transfer the firmware's thread makes, here counted, is a time the audio
	// waits on the card. The look seeks to the tail through the file's clusters (512 bytes each here, 8192 of them), so it
	// reads the FAT's sectors that lead there, not the file.
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, kNext, FA_READ));
	int transfers = 0;
	host_card::setBeforeOwnTransfer([&] { transfers++; });
	int most = 0;
	for (int i = 0; i < 20; i++) {
		transfers = 0;
		CHECK_FALSE(hosted::cutOff(file));
		most = std::max(most, transfers);
		CHECK_EQUAL(0, f_tell(&file));
	}
	host_card::setBeforeOwnTransfer(nullptr);
	f_close(&file);
	printf("the look at a song of 4 MB: asks for %zu bytes in %zu reads; %d transfers of the card at most\n", asked, reads,
	       most);
	CHECK(most <= kMostTransfers);
}
