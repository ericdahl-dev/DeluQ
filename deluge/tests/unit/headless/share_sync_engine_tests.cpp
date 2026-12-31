// The share sync in the engine (share_sync_engine.h, Dex xdxkitf0), on the firmware and the card image
// (HEADLESS_CARD): a save the engine makes shows up in the share; a share's SONGS/HEADLESS.XML is on the card before
// the instance loads it; a sync asked for from the Push 2 is refused while playing and otherwise copies, each with its
// popup. Each test has a temp share folder of its own, and puts back what it changed on the card.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "deluq_instance.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/ui.h"
#include "hid/display/display.h"
#include "host_main.h"
#include "model/sample/sample.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "popup_text.h"
#include "processing/sound/sound_instrument.h"
#include "sampled_song.h"
#include "share_sync.h"
#include "storage/audio/audio_file.h"
#include "storage/audio/sample_folder_index.h"
#include "share_sync_engine.h"
#include "share_sync_popup.h"
#include "share_sync_request.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <numeric>
#include <sstream>
#include <string>
#include <thread>

extern "C" {
#include "ff.h"
}

extern Song* currentSong;
namespace fs = std::filesystem;

namespace {
bool cardIn() {
	return std::getenv("HEADLESS_CARD") != nullptr;
}

std::string readCard(char const* path) {
	FIL file{};
	if (f_open(&file, path, FA_READ) != FR_OK) {
		return "";
	}
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	f_read(&file, text.data(), text.size(), &read);
	f_close(&file);
	return text;
}

void writeCard(char const* path, std::string const& text) {
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS));
	UINT written = 0;
	CHECK_EQUAL(FR_OK, f_write(&file, text.data(), text.size(), &written));
	f_close(&file);
}

std::string readFile(fs::path const& path) {
	std::ifstream in(path, std::ios::binary);
	std::stringstream all;
	all << in.rdbuf();
	return all.str();
}

void writeFile(fs::path const& path, std::string const& content) {
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << content;
	fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::seconds(60));
}

// The current song saved to path on the card, as the save-song UI writes it (more_sections_tests.cpp's).
void saveSongTo(char const* path) {
	f_unlink(path);
	CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n",
	                                            "\n</song>\n")
	      == Error::NONE);
}

/// Runs step() again and again until done() says so, or a minute passes. A copy into the share waits for the share's disk
/// to flush, which on a busy machine takes as long as it takes: what a test waits for is the sync's end, not a time.
template <typename Step, typename Done>
bool stepsUntil(Step step, Done done) {
	auto const giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(60);
	while (std::chrono::steady_clock::now() < giveUp) {
		step();
		if (done()) {
			return true;
		}
	}
	return false;
}

/// The engine's ticks between slices of the main loop, as the instance's housekeeping makes them, until done says so.
template <typename Done>
bool ticksUntil(Done done) {
	bool first = true;
	return stepsUntil(
	    [&first] {
		    if (!first) {
			    host_main::run(0.01);
		    }
		    first = false;
		    share_sync_engine::tick();
	    },
	    done);
}

std::string popupShown() {
	return popup_text::slot().read().text.data();
}
} // namespace

TEST_GROUP(ShareSyncEngine) {
	fs::path share;
	std::string headless; ///< The card's SONGS/HEADLESS.XML as it was
	void setup() override {
		bootOnce();
		char name[] = "/tmp/share-engine-XXXXXX";
		share = mkdtemp(name);
		if (cardIn()) {
			StorageManager::initSD();
			headless = readCard("SONGS/HEADLESS.XML");
		}
	}
	void teardown() override {
		share_sync_engine::configure({});
		if (cardIn()) {
			if (!headless.empty() && readCard("SONGS/HEADLESS.XML") != headless) {
				writeCard("SONGS/HEADLESS.XML", headless);
				deluq::loadCardSong();
			}
			f_unlink("SONGS/SHARE-SAVE.XML");
			f_unlink("SONGS/FROM-SHARE.XML");
		}
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		display->cancelPopup();
		fs::remove_all(share);
	}
	void configure() {
		share_sync_engine::configure({.shareRoot = share.string(), .quietSeconds = 0});
	}
};

// The engine saves a song, as the save-song UI does: once the card is quiet, it is in the share, as it is on the card.
TEST(ShareSyncEngine, AnEngineSaveShowsUpInTheShare) {
	if (!cardIn()) {
		return;
	}
	configure();
	saveSongTo("SONGS/SHARE-SAVE.XML");
	CHECK(share_sync_engine::savesWaiting());
	CHECK(ticksUntil([&] {
		return fs::exists(share / "SONGS/SHARE-SAVE.XML") && !share_sync_engine::busy()
		       && !share_sync_engine::savesWaiting();
	}));
	std::string const onCard = readCard("SONGS/SHARE-SAVE.XML");
	CHECK(onCard.find("<song") != std::string::npos);
	CHECK(readFile(share / "SONGS/SHARE-SAVE.XML") == onCard);
	// Only what was saved: an export is no whole sync.
	CHECK_FALSE(fs::exists(share / "SONGS/HEADLESS.XML"));
	// A success has no popup.
	CHECK(popupShown().find("share") == std::string::npos);
}

// So does a save in each of the other folders the firmware saves in or a file arrives in (zrpaae49).
TEST(ShareSyncEngine, APatternAMidiPresetADeviceDefinitionAndADx7BankShowUpInTheShare) {
	if (!cardIn()) {
		return;
	}
	configure();
	char const* const paths[] = {"PATTERNS/MELODIC/SHARE-SAVE.XML", "MIDI/SHARE-SAVE.XML",
	                             "MIDI_DEVICES/DEFINITION/SHARE-SAVE.XML", "DX7/SHARE-SAVE.SYX"};
	for (char const* folder : {"PATTERNS", "PATTERNS/MELODIC", "MIDI", "MIDI_DEVICES", "MIDI_DEVICES/DEFINITION", "DX7"}) {
		f_mkdir(folder);
	}
	for (char const* path : paths) {
		writeCard(path, path);
	}
	CHECK(share_sync_engine::savesWaiting());
	CHECK(ticksUntil([] { return !share_sync_engine::busy() && !share_sync_engine::savesWaiting(); }));
	for (char const* path : paths) {
		STRCMP_EQUAL(path, readFile(share / path).c_str());
		f_unlink(path);
	}
}

// A song is saved as the save-song UI saves it: under a temporary name, then renamed into place. Only its own name
// reaches the share.
TEST(ShareSyncEngine, ASaveRenamedIntoPlaceReachesTheShareUnderItsName) {
	if (!cardIn()) {
		return;
	}
	configure();
	saveSongTo("SONGS/SHARE-SAVE.TMP");
	f_unlink("SONGS/SHARE-SAVE.XML");
	CHECK_EQUAL(FR_OK, f_rename("SONGS/SHARE-SAVE.TMP", "SONGS/SHARE-SAVE.XML"));
	CHECK(ticksUntil([&] { return !share_sync_engine::savesWaiting() && !share_sync_engine::busy(); }));
	CHECK(fs::exists(share / "SONGS/SHARE-SAVE.XML"));
	CHECK_FALSE(fs::exists(share / "SONGS/SHARE-SAVE.TMP"));
	CHECK(readFile(share / "SONGS/SHARE-SAVE.XML") == readCard("SONGS/SHARE-SAVE.XML"));
}

// A sync that copied many files says each on a line of its own, and the journal takes its time: the audio routine runs
// between them.
TEST(ShareSyncEngine, ManyLinesOfTheLogLeaveTheAudioRoutineItsTurn) {
	if (!cardIn()) {
		return;
	}
	static int linesSinceAudio;
	int most = 0;
	int lines = 0;
	linesSinceAudio = 0;
	share_sync_engine::configure({.shareRoot = share.string(),
	                              .log =
	                                  [&](std::string const&) {
		                                  std::this_thread::sleep_for(std::chrono::microseconds(300));
		                                  lines++;
		                                  most = std::max(most, ++linesSinceAudio);
	                                  },
	                              .quietSeconds = 0});
	host_main::run(0.01); // the scheduler's tasks, if they aren't there yet
	for (int i = 0; i < 12; i++) {
		writeCard(("SONGS/MANY" + std::to_string(i) + ".XML").c_str(), "<song/>");
	}
	auto const hooks = host_main::audioRoutineHooks();
	host_main::setAudioRoutineHooks([] { linesSinceAudio = 0; }, nullptr);
	bool const done = ticksUntil([] { return !share_sync_engine::savesWaiting() && !share_sync_engine::busy(); });
	host_main::setAudioRoutineHooks(hooks.before, hooks.after);
	for (int i = 0; i < 12; i++) {
		f_unlink(("SONGS/MANY" + std::to_string(i) + ".XML").c_str());
	}
	share_sync_engine::configure({}); // its log is this test's
	CHECK(done);
	CHECK(lines >= 12);
	CHECK_EQUAL(1, most);
}

// With no share configured, a save is noted nowhere.
TEST(ShareSyncEngine, WithNoShareASaveIsNotNoted) {
	if (!cardIn()) {
		return;
	}
	saveSongTo("SONGS/SHARE-SAVE.XML");
	CHECK_FALSE(share_sync_engine::savesWaiting());
}

// The start-up sync runs before the card's song loads: a SONGS/HEADLESS.XML changed in the share is the song that loads.
TEST(ShareSyncEngine, TheSharesStartSongIsOnTheCardBeforeTheInstanceLoadsIt) {
	if (!cardIn() || headless.find("swingAmount=\"0\"") == std::string::npos) {
		return;
	}
	// The last sync knew the card's song as it is: only the share's changed since (a swing of 7).
	std::string changed = headless;
	changed.replace(changed.find("swingAmount=\"0\""), 15, "swingAmount=\"7\"");
	writeFile(share / "SONGS/HEADLESS.XML", changed);
	FILINFO info{};
	CHECK_EQUAL(FR_OK, f_stat("SONGS/HEADLESS.XML", &info));
	share_sync::Manifest manifest{.cardSerial = share_sync::cardSerial()};
	manifest.put({.path = "SONGS/HEADLESS.XML",
	              .hash = share_sync::hashMore(share_sync::kHashStart, headless.data(), headless.size()),
	              .shareSize = headless.size(),
	              .shareMtimeNs = 1,
	              .cardSize = info.fsize,
	              .cardFatTime = uint32_t(info.fdate) << 16 | info.ftime});
	std::ofstream(share / share_sync::kManifestName) << manifest.text();

	deluq::Instance instance({.soundCard = {.open = [](std::string&) { return true; },
	                                        .lost = [] { return false; },
	                                        .close = [] {}},
	                          .log = [](std::string const&) {},
	                          .share = share.string()});
	CHECK_EQUAL(7, currentSong->swingAmount);
	CHECK(readCard("SONGS/HEADLESS.XML") == changed);
	// The card's other files go into the share after the load, while it plays; then one popup says what happened.
	// One slice of the main loop at a time, so the popup is looked for as soon as it is up, before it can time out.
	CHECK(stepsUntil([&] { instance.run(0.001); }, [] { return popupShown().starts_with("Share: "); }));
	CHECK(instance.stop().songLoaded);
	CHECK(fs::exists(share / "SYNC-LOG.TXT"));
}

// A sync asked for while the song plays copies nothing, and says why.
TEST(ShareSyncEngine, ASyncAskedForWhilePlayingIsRefused) {
	if (!cardIn()) {
		return;
	}
	configure();
	writeFile(share / "SONGS/FROM-SHARE.XML", "<song/>");
	playbackHandler.setupPlaybackUsingInternalClock();
	share_sync_request::ask();
	share_sync_engine::tick();
	STRCMP_EQUAL(share_sync::kStopToSync, popupShown().c_str());
	CHECK_FALSE(share_sync_engine::busy());
	CHECK(readCard("SONGS/FROM-SHARE.XML").empty());
}

// Stopped, it syncs in steps between slices, "Syncing" while it does, then says what it did.
TEST(ShareSyncEngine, ASyncAskedForWhileStoppedCopiesAndSaysSo) {
	if (!cardIn()) {
		return;
	}
	configure();
	writeFile(share / "SONGS/FROM-SHARE.XML", "<song/>");
	share_sync_request::ask();
	share_sync_engine::tick();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	STRCMP_EQUAL("<song/>", readCard("SONGS/FROM-SHARE.XML").c_str());
	auto const& result = share_sync_engine::lastResult();
	CHECK(result.copied >= 1);
	STRCMP_EQUAL(share_sync::popupText(result).c_str(), popupShown().c_str());
	// A second ask finds nothing new.
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	STRCMP_EQUAL("Share: nothing new", popupShown().c_str());
}

// The song open is in use: a share file of the same name isn't copied over it.
TEST(ShareSyncEngine, TheOpenSongIsNotCopiedOver) {
	if (!cardIn()) {
		return;
	}
	CHECK(deluq::loadCardSong()); // the card's song open
	configure();
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); })); // the first sync: both sides known
	std::string const open = currentSong->getSongFullPath().get();
	STRCMP_EQUAL("SONGS/HEADLESS.XML", open.starts_with('/') ? open.c_str() + 1 : open.c_str());
	std::string const relative = open.starts_with('/') ? open.substr(1) : open;
	std::string const before = readCard(relative.c_str());
	writeFile(share / relative, "<song>changed in the share</song>");
	fs::last_write_time(share / relative, fs::file_time_type::clock::now() - std::chrono::seconds(30));
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	CHECK_EQUAL(1, share_sync_engine::lastResult().skippedInUse);
	CHECK(readCard(relative.c_str()) == before);
}

// A sample the open song plays from its own folder, where Collect Media puts it, is in use by where it is on the card, not
// only by the name the song has for it: the song streams from its clusters, which a copy over it would free.
TEST(ShareSyncEngine, ACollectedSampleTheOpenSongPlaysIsNotCopiedOver) {
	if (!cardIn()) {
		return;
	}
	using namespace sampled_song;
	constexpr char const* kCollected = "SONGS/DELUQTST/DELUQTST_COLLECTED.WAV"; // DELUQTST.XML's folder
	std::string const sample = putWav("COLLECTED", 0.5, sine(441));
	std::string const ours = readCard(sample.c_str());
	f_unlink(sample.c_str());
	f_mkdir("SONGS/DELUQTST");
	writeCard(kCollected, ours);
	loadSong(SongFile(120).synth("type=\"sample\" loopMode=\"2\" fileName=\"" + sample + "\"",
	                             "<zone startSamplePos=\"0\" endSamplePos=\"22050\" />\n", SongFile::row(60, {{0, 96}})));
	auto* const synth = static_cast<SoundInstrument*>(currentSong->sessionClips.getClipAtIndex(0)->output);
	auto* const loaded = synth->sources[0].ranges.getElement(0)->getAudioFileHolder()->audioFile;
	CHECK(loaded != nullptr);
	STRCMP_EQUAL(kCollected, loaded->loadedFromAlternatePath.get());
	configure();
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); })); // the first sync: both sides known
	writeFile(share / kCollected, "another sound"); // by its time a minute old
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	bool const kept = readCard(kCollected) == ours;
	unsigned const inUse = share_sync_engine::lastResult().skippedInUse;
	CHECK(deluq::loadCardSong());
	f_unlink(kCollected);
	f_unlink("SONGS/DELUQTST");
	CHECK(kept);
	CHECK_EQUAL(1, inUse);
}

// The song saved as usual, which puts the collected sample in SAMPLES too and has it by that name from then on: until the
// song is loaded again it still streams from the collected file.
TEST(ShareSyncEngine, ACollectedSampleStillStreamedAfterASaveIsNotCopiedOver) {
	if (!cardIn()) {
		return;
	}
	using namespace sampled_song;
	constexpr char const* kCollected = "SONGS/DELUQTST/DELUQTST_COLSAVED.WAV"; // DELUQTST.XML's folder
	std::string const sample = putWav("COLSAVED", 0.5, sine(441));
	std::string const ours = readCard(sample.c_str());
	f_unlink(sample.c_str());
	f_mkdir("SONGS/DELUQTST");
	writeCard(kCollected, ours);
	loadSong(SongFile(120).synth("type=\"sample\" loopMode=\"2\" fileName=\"" + sample + "\"",
	                             "<zone startSamplePos=\"0\" endSamplePos=\"22050\" />\n", SongFile::row(60, {{0, 96}})));
	auto* const synth = static_cast<SoundInstrument*>(currentSong->sessionClips.getClipAtIndex(0)->output);
	auto* const loaded = synth->sources[0].ranges.getElement(0)->getAudioFileHolder()->audioFile;
	CHECK(loaded != nullptr);
	STRCMP_EQUAL(kCollected, loaded->loadedFromAlternatePath.get());
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set("SHARE-SAVE");
	saveSongUI.collectingSamples = false;
	CHECK(saveSongUI.performSave(true));
	CHECK(readCard(sample.c_str()) == ours);
	configure();
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); })); // the first sync: both sides known
	writeFile(share / kCollected, "another sound"); // by its time a minute old
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	bool const kept = readCard(kCollected) == ours;
	unsigned const inUse = share_sync_engine::lastResult().skippedInUse;
	CHECK(deluq::loadCardSong());
	f_unlink(kCollected);
	f_unlink("SONGS/DELUQTST");
	f_unlink(sample.c_str());
	CHECK(kept);
	CHECK_EQUAL(1, inUse);
}

// A song with many samples of one folder has the engine remember where that folder's files are (sample_folder_index.h). One
// that no song has loaded yet is replaced through the share: the next song that has it plays the new one.
TEST(ShareSyncEngine, ASampleReplacedThroughTheShareIsTheOneTheNextSongLoads) {
	if (!cardIn()) {
		return;
	}
	using namespace sampled_song;
	auto const songOf = [](std::vector<std::string> const& samples) {
		SongFile song(120);
		for (std::string const& sample : samples) {
			song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + sample + "\"",
			           "<zone startSamplePos=\"0\" endSamplePos=\"4410\" />\n", SongFile::row(60, {{0, 96}}));
		}
		return song;
	};
	std::vector<std::string> folder;
	for (char const* name : {"INDEXA", "INDEXB", "INDEXC", "INDEXD"}) {
		folder.push_back(putWav(name, 0.1, sine(441)));
	}
	std::string const replaced = putWav("INDEXNEW", 0.1, sine(441));
	std::vector<uint8_t> const theirs = wavFile(0.3, sine(882));
	configure();
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); })); // the first sync: both sides known
	sampleFolderIndex.clear();
	loadSong(songOf(folder));
	writeFile(share / replaced, std::string(theirs.begin(), theirs.end()));
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	CHECK_EQUAL(theirs.size(), readCard(replaced.c_str()).size());
	loadSong(songOf({replaced}));
	auto* const synth = static_cast<SoundInstrument*>(currentSong->sessionClips.getClipAtIndex(0)->output);
	auto* const loaded = static_cast<Sample*>(synth->sources[0].ranges.getElement(0)->getAudioFileHolder()->audioFile);
	CHECK(loaded != nullptr);
	auto const length = loaded->lengthInSamples;
	CHECK(deluq::loadCardSong());
	for (std::string const& path : folder) {
		f_unlink(path.c_str());
	}
	f_unlink(replaced.c_str());
	CHECK_EQUAL(13230, length);
}

// A preset saved while the share's is being copied over it, at the same size and in FAT's same two seconds, so that only
// the engine's count of its writes tells the two apart: the save stays. An open preset needs no more than this: it is
// read whole when it loads, so nothing streams from the file it came from.
TEST(ShareSyncEngine, APresetSavedWhileTheSharesIsCopiedOverItStays) {
	if (!cardIn()) {
		return;
	}
	constexpr char const* kPreset = "SYNTHS/SHARE-SAVE.XML";
	std::string const before(40000, 'a');
	std::string const theirs(40000, 'c');
	std::string const saved(40000, 'S');
	auto const stampOf = [](char const* path) {
		FILINFO info{};
		return f_stat(path, &info) == FR_OK ? uint32_t(info.fdate) << 16 | info.ftime : 0u;
	};
	f_mkdir("SYNTHS");
	share_sync_engine::configure({.shareRoot = share.string(), .quietSeconds = 0, .stepSeconds = 0}); // a piece a tick
	writeCard(kPreset, before);
	writeFile(share / kPreset, theirs);
	fs::last_write_time(share / kPreset, fs::file_time_type::clock::now() + std::chrono::hours(1)); // the newer
	uint32_t const listed = stampOf(kPreset);
	share_sync_request::ask();
	CHECK(ticksUntil([] {
		FILINFO info{};
		return f_stat("SYNTHS/.deluq-sync.tmp", &info) == FR_OK && info.fsize > 0;
	}));
	writeCard(kPreset, saved);
	FILINFO same{}; // set, as two seconds can pass on a busy machine
	same.fdate = WORD(listed >> 16);
	same.ftime = WORD(listed);
	CHECK_EQUAL(FR_OK, f_utime(kPreset, &same));
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	CHECK(readCard(kPreset) == saved);
	f_unlink(kPreset);
}

// A computer writes the share's file as the engine saves the same song: the export is tried again until it is done.
TEST(ShareSyncEngine, AnExportThatFindsTheSharesFileBeingWrittenIsTriedAgain) {
	if (!cardIn()) {
		return;
	}
	constexpr char const* kPath = "SONGS/SHARE-SAVE.XML";
	writeFile(share / kPath, "<song a=\"0\"/>");
	std::ofstream computer(share / kPath, std::ios::binary | std::ios::app);
	share_sync_engine::configure({.shareRoot = share.string(), .quietSeconds = 0, .retrySeconds = 0.2});
	writeCard(kPath, "<song a=\"1\"/>");
	CHECK(ticksUntil([] { return share_sync_engine::lastResult().skippedBusy == 1 && !share_sync_engine::busy(); }));
	CHECK(share_sync_engine::savesWaiting());
	CHECK(popupShown().find("share") == std::string::npos);
	computer.close();
	CHECK(ticksUntil([] { return !share_sync_engine::savesWaiting() && !share_sync_engine::busy(); }));
	STRCMP_EQUAL("<song a=\"1\"/>", readFile(share / kPath).c_str());
	CHECK(popupShown().find("share") == std::string::npos);
}

// If it never is, the player is told, once, and the save waits for the next whole sync.
TEST(ShareSyncEngine, ASaveThatNeverReachesTheShareSaysSo) {
	if (!cardIn()) {
		return;
	}
	constexpr char const* kPath = "SONGS/SHARE-SAVE.XML";
	writeFile(share / kPath, "<song a=\"0\"/>");
	std::ofstream const computer(share / kPath, std::ios::binary | std::ios::app);
	std::vector<std::string> lines;
	share_sync_engine::configure({.shareRoot = share.string(), .log = [&](std::string const& line) { lines.push_back(line); },
	                              .quietSeconds = 0, .retrySeconds = 0.01});
	writeCard(kPath, "<song a=\"1\"/>");
	CHECK(ticksUntil([] { return !share_sync_engine::savesWaiting() && !share_sync_engine::busy(); }));
	STRCMP_EQUAL(share_sync::kNotExported, popupShown().c_str());
	CHECK_EQUAL(share_sync_engine::kRetries + 1, lines.size());
}

// The reason changes between two tries: what never can be copied, or is the computer's newer version by then, is told too.
TEST(ShareSyncEngine, ATryThatFailsForAnotherReasonSaysSo) {
	if (!cardIn()) {
		return;
	}
	constexpr char const* kPath = "SONGS/SHARE-SAVE.XML";
	for (bool const clash : {true, false}) {
		display->cancelPopup();
		writeFile(share / kPath, "<song a=\"0\"/>");
		std::ofstream computer(share / kPath, std::ios::binary | std::ios::app);
		share_sync_engine::configure({.shareRoot = share.string(), .quietSeconds = 0, .retrySeconds = 0.2});
		writeCard(kPath, "<song a=\"1\"/>");
		CHECK(ticksUntil([] { return share_sync_engine::lastResult().skippedBusy == 1 && !share_sync_engine::busy(); }));
		CHECK(popupShown().find("share") == std::string::npos);
		computer.close();
		if (clash) {
			fs::create_directories(share / "Songs");
		}
		else {
			writeFile(share / kPath, "<song a=\"2\"/>");
			fs::last_write_time(share / kPath, fs::file_time_type::clock::now() + std::chrono::hours(1));
		}
		CHECK(ticksUntil([] { return !share_sync_engine::savesWaiting() && !share_sync_engine::busy(); }));
		STRCMP_EQUAL(share_sync::kNotExported, popupShown().c_str());
		fs::remove(share / "Songs");
		fs::remove_all(share / ".deluq-sync");
	}
}

// A save that waits for its next try, and is deleted from the card meanwhile: the share's older one is what will come back.
TEST(ShareSyncEngine, ASaveDeletedBeforeItsNextTrySaysSo) {
	if (!cardIn()) {
		return;
	}
	constexpr char const* kPath = "SONGS/SHARE-SAVE.XML";
	constexpr char const* kRenamed = "SONGS/FROM-SHARE.XML";
	for (bool const renamed : {false, true}) {
		display->cancelPopup();
		std::vector<std::string> lines;
		writeFile(share / kPath, "<song a=\"0\"/>");
		std::ofstream computer(share / kPath, std::ios::binary | std::ios::app);
		share_sync_engine::configure({.shareRoot = share.string(), .log = [&](std::string const& line) { lines.push_back(line); },
		                              .quietSeconds = 0, .retrySeconds = 0.2});
		writeCard(kPath, "<song a=\"1\"/>");
		CHECK(ticksUntil([] { return share_sync_engine::lastResult().skippedBusy == 1 && !share_sync_engine::busy(); }));
		computer.close();
		CHECK_EQUAL(FR_OK, renamed ? f_rename(kPath, kRenamed) : f_unlink(kPath));
		CHECK(ticksUntil([] { return !share_sync_engine::savesWaiting() && !share_sync_engine::busy(); }));
		std::string const all = std::accumulate(lines.begin(), lines.end(), std::string());
		if (renamed) { // it is there under its new name
			CHECK(popupShown().find("share") == std::string::npos);
			STRCMP_EQUAL("<song a=\"1\"/>", readFile(share / kRenamed).c_str());
		}
		else {
			STRCMP_EQUAL(share_sync::kNotExported, popupShown().c_str());
			CHECK(all.find("SONGS/SHARE-SAVE.XML: no longer on the card") != std::string::npos);
		}
	}
}

// Two folders of one name but for its case: nothing can be copied into either, and the player hears of it with the save.
TEST(ShareSyncEngine, ASaveWithTwoSongsFoldersInTheShareSaysSo) {
	if (!cardIn()) {
		return;
	}
	fs::create_directories(share / "SONGS");
	fs::create_directories(share / "Songs");
	configure();
	writeCard("SONGS/SHARE-SAVE.XML", "<song a=\"1\"/>");
	CHECK(ticksUntil([] { return !share_sync_engine::savesWaiting() && !share_sync_engine::busy(); }));
	STRCMP_EQUAL(share_sync::kNotExported, popupShown().c_str());
}

// Nothing in a share configured with no folder there: it says so.
TEST(ShareSyncEngine, ASyncAskedForWithNoShareFolderSaysSo) {
	if (!cardIn()) {
		return;
	}
	share_sync_engine::configure({.shareRoot = (share / "not-there").string()});
	share_sync_request::ask();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	STRCMP_EQUAL("No share folder", popupShown().c_str());
}

// Setup tapped alone on the Push 2: the combo's hint.
TEST(ShareSyncEngine, SetupTappedAloneShowsTheCombosHint) {
	share_sync_request::hint();
	share_sync_engine::tick();
	STRCMP_EQUAL(share_sync::kComboHint, popupShown().c_str());
}

// A save not yet exported when the engine stops is exported before it stops (S4).
TEST(ShareSyncEngine, ASaveWaitingWhenTheEngineStopsIsExported) {
	if (!cardIn()) {
		return;
	}
	deluq::Instance instance({.soundCard = {.open = [](std::string&) { return true; },
	                                        .lost = [] { return false; },
	                                        .close = [] {}},
	                          .log = [](std::string const&) {},
	                          .share = share.string()});
	saveSongTo("SONGS/SHARE-SAVE.XML");
	CHECK(share_sync_engine::savesWaiting());
	instance.stop();
	CHECK(fs::exists(share / "SONGS/SHARE-SAVE.XML"));
}

// The share hangs for good as the engine stops: the stop goes on without it, to save the take and the settings, and the
// save reaches the share at the next start.
TEST(ShareSyncEngine, AShareThatHangsDoesntKeepTheEngineFromStopping) {
	if (!cardIn()) {
		return;
	}
	// The share's one thread, held at a flush by a sync of another share.
	fs::create_directories(share / "other");
	std::promise<void> letGo;
	std::shared_future<void> const free = letGo.get_future().share();
	auto hung = std::make_unique<share_sync::Sync>(
	    share_sync::Options{.shareRoot = (share / "other").string(),
	                        .flushCardHere = [free] { return free.wait(), true; },
	                        .writeCard = false,
	                        .writeShare = false,
	                        .ownShareThread = true});
	CHECK_FALSE(hung->run(std::chrono::seconds(2), std::chrono::seconds(60)));
	std::string logged;
	share_sync_engine::configure({.shareRoot = share.string(),
	                              .log = [&logged](std::string const& line) { logged += line + "\n"; },
	                              .quietSeconds = 0,
	                              .stopCallSeconds = 0.2});
	saveSongTo("SONGS/SHARE-SAVE.XML");
	CHECK(share_sync_engine::savesWaiting());
	auto const from = std::chrono::steady_clock::now();
	share_sync_engine::finishWaiting();
	bool const soon = std::chrono::steady_clock::now() - from < std::chrono::seconds(20);
	letGo.set_value();
	hung.reset();
	CHECK(share_sync::Sync::waitForShare(std::chrono::seconds(60)));
	CHECK(soon);
	CHECK(logged.find("doesn't answer") != std::string::npos);
	CHECK_FALSE(share_sync_engine::busy());
	CHECK_FALSE(fs::exists(share / "SONGS/SHARE-SAVE.XML"));
	share_sync_engine::atStart();
	CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	CHECK(readFile(share / "SONGS/SHARE-SAVE.XML") == readCard("SONGS/SHARE-SAVE.XML"));
}

// A save lost to the export that should have followed it (the power went), of the same size and FAT time as the version the
// last sync left: the next start still brings it into the share (Dex h6ftq0l0).
TEST(ShareSyncEngine, ASaveThatLooksUnchangedReachesTheShareAtTheNextStart) {
	if (!cardIn()) {
		return;
	}
	char const* const path = "SONGS/SHARE-SAVE.XML";
	auto const start = [&] {
		configure();
		share_sync_engine::atStart();
		share_sync_engine::tick();
		CHECK(ticksUntil([] { return !share_sync_engine::busy(); }));
	};
	writeCard(path, "<song a=\"1\"/>");
	start();
	STRCMP_EQUAL("<song a=\"1\"/>", readFile(share / path).c_str());
	FILINFO before{};
	CHECK_EQUAL(FR_OK, f_stat(path, &before));
	CHECK_EQUAL(0, before.fattrib & AM_ARC);
	writeCard(path, "<song a=\"2\"/>");
	CHECK_EQUAL(FR_OK, f_utime(path, &before));
	start(); // the list of saves to export is gone, as after a power cut
	STRCMP_EQUAL("<song a=\"2\"/>", readFile(share / path).c_str());
}

// Only a file written and closed is a save: a read of it closed while it is open for writing isn't (S10).
TEST(ShareSyncEngine, AReadClosedWhileTheFileIsOpenForWritingIsNoSave) {
	if (!cardIn()) {
		return;
	}
	configure();
	FIL writing{};
	CHECK_EQUAL(FR_OK, f_open(&writing, "SONGS/SHARE-SAVE.XML", FA_WRITE | FA_CREATE_ALWAYS));
	FIL reading{};
	CHECK_EQUAL(FR_OK, f_open(&reading, "SONGS/SHARE-SAVE.XML", FA_READ));
	f_close(&reading);
	CHECK_FALSE(share_sync_engine::savesWaiting());
	UINT written = 0;
	f_write(&writing, "<song/>", 7, &written);
	f_close(&writing);
	CHECK(share_sync_engine::savesWaiting());
}
