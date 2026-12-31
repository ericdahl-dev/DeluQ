// The export from the Push (../firmware/export_command_engine.h; docs/ux/push-export-page.md), on a song in the running engine:
// the Push's own messages open the page, start an export, cancel it and close the page, through the command path. The exporter is
// a stand-in, a shell script that makes its folder as deluq-bounce does (../firmware/export_job_tests.cpp) and keeps the song's
// file it was given. The exporter itself: export_real_tests.cpp in ../bounce.
#include "sampled_song.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "export_command.h"
#include "export_command_engine.h"
#include "gui/context_menu/stem_export/done_stem_export.h"
#include "gui/views/session_view.h"
#include "host_audio.h"
#include "host_main.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_engine.h"
#include "load_question.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "playback/playback_handler.h"
#include "processing/stem_export/stem_export.h"
#include "util/misc.h"
#include "push_on_link.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <thread>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

using namespace sampled_song;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {
/// As deluq-bounce: a hidden folder, held and marked until it is whole. It keeps the song's file and its own arguments.
constexpr char const* kBegin = R"(#!/bin/sh
echo "$*" >> "$(dirname "$0")/arguments"
while [ $# -gt 0 ]; do case $1 in --tracks) out=$2 ;; --temp) temp=$2 ;; --song-file) song=$2 ;; esac; shift; done
hidden=$(dirname "$out")/.$(basename "$out").deluq-tracks
trap 'rm -rf "$hidden"; echo "export failed ENDED"; exit 1' TERM
echo "export progress SONG 0 0 0 0"
mkdir "$hidden" && exec 9< "$hidden" && flock -n 9 && : > "$hidden/.unfinished" || exit 1
cp "$song" "$hidden/SONG.XML" || exit 1
echo RIFF > "$hidden/01 BASS.WAV"
)";
constexpr char const* kFinish = R"(
echo "export progress SET 0 0 0 0"
mv "$hidden" "$out" && rm "$out/.unfinished"
)";
constexpr char const* kWait = "\nwhile :; do sleep 0.02 9<&-; done\n";

constexpr uint8_t kNew = 87, kRecord = 86, kPlay = 85, kUndo = 119, kFirstLower = 20;

/// Removes the files in this folder of the test's card and below it, and the folder: how many files.
int removed(std::string const& folder) {
	int files = 0;
	std::vector<std::pair<std::string, bool>> all;
	DIR dir;
	FILINFO info;
	if (f_opendir(&dir, folder.c_str()) != FR_OK) {
		return 0;
	}
	while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0) {
		all.emplace_back(folder + "/" + info.fname, (info.fattrib & AM_DIR) != 0);
	}
	f_closedir(&dir);
	for (auto const& [path, isFolder] : all) {
		files += isFolder ? removed(path) : f_unlink(path.c_str()) == FR_OK;
	}
	f_unlink(folder.c_str());
	return files;
}
InstrumentClip& clip(int n) {
	return *static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(n));
}
std::string textOf(fs::path const& file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}
} // namespace

TEST_GROUP(ExportCommand) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	fs::path root, exports;
	std::unique_ptr<PushOnLink> push;
	export_command::Said said;
	uint32_t seen = 0;
	std::atomic<uint64_t> free{1'000'000'000}; ///< On the share's disk
	std::atomic<bool> diskWaits{false};        ///< Whoever asks for that waits: the job's thread
	std::vector<LearnedMIDI> learnedBefore;

	void setup() override {
		if (!card) {
			return;
		}
		char name[] = "/tmp/export-command-tests-XXXXXX";
		root = ::mkdtemp(name);
		exports = root / "share" / "EXPORTS";
		fs::create_directories(root / "temp");
		fs::create_directories(root / "share"); // the shared folder is there; EXPORTS in it is the job's to make
		command_path::install();
		loadSong(SongFile(120)
		             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}, {192, 96}}))
		             .synth("type=\"sine\"", "", SongFile::row(64, {{96, 96}})));
		host_main::run(0.1);
		CHECK(host_audio::start("null"));
		host_main::run(0.05);
		push = std::make_unique<PushOnLink>();
	}
	void teardown() override {
		if (!card) {
			return;
		}
		diskWaits = false;
		for (size_t i = 0; i < learnedBefore.size(); i++) {
			midiEngine.globalMIDICommands[i] = learnedBefore[i];
		}
		export_command::shutDown();
		push.reset();
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
		host_audio::stop();
		command_path::uninstall();
		fs::remove_all(root);
	}
	void with(std::string const& script) {
		std::ofstream(root / "exporter") << script;
		fs::permissions(root / "exporter", fs::perms::owner_all);
		export_job::Limits limits;
		limits.look = 5ms;
		limits.roomEvery = 10ms;
		limits.freeBytes = [this](std::string const&) {
			while (diskWaits) {
				std::this_thread::sleep_for(1ms);
			}
			return free.load();
		};
		export_command::configure({.places = {.exporter = (root / "exporter").string(),
		                                      .card = std::getenv("HEADLESS_CARD"),
		                                      .exports = exports.string(),
		                                      .temp = (root / "temp").string()},
		                           .limits = limits,
		                           .songs = (root / "songs").string()});
	}
	/// The firmware and the Push's session run until this is so.
	bool until(std::function<bool()> const& so, std::chrono::milliseconds within = 10s) {
		for (auto const start = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - start < within;) {
			host_main::run(0.01);
			push->pump();
			export_command::look(said, seen);
			if (so()) {
				return true;
			}
		}
		return false;
	}
	void button(uint8_t cc, bool on) { push->fromPush({0xB0, cc, uint8_t(on ? 127 : 0)}); }
	void tap(uint8_t cc) {
		button(cc, true);
		button(cc, false);
	}
	surface::export_page::ExportPage const& page() { return push->core().exportPage(); }
	std::string key(int n) {
		auto const keys = page().page().keys;
		return keys[size_t(n)] ? keys[size_t(n)]->words : "";
	}
	/// New held and Record pressed, and the page says what its first key does.
	void openThePage(char const* firstKey) {
		CHECK(until([&] { return said.can; })); // and the Push's session has seen that there is an exporter
		button(kNew, true);
		tap(kRecord);
		button(kNew, false);
		if (!until([&] { return page().isOpen() && said.open && key(0) == firstKey; })) {
			FAIL(("the page: open " + std::to_string(page().isOpen()) + ", in the engine " + std::to_string(said.open) + ", choices "
			      + std::to_string(said.song.choices.size()) + ", first key \"" + key(0) + "\", title \"" + page().page().title + "\"")
			         .c_str());
		}
		until([] { return false; }, 450ms); // its keys take no press for 0.4 s after their words changed
	}
	std::vector<std::string> inExports() {
		std::vector<std::string> names;
		std::error_code error;
		for (fs::directory_iterator entry(exports, error), end; !error && entry != end; entry.increment(error)) {
			names.push_back(entry->path().filename());
		}
		return names;
	}
	void play() {
		playbackHandler.playButtonPressed(0);
		host_main::run(0.05);
		CHECK(playbackHandler.isEitherClockActive());
	}
	/// This note, on the DIN port's first channel, is learned to the command.
	void learn(GlobalMIDICommand command, int note) {
		if (learnedBefore.empty()) {
			learnedBefore.assign(std::begin(midiEngine.globalMIDICommands), std::end(midiEngine.globalMIDICommands));
		}
		LearnedMIDI& learned = midiEngine.globalMIDICommands[util::to_underlying(command)];
		learned.cable = &MIDIDeviceManager::dinMIDIPorts;
		learned.channelOrZone = 0;
		learned.noteOrCC = uint8_t(note);
	}
	static void midiNote(int note) {
		bool thru = false;
		playbackHandler.noteMessageReceived(MIDIDeviceManager::dinMIDIPorts, true, 0, note, 100, &thru);
		playbackHandler.noteMessageReceived(MIDIDeviceManager::dinMIDIPorts, false, 0, note, 64, &thru);
	}
	bool songsLeft() {
		std::error_code error;
		return fs::exists(root / "songs") && !fs::is_empty(root / "songs", error);
	}
	void sendStart(bool stopsTheSong) {
		export_command::look(said, seen);
		push->panel().command(command_path::ExportPage{.what = command_path::ExportPage::What::start,
		                                               .tracks = uint8_t(said.song.choices.at(0).tracks),
		                                               .stopsTheSong = stopsTheSong});
	}
};

// The whole way: the two buttons open the page, its first key starts the export, the finished folder is in the share's EXPORTS,
// and the song in it is the song as it was at that moment, with the work that was never saved.
TEST(ExportCommand, NewAndRecordThenExportLeaveTheFinishedFolderInTheShare) {
	if (!card) {
		return;
	}
	with(std::string(kBegin) + kFinish);
	clip(0).noteRows.getElement(0)->notes.getElement(1)->setLength(48); // work that isn't saved
	CHECK(load_question::changed().work);
	Action* const undoBefore = actionLogger.firstAction[BEFORE];
	openThePage("EXPORT");
	POINTERS_EQUAL(nullptr, getCurrentUI() == getRootUI() ? nullptr : getCurrentUI());
	tap(kFirstLower);
	CHECK(until([&] { return said.job.phase == export_job::Phase::done; }));
	CHECK(until([&] { return page().page().title.find("IS EXPORTED") != std::string::npos; }));
	auto const folders = inExports();
	LONGS_EQUAL(1, folders.size());
	CHECK(folders[0].starts_with("DELUQTST-"));
	std::string const exported = textOf(exports / folders[0] / "SONG.XML");
	// Its arguments: the card, the choice, the song's file
	std::string const arguments = textOf(root / "arguments");
	STRCMP_CONTAINS("--of song-view", arguments.c_str());
	STRCMP_CONTAINS((std::string("--card ") + std::getenv("HEADLESS_CARD")).c_str(), arguments.c_str());
	// The song is as it was: not saved, its undo history its own, stopped, and the file aside is gone
	CHECK(load_question::changed().work);
	POINTERS_EQUAL(undoBefore, actionLogger.firstAction[BEFORE]);
	CHECK(!playbackHandler.isEitherClockActive());
	CHECK(until([&] { return !fs::exists(root / "songs") || fs::is_empty(root / "songs"); }));
	// And what was exported is what a save writes now, the unsaved note's length in it
	STRCMP_EQUAL(saveOnly().c_str(), exported.c_str());
	// CLOSE, by its key, once its keys take a press again
	until([] { return false; }, 450ms);
	tap(kFirstLower + 7);
	CHECK(until([&] { return !page().isOpen() && !said.open; }));
}

// A press means what the display said: a start that didn't say it stops the song starts nothing while the song plays, the song
// plays on, and the page is told, so that it doesn't wait for an export that never comes.
TEST(ExportCommand, AStartThatDidntSayStopStartsNothingWhileTheSongPlays) {
	if (!card) {
		return;
	}
	with(std::string(kBegin) + kFinish);
	openThePage("EXPORT");
	play();
	sendStart(false);
	uint32_t const refused = said.refused;
	CHECK(until([&] { return said.refused == refused + 1; }));
	CHECK(playbackHandler.isEitherClockActive());
	CHECK(said.job.phase == export_job::Phase::idle);
	CHECK(inExports().empty());
	CHECK(!page().working());
}

// The key that says STOP AND EXPORT stops the song as Play does, and exports.
TEST(ExportCommand, StopAndExportStopsTheSongAndExports) {
	if (!card) {
		return;
	}
	with(std::string(kBegin) + kFinish);
	play();
	openThePage("STOP AND EXPORT");
	// Master's press is on CLOSE while the song plays; the key itself is pressed. Master was moved to it by nobody
	button(kFirstLower, true);
	button(kFirstLower, false);
	CHECK(until([&] { return said.job.phase == export_job::Phase::done; }));
	CHECK(!playbackHandler.isEitherClockActive());
	LONGS_EQUAL(1, inExports().size());
}

// Every start that yields no export is counted for the page: with recording on nothing starts, though the key was pressed
// before the engine could say so.
TEST(ExportCommand, NothingStartsWhileRecordingIsOn) {
	if (!card) {
		return;
	}
	with(std::string(kBegin) + kFinish);
	openThePage("EXPORT");
	playbackHandler.recording = RecordingMode::NORMAL;
	sendStart(false);
	uint32_t const refused = said.refused;
	CHECK(until([&] { return said.refused == refused + 1; }));
	CHECK(inExports().empty());
	// And the page has no export key then
	CHECK(until([&] { return key(0).empty(); }));
}

// While it works the Push is held: Play, Undo and New with Record do nothing, MIDI Start doesn't start the song, and CANCEL
// leaves nothing.
TEST(ExportCommand, WhileItWorksOnlyCancelWorksAndACancelLeavesNothing) {
	if (!card) {
		return;
	}
	with(std::string(kBegin) + kWait);
	openThePage("EXPORT");
	tap(kFirstLower);
	CHECK(until([&] { return said.job.phase == export_job::Phase::working && inExports().size() == 1 && page().working(); }));
	CHECK(export_command::holdsTheSong.load());
	tap(kPlay);
	tap(kUndo);
	playbackHandler.startMessageReceived(); // MIDI Start
	until([] { return false; }, 300ms);
	CHECK(!playbackHandler.isEitherClockActive());
	CHECK(page().working());
	until([] { return false; }, 200ms); // past the keys' 0.4 s
	tap(kFirstLower + 7); // CANCEL
	CHECK(until([&] { return said.job.phase == export_job::Phase::canceled; }));
	CHECK(inExports().empty());
	CHECK(until([&] { return key(0) == "EXPORT" && !export_command::holdsTheSong.load(); }));
}

// An engine that stops cancels its export first: nothing that looks finished is left, and nothing half-made.
TEST(ExportCommand, AnEngineThatStopsCancelsItsExportFirst) {
	if (!card) {
		return;
	}
	with(std::string(kBegin) + kWait);
	openThePage("EXPORT");
	tap(kFirstLower);
	CHECK(until([&] { return said.job.phase == export_job::Phase::working && inExports().size() == 1; }));
	export_command::shutDown();
	CHECK(inExports().empty());
}

// The same with the exporter itself, deluq-bounce, a process beside the engine that plays: it takes the song's file the engine
// wrote aside and the card's image as it is, and its folder has the two tracks' files, the clips' loops and the set.
TEST(ExportCommand, TheExporterItselfExportsTheSongAsItIs) {
	if (!card) {
		return;
	}
	export_command::configure({.places = {.exporter = DELUQ_BOUNCE,
	                                      .card = std::getenv("HEADLESS_CARD"),
	                                      .exports = exports.string(),
	                                      .temp = (root / "temp").string()},
	                           .songs = (root / "songs").string()});
	openThePage("EXPORT");
	tap(kFirstLower);
	CHECK(until([&] { return said.job.phase == export_job::Phase::working; }));
	double most = 0;
	CHECK(until(
	    [&] {
		    CHECK(said.job.done >= most);
		    most = said.job.done;
		    return said.job.phase != export_job::Phase::working;
	    },
	    240s)); // an emulated exporter takes its time
	LONGS_EQUAL(int(export_job::Phase::done), int(said.job.phase));
	auto const folders = inExports();
	LONGS_EQUAL(1, folders.size());
	CHECK(folders[0].starts_with("DELUQTST-"));
	std::string names;
	for (auto const& entry : fs::recursive_directory_iterator(exports / folders[0])) {
		names += entry.path().lexically_relative(exports).string() + "\n";
	}
	if (said.job.trackFiles != 2) {
		FAIL(("the folder has:\n" + names + "first choice " + std::to_string(int(said.song.choices.at(0).tracks))).c_str());
	}
	LONGS_EQUAL(2, said.job.loopFiles);
	int wavs = 0, sets = 0;
	for (auto const& entry : fs::recursive_directory_iterator(exports / folders[0])) {
		wavs += entry.path().extension() == ".WAV" || entry.path().extension() == ".wav";
		sets += entry.path().extension() == ".als";
	}
	LONGS_EQUAL(4, wavs);
	LONGS_EQUAL(1, sets);
	CHECK(until([&] { return page().page().title.find("EXPORT") != std::string::npos && page().atTheEnd(); }));
}

// Without an exporter the page has no way in, and New and Record are the Deluge's SAVE and RECORD: in song view they start its own
// stem export. With one, they don't.
TEST(ExportCommand, NewAndRecordStartTheDelugesOwnExportOnlyWithoutAnExporter) {
	if (!card) {
		return;
	}
	host_main::run(0.1);
	changeRootUI(&sessionView);
	bool const toSilence = std::exchange(stemExport.exportToSilence, false); // short files
	auto const ownExportRan = [] { return getCurrentUI() == &deluge::gui::context_menu::doneStemExport; }; // its menu at the end
	auto const newAndRecord = [&] {
		button(kNew, true);
		until([] { return false; }, 50ms);
		tap(kRecord);
		until(ownExportRan, 700ms); // New isn't let go as a tap
		button(kNew, false);
	};
	with(std::string(kBegin) + kFinish);
	CHECK(until([&] { return said.can; }));
	newAndRecord();
	CHECK(until([&] { return page().isOpen(); }));
	CHECK(!ownExportRan());
	tap(kFirstLower + 7); // CLOSE
	CHECK(until([&] { return !page().isOpen() && !said.open; }));
	export_command::shutDown();
	CHECK(until([&] { return !said.can; }));
	newAndRecord();
	CHECK(until(ownExportRan, 60s));
	CHECK(!page().isOpen());
	getCurrentUI()->close();
	stemExport.exportToSilence = toSilence;
	CHECK(removed("SAMPLES/EXPORTS/DELUQTST") > 0); // the card is small, and other tests need its room
}

// Names with quotes in them, wherever a song has a name of the player's own: the song written aside is the file that a save
// writes, to the byte (engine patch 0147), and so it reads back whole.
TEST(ExportCommand, OddNamesAreWrittenAsideAsASaveWritesThem) {
	if (!card) {
		return;
	}
	std::string drums, rows;
	for (char const* const drum : {R"('12" Tom')", R"("Tom's")", "\"PLAIN\""}) {
		std::string const n = std::to_string(std::count(rows.begin(), rows.end(), '#'));
		drums += std::string("<sound name=") + drum
		         + " polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
		           "<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
		rows += "<noteRow drumIndex=\"" + n + "\" noteData=\"0x00000000000000606414\">\n<soundParams oscAVolume=\"0x7FFFFFFF\" "
		        "volume=\"0x4CCCCCA8\">\n<envelope1 sustain=\"0x7FFFFFFF\" />\n</soundParams>\n</noteRow>\n#";
	}
	std::erase(rows, '#');
	loadSong(SongFile(120)
	             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}}))
	             .track("<kit presetName='\"BIG\" KIT' presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                        + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n",
	                    "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName='\"BIG\" KIT' "
	                    "instrumentPresetFolder=\"KITS\" isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" "
	                    "affectEntire=\"0\">\n<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	                        + rows + "</noteRows>\n</instrumentClip>\n")
	             .audioClip("", 0, 0, 384));
	LONGS_EQUAL(3, currentSong->sessionClips.getNumElements());
	for (char const* const name : {"MY \"BASS\"", "\"", "Tom's 12\" kick", "Tom's", "a <b> &amp; \\ c\xC3\xA9", "\"'\"'"}) {
		for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
			if (output->type != OutputType::KIT) {
				output->name.set(name);
			}
		}
		for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
			currentSong->sessionClips.getClipAtIndex(i)->name.set(name);
		}
		std::string const aside = export_command::songAsItIs();
		STRCMP_EQUAL_TEXT(saveOnly().c_str(), aside.c_str(), name);
		STRCMP_CONTAINS_TEXT("name='12\" Tom'", aside.c_str(), name);
	}
}

// From the start asked for to the run's end the song is held, however long the job's thread takes to begin and however soon it
// fails, and then the song's file goes.
TEST(ExportCommand, TheSongIsHeldAndItsFileKeptUntilThatRunIsOver) {
	if (!card) {
		return;
	}
	with(std::string(kBegin) + kWait);
	openThePage("EXPORT");
	diskWaits = true;
	until([] { return false; }, 50ms); // the job's thread is asking its disk for the free room by now, and waits
	sendStart(false);
	CHECK(until([&] { return export_command::holdsTheSong.load(); }));
	CHECK(until([&] { return songsLeft(); }));
	for (int i = 0; i < 20; i++) {
		until([] { return false; }, 10ms);
		CHECK(export_command::holdsTheSong.load());
	}
	playbackHandler.startMessageReceived();
	CHECK(!playbackHandler.isEitherClockActive());
	sendStart(false); // and there is no second one meanwhile
	uint32_t const refused = said.refused;
	CHECK(until([&] { return said.refused == refused + 1; }));
	free = 1; // it fails as it begins, between two looks of the engine's
	diskWaits = false;
	std::this_thread::sleep_for(50ms);
	CHECK(until([&] { return said.job.phase == export_job::Phase::failed; }));
	CHECK(said.job.why == export_job::Why::full);
	CHECK(until([&] { return !export_command::holdsTheSong.load() && !songsLeft(); }));
}

// What a power cut left of a song's file goes as the engine starts.
TEST(ExportCommand, ASongsFileThatWasLeftGoesAsTheEngineStarts) {
	if (!card) {
		return;
	}
	fs::create_directory(root / "songs");
	std::ofstream(root / "songs" / "NIGHT BUS-20261231-143005.XML") << "<song";
	with(std::string(kBegin) + kFinish);
	CHECK(until([&] { return !songsLeft(); }));
}

// The commands a player has learned to notes, CCs or program changes, which would start, record or change the song: none does
// anything while an export has it stopped. Any other note plays, and afterwards they work again.
TEST(ExportCommand, LearnedCommandsDontStartTheSongUnderAnExport) {
	if (!card) {
		return;
	}
	using enum GlobalMIDICommand;
	std::vector<GlobalMIDICommand> const held{PLAY, PLAYBACK_RESTART, RECORD, LOOP, LOOP_CONTINUOUS_LAYERING, UNDO, REDO, NEXT_SONG};
	for (size_t i = 0; i < held.size(); i++) {
		learn(held[i], 100 + int(i));
	}
	learn(FILL, 99);
	with(std::string(kBegin) + kWait);
	openThePage("EXPORT");
	tap(kFirstLower);
	CHECK(until([&] { return said.job.phase == export_job::Phase::working; }));
	std::string const song = currentSong->name.get();
	for (size_t i = 0; i < held.size(); i++) {
		midiNote(100 + int(i));
		until([] { return false; }, 20ms);
		CHECK_TEXT(!playbackHandler.isEitherClockActive(), std::to_string(i).c_str());
		CHECK_TEXT(playbackHandler.recording == RecordingMode::OFF, std::to_string(i).c_str());
	}
	STRCMP_EQUAL(song.c_str(), currentSong->name.get());
	bool thru = false;
	playbackHandler.noteMessageReceived(MIDIDeviceManager::dinMIDIPorts, true, 0, 99, 100, &thru);
	CHECK(currentSong->isFillModeActive());
	playbackHandler.noteMessageReceived(MIDIDeviceManager::dinMIDIPorts, false, 0, 99, 64, &thru);
	CHECK(!currentSong->isFillModeActive());
	export_command::shutDown();
	midiNote(100);
	CHECK(playbackHandler.isEitherClockActive());
}
