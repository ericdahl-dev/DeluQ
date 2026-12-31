// The export from the Push (../firmware/export_command_engine.h; docs/ux/push-export-page.md), on a song in the running engine:
// the Push's own messages open the page, start an export, cancel it and close the page, through the command path. The exporter is
// a stand-in, a shell script that makes its folder as deluq-bounce does (../firmware/export_job_tests.cpp) and keeps the song's
// file it was given. The exporter itself: export_real_tests.cpp in ../bounce.
#include "sampled_song.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "export_command.h"
#include "export_command_engine.h"
#include "host_audio.h"
#include "host_main.h"
#include "load_question.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "playback/playback_handler.h"
#include "push_on_link.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <unistd.h>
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
		limits.freeBytes = [](std::string const&) { return 1'000'000'000; };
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

// Without an exporter the page has no way in: New and Record do what they do.
TEST(ExportCommand, WithoutAnExporterTheWayInDoesNothing) {
	if (!card) {
		return;
	}
	button(kNew, true);
	tap(kRecord);
	button(kNew, false);
	until([] { return false; }, 300ms);
	CHECK(!page().isOpen());
}
