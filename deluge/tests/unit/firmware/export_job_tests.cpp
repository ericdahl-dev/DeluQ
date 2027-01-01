// An export started from the instrument (export_job.h), with a stand-in for the exporter: a shell script that prints the
// exporter's lines (export_lines.h) and makes its folders as it does (export_files.h: hidden, held and marked until it is whole).
#include "CppUTest/TestHarness.h"
#include "export_files.h"
#include "export_job.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <sched.h>
#include <sys/file.h>
#include <thread>
#include <utility>
#include <vector>

using namespace export_job;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {
/// The stand-in's start: $out is the folder it is to make, $hidden what it writes until then.
constexpr char const* kBegin = R"(#!/bin/sh
echo "$*" >> "$(dirname "$0")/arguments"
while [ $# -gt 0 ]; do case $1 in --tracks) out=$2 ;; --temp) temp=$2 ;; --song-file) song=$2 ;; esac; shift; done
hidden=$(dirname "$out")/.$(basename "$out").deluq-tracks
trap 'rm -rf "$hidden"; echo "export failed ENDED"; exit 1' TERM
echo "export progress SONG 0 0 0 0"
echo copy > "$temp/card"
mkdir "$hidden" && exec 9< "$hidden" && flock -n 9 && : > "$hidden/.unfinished" || exit 1
mkdir "$hidden/Clips"
echo RIFF > "$hidden/01 BASS.WAV"
echo RIFF > "$hidden/02 LEAD.WAV"
)";
constexpr char const* kFinish = R"(
echo RIFF > "$hidden/Clips/01 BASS - SECTION 1.WAV"
echo set > "$hidden/SONG.als"
echo "export progress SET 0 0 0 0"
mv "$hidden" "$out" && rm "$out/.unfinished"
)";
constexpr char const* kWait = "\nwhile :; do sleep 0.02 9<&-; done\n";
} // namespace

TEST_GROUP(ExportJob) {
	fs::path root, exports;
	Limits limits;
	std::unique_ptr<ExportJob> job;
	State state;

	void setup() override {
		char name[] = "/tmp/export-job-tests-XXXXXX";
		root = ::mkdtemp(name);
		exports = root / "share" / "EXPORTS";
		fs::create_directories(exports);
		fs::create_directory(root / "temp");
		put(root / "card.img", "card");
		put(root / "SONG.XML", "<song/>");
		limits.look = 5ms;
		limits.roomEvery = 10ms;
		limits.freeBytes = [](std::string const&) { return 1'000'000'000; };
	}
	void teardown() override {
		job.reset();
		fs::remove_all(root);
	}
	static void put(fs::path const& file, std::string const& text) { std::ofstream(file) << text; }
	static std::string textOf(fs::path const& file) {
		std::ifstream in(file);
		return {std::istreambuf_iterator<char>(in), {}};
	}
	ExportJob& with(std::string const& script) {
		put(root / "exporter", script);
		fs::permissions(root / "exporter", fs::perms::owner_all);
		job = std::make_unique<ExportJob>(
		    Places{.exporter = root / "exporter", .card = root / "card.img", .exports = exports, .temp = root / "temp"}, limits);
		return *job;
	}
	Order order() { return {.song = "NIGHT BUS", .songFile = root / "SONG.XML", .stamp = "20261231-143005", .tracksSeconds = 100, .loopsSeconds = 100}; }
	/// Looks until this is so.
	bool until(std::function<bool()> const& so) {
		for (auto const start = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - start < 10s;) {
			job->look(state);
			if (so()) {
				return true;
			}
			std::this_thread::sleep_for(1ms);
		}
		return false;
	}
	bool untilIn(Phase phase) {
		return until([&] { return state.phase == phase; });
	}
	std::vector<std::string> inExports() {
		std::vector<std::string> names;
		for (auto const& entry : fs::directory_iterator(exports)) {
			names.push_back(entry.path().filename());
		}
		return names;
	}
	/// Of a thread of this process: the processors it may run on.
	static std::string coresOf(std::string const& task) {
		std::istringstream status(textOf("/proc/self/task/" + task + "/status"));
		for (std::string line; std::getline(status, line);) {
			if (line.starts_with("Cpus_allowed_list:")) {
				return line.substr(line.find_last_of(" \t") + 1);
			}
		}
		return "";
	}
	static std::vector<std::string> threads() {
		std::vector<std::string> all;
		for (auto const& entry : fs::directory_iterator("/proc/self/task")) {
			all.push_back(entry.path().filename());
		}
		return all;
	}
	void leavesNothing() {
		CHECK(fs::is_empty(exports));
		CHECK(fs::is_empty(root / "temp"));
	}
};

TEST(ExportJob, AFinishedExportIsInAFolderOfItsOwnByNameAndTime) {
	with(std::string(kBegin) + kFinish);
	CHECK(job->start(order()));
	CHECK(untilIn(Phase::done));
	STRCMP_EQUAL("NIGHT BUS-20261231-143005", state.folder.c_str());
	LONGS_EQUAL(2, state.trackFiles);
	LONGS_EQUAL(1, state.loopFiles);
	LONGS_EQUAL(3 * 5 + 4, state.bytes);
	CHECK(state.check.empty());
	CHECK((inExports() == std::vector<std::string>{"NIGHT BUS-20261231-143005"}));
	CHECK(fs::is_empty(root / "temp"));
	std::string const arguments = textOf(root / "arguments");
	CHECK(arguments.find("--card " + (root / "card.img").string() + " --song-file " + (root / "SONG.XML").string()) != std::string::npos);
	CHECK(arguments.find("--clips --of arrangement --progress") != std::string::npos);
}

TEST(ExportJob, TheTracksAreOfWhatIsChosen) {
	for (auto const& [of, says] : std::vector<std::pair<Of, std::string>>{{Of::arrangement, "arrangement"}, {Of::songView, "song-view"}, {Of::nothing, "nothing"}}) {
		with(std::string(kBegin) + kFinish);
		state = {};
		Order wanted = order();
		wanted.tracksOf = of;
		job->start(wanted);
		CHECK(untilIn(Phase::done));
		std::string const arguments = textOf(root / "arguments");
		CHECK_TEXT(arguments.find("--of " + says + " ") != std::string::npos, arguments.c_str());
	}
}

TEST(ExportJob, ASecondExportDoesntTouchTheFirst) {
	with(std::string(kBegin) + kFinish);
	job->start(order());
	CHECK(untilIn(Phase::done));
	put(exports / "NIGHT BUS-20261231-143005" / "MINE.TXT", "mine");
	state.phase = Phase::idle;
	CHECK(job->start(order())); // in the same second
	CHECK(until([&] { return state.phase == Phase::done && state.folder == "NIGHT BUS-20261231-143005-2"; }));
	STRCMP_EQUAL("mine", textOf(exports / "NIGHT BUS-20261231-143005" / "MINE.TXT").c_str());
	LONGS_EQUAL(2, inExports().size());
}

TEST(ExportJob, ALongNameLeavesTheTimeWholeAndEachExportHasANumber) {
	with(std::string(kBegin) + kFinish);
	Order wanted = order();
	wanted.song = std::string(120, 'A') + "/B";
	job->start(wanted);
	CHECK(untilIn(Phase::done));
	STRCMP_EQUAL((std::string(80, 'A') + "-20261231-143005").c_str(), state.folder.c_str());
	LONGS_EQUAL(1, state.run);
	wanted.song = "A/B";
	job->start(wanted);
	CHECK(until([&] { return state.run == 2 && state.phase == Phase::done; }));
	STRCMP_EQUAL("A_B-20261231-143005", state.folder.c_str());
}

TEST(ExportJob, WhatIsntRightIsListedByKind) {
	with(std::string(kBegin) + "echo 'export check CUTOFF 05 PAD'\necho 'export check SILENT 808 CLAP 3'\necho 'export check MISSING 03 LEAD'\n" + kFinish + "exit 1\n");
	job->start(order());
	CHECK(untilIn(Phase::done));
	CHECK((state.check == std::vector<Thing>{{Kind::missing, "03 LEAD"}, {Kind::silent, "808 CLAP 3"}, {Kind::cutOff, "05 PAD"}}));
}

// The WAVs are there, and the lists couldn't be written: the exporter keeps what there is, under a name that says so.
TEST(ExportJob, AnIncompleteExportIsDoneWithSomethingToCheck) {
	with(std::string(kBegin) + "echo 'export check MISSING CLIPS.JSON, REPORT.TXT'\nmv \"$hidden\" \"$out INCOMPLETE\" && rm \"$out INCOMPLETE/.unfinished\"\nexit 1\n");
	job->start(order());
	CHECK(untilIn(Phase::done));
	STRCMP_EQUAL("NIGHT BUS-20261231-143005 INCOMPLETE", state.folder.c_str());
	CHECK(state.incomplete);
	CHECK((state.check == std::vector<Thing>{{Kind::missing, "CLIPS.JSON, REPORT.TXT"}}));
	LONGS_EQUAL(2, state.trackFiles);
	// Even if it ends before it can say what.
	with(std::string(kBegin) + "mv \"$hidden\" \"$out INCOMPLETE\"\nkill -KILL $$\n");
	state = {};
	job->start(order());
	CHECK(untilIn(Phase::done));
	STRCMP_EQUAL("NIGHT BUS-20261231-143005-2 INCOMPLETE", state.folder.c_str()); // beside the first
	CHECK(state.incomplete);
	LONGS_EQUAL(1, state.check.size());
	CHECK_FALSE(fs::exists(exports / state.folder / ".unfinished"));
}

// 100 s of tracks and 100 s of loops were reckoned, 44,100 frames each.
TEST(ExportJob, TheProgressIsTheSoundRenderedOfAllAndNeverFalls) {
	with(std::string(kBegin) + "step() { echo \"export progress $1\"; while [ ! -e \"$(dirname \"$song\")/$2\" ]; do sleep 0.01 9<&-; done; }\n"
	     "step 'TRACKS 23 32 2205000 4410000' a\nstep 'LOOPS 1 4 0 13230000' b\nstep 'LOOPS 3 4 8820000 13230000' c\n" + kFinish);
	job->start(order());
	CHECK(until([&] { return state.at.step == Step::tracks; }));
	LONGS_EQUAL(23, state.at.at);
	LONGS_EQUAL(32, state.at.of);
	DOUBLES_EQUAL(0.25, state.done, 1e-9);
	put(root / "a", "");
	CHECK(until([&] { return state.at.step == Step::loops; }));
	DOUBLES_EQUAL(0.25, state.done, 1e-9); // the loops are three times as long as reckoned: 4,410,000 of 17,640,000 is no more
	put(root / "b", "");
	CHECK(until([&] { return state.at.at == 3; }));
	DOUBLES_EQUAL(0.75, state.done, 1e-9); // 13,230,000 of 17,640,000
	put(root / "c", "");
	CHECK(untilIn(Phase::done));
}

TEST(ExportJob, ACanceledExportLeavesNothing) {
	with(std::string(kBegin) + "echo 'export progress TRACKS 1 32 1 10'" + kWait);
	job->start(order());
	CHECK(until([&] { return state.at.step == Step::tracks; }));
	CHECK_FALSE(job->start(order())); // one at a time
	job->cancel();
	CHECK(untilIn(Phase::canceled));
	leavesNothing();
	CHECK(job->start(order())); // and the next can start
}

TEST(ExportJob, AnExporterThatDoesntHearIsKilledAndItsFolderRemoved) {
	limits.grace = 50ms;
	with(std::string(kBegin) + "trap '' TERM\necho 'export progress TRACKS 1 32 1 10'" + kWait);
	job->start(order());
	CHECK(until([&] { return state.at.step == Step::tracks; }));
	job->cancel();
	CHECK(untilIn(Phase::canceled));
	leavesNothing();
}

TEST(ExportJob, AnExportThatWouldTakeTheRoomThatStaysFreeIsEnded) {
	std::atomic<uint64_t> free{200'000'005}; // the reserve, the card's copy of 4 bytes, and one
	limits.freeBytes = [&](std::string const&) { return free.load(); };
	with(std::string(kBegin) + "echo 'export progress TRACKS 1 32 1 10'" + kWait);
	job->start(order());
	CHECK(until([&] { return state.at.step == Step::tracks; }));
	free = 200'000'000;
	CHECK(untilIn(Phase::failed));
	CHECK(state.why == Why::full);
	leavesNothing();
	state = {};
	job->start(order()); // it doesn't even begin
	CHECK(untilIn(Phase::failed));
	CHECK(state.why == Why::full);
	job.reset();
}

TEST(ExportJob, OneThatGivesNoSignOfLifeIsSaidToBeStillAndThenFails) {
	limits.still = 50ms;
	limits.dead = 400ms;
	with(std::string(kBegin) + "echo 'export progress TRACKS 1 32 1 10'" + kWait);
	job->start(order());
	CHECK(until([&] { return state.still; }));
	CHECK(state.phase == Phase::working);
	CHECK(untilIn(Phase::failed));
	CHECK(state.why == Why::ended);
	leavesNothing();
}

TEST(ExportJob, WhyItFailed) {
	struct {
		char const* end;
		Why why;
	} const cases[] = {{"rm -rf \"$hidden\"; echo 'export failed CARD'; exit 1", Why::card},
	                   {"rm -rf \"$hidden\"; echo 'export failed SHARE'; exit 1", Why::share},
	                   {"kill -SEGV $$", Why::ended}, // the hidden folder is still there
	                   {"rm -rf \"$hidden\"", Why::ended}};
	for (auto const& one : cases) {
		with(std::string(kBegin) + one.end + "\n");
		state = {};
		job->start(order());
		CHECK_TEXT(untilIn(Phase::failed), one.end);
		CHECK_TEXT(state.why == one.why, one.end);
		leavesNothing();
	}
	with(kBegin);
	fs::remove(root / "card.img");
	state = {};
	job->start(order());
	CHECK(untilIn(Phase::failed));
	CHECK(state.why == Why::card);
	fs::remove_all(root / "share");
	put(root / "share", "a file where the folder should be");
	state = {};
	job->start(order());
	CHECK(untilIn(Phase::failed));
	CHECK(state.why == Why::share);
}

TEST(ExportJob, NoRoomForTheCardsCopyIsNoMemory) {
	limits.freeBytes = [this](std::string const& folder) { return folder == (root / "temp").string() ? 3 : 1'000'000'000; };
	with(kBegin);
	job->start(order());
	CHECK(untilIn(Phase::failed));
	CHECK(state.why == Why::memory);
}

TEST(ExportJob, WhatAPowerCutLeftIsClearedAsTheEngineStartsAndNothingElse) {
	auto const make = [&](char const* name, char const* file) {
		fs::create_directory(exports / name);
		put(exports / name / file, "");
	};
	make(".CUT-1.deluq-tracks", ".unfinished");
	make(".BUSY-1.deluq-tracks", ".unfinished");
	make(".OTHER.deluq-tracks", "01 BASS.WAV");
	make("WHOLE-1", "01 BASS.WAV");
	int const held = ::open((exports / ".BUSY-1.deluq-tracks").c_str(), O_RDONLY | O_DIRECTORY);
	::flock(held, LOCK_EX);
	with(kBegin);
	CHECK(until([&] { return state.cleared; }));
	CHECK_FALSE(fs::exists(exports / ".CUT-1.deluq-tracks"));
	CHECK(fs::exists(exports / ".BUSY-1.deluq-tracks" / ".unfinished"));
	LONGS_EQUAL(3, inExports().size());
	// And while the room is watched, that one is another's export.
	job->watchRoom(true);
	CHECK(until([&] { return state.another; }));
	::close(held);
	CHECK(until([&] { return !state.another; }));
}

TEST(ExportJob, NothingLeftNothingSaid) {
	with(kBegin);
	job->watchRoom(true);
	CHECK(until([&] { return state.spare.has_value(); }));
	CHECK_FALSE(state.cleared);
	CHECK(*state.spare == 799'999'996); // less what stays free, and the card's copy, 4 bytes, on the same disk
}

// The engine keeps off the processor that Wi-Fi has, and the exporter goes there: with any thread of the engine's process on it,
// Wi-Fi is sent back among the engine's (board-tuning.sh), export or not.
TEST(ExportJob, OnlyTheExporterRunsOnTheProcessorsNamedForIt) {
	cpu_set_t whole, engines, its;
	CHECK_EQUAL(0, sched_getaffinity(0, sizeof whole, &whole));
	if (CPU_COUNT(&whole) < 2) {
		return; // nowhere to go
	}
	int last = CPU_SETSIZE - 1;
	while (!CPU_ISSET(last, &whole)) {
		last--;
	}
	engines = whole;
	CPU_CLR(last, &engines);
	CPU_ZERO(&its);
	CPU_SET(last, &its);
	auto const before = threads();
	CHECK_EQUAL(0, sched_setaffinity(0, sizeof engines, &engines));
	std::string const mine = coresOf(std::to_string(::gettid()));
	limits.cores = {last};
	with(std::string(kBegin) + "sed -n 's/^Cpus_allowed_list:[^0-9]*//p' /proc/$$/status > \"$(dirname \"$song\")/its\"\n"
	     "echo 'export progress TRACKS 1 32 1 10'" + kWait);
	auto const noneOfTheEngines = [&](char const* when) {
		int added = 0;
		for (std::string const& thread : threads()) {
			if (std::ranges::find(before, thread) == before.end()) {
				added++;
				STRCMP_EQUAL_TEXT(mine.c_str(), coresOf(thread).c_str(), when);
			}
		}
		CHECK_TEXT(added > 0, when);
	};
	job->watchRoom(true);
	CHECK(until([&] { return state.spare.has_value(); }));
	noneOfTheEngines("before an export");
	job->start(order());
	CHECK(until([&] { return state.at.step == Step::tracks; }));
	noneOfTheEngines("while it exports");
	STRCMP_EQUAL((std::to_string(last) + "\n").c_str(), textOf(root / "its").c_str());
	job->cancel();
	CHECK(untilIn(Phase::canceled));
	noneOfTheEngines("after it");
	job.reset();
	sched_setaffinity(0, sizeof whole, &whole);
}

// The copy of the card is on the share's disk, as a rule, for as long as the export runs: it is off the room that the page
// says, and an export that the copy alone would take under the reserve doesn't begin.
TEST(ExportJob, TheCardsCopyIsOffTheRoomOnTheSharesDisk) {
	put(root / "card.img", std::string(1'000'000, 'c'));
	std::atomic<uint64_t> free{201'000'001};
	limits.freeBytes = [&](std::string const&) { return free.load(); };
	with(std::string(kBegin) + kFinish);
	job->watchRoom(true);
	CHECK(until([&] { return state.spare == std::optional<uint64_t>(1); }));
	free = 201'000'000;
	CHECK(until([&] { return state.spare == std::optional<uint64_t>(0); }));
	job->start(order());
	CHECK(untilIn(Phase::failed));
	CHECK(state.why == Why::full);
	CHECK_FALSE(fs::exists(root / "arguments")); // it never ran
	free = 201'000'001;
	job->start(order());
	CHECK(untilIn(Phase::done));
	job.reset();
}

// The power cut while the card was being copied: the copy, as big as the card, goes at the next start, and it is said. By the
// names the job gives and nothing else, whatever is beside them, and never through a link.
TEST(ExportJob, ACopyOfTheCardThatWasCutOffIsClearedAsTheEngineStarts) {
	fs::path const temp = root / "temp", players = root / "players";
	fs::create_directory(players);
	put(players / "deluq-bounce-card-AAAAAA", "mine");
	auto const folder = [&](char const* name) {
		fs::create_directory(temp / name);
		return temp / name;
	};
	put(folder("deluq-export-Ab3xY9") / "deluq-bounce-card-k2JfQ0", "half a card");
	put(folder("deluq-export-withit") / "deluq-bounce-card-k2JfQ0", "half a card");
	put(temp / "deluq-export-withit" / "MY SONG.XML", "mine");
	put(folder("deluq-export-songs") / "deluq-bounce-card-k2JfQ0", "not a copy's folder");
	put(folder("deluq-export-Ab3xY9 copy") / "deluq-bounce-card-k2JfQ0", "mine");
	put(folder("SONGS") / "deluq-bounce-card-k2JfQ0", "mine");
	put(temp / "deluq-export-AFILE1", "mine");
	fs::create_directory_symlink(players, temp / "deluq-export-LINKED");
	fs::create_symlink(players / "deluq-bounce-card-AAAAAA", folder("deluq-export-inside") / "deluq-bounce-card-LINKED");
	put(folder("deluq-export-INUSE1") / "deluq-bounce-card-k2JfQ0", "another engine's");
	int const held = ::open((temp / "deluq-export-INUSE1").c_str(), O_RDONLY | O_DIRECTORY);
	::flock(held, LOCK_EX);
	with(kBegin);
	CHECK(until([&] { return state.cleared; }));
	CHECK_FALSE(fs::exists(temp / "deluq-export-Ab3xY9"));
	CHECK_FALSE(fs::exists(temp / "deluq-export-withit" / "deluq-bounce-card-k2JfQ0"));
	STRCMP_EQUAL("mine", textOf(temp / "deluq-export-withit" / "MY SONG.XML").c_str());
	CHECK(fs::exists(temp / "deluq-export-songs" / "deluq-bounce-card-k2JfQ0"));
	CHECK(fs::exists(temp / "deluq-export-Ab3xY9 copy" / "deluq-bounce-card-k2JfQ0"));
	CHECK(fs::exists(temp / "SONGS" / "deluq-bounce-card-k2JfQ0"));
	CHECK(fs::exists(temp / "deluq-export-AFILE1"));
	CHECK(fs::is_symlink(temp / "deluq-export-LINKED"));
	CHECK(fs::is_symlink(temp / "deluq-export-inside" / "deluq-bounce-card-LINKED"));
	STRCMP_EQUAL("mine", textOf(players / "deluq-bounce-card-AAAAAA").c_str());
	CHECK(fs::exists(temp / "deluq-export-INUSE1" / "deluq-bounce-card-k2JfQ0"));
	::close(held);
}

// The song's own file that was left: by its date and time at the end, in the folder that is only for them.
TEST(ExportJob, ASongsFileThatWasLeftIsClearedByItsName) {
	fs::path const songs = root / "deluq-export-songs";
	fs::create_directory(songs);
	put(root / "MINE-20261231-143005.XML", "mine");
	put(songs / "NIGHT BUS-20261231-143005.XML", "left");
	put(songs / "NIGHT BUS.XML", "mine");
	put(songs / "NIGHT BUS-20261231-143005.XML.BAK", "mine");
	put(songs / "NIGHT BUS-2026123-1143005.XML", "mine");
	fs::create_symlink(root / "MINE-20261231-143005.XML", songs / "LINK-20261231-143005.XML");
	fs::create_directory(songs / "FOLDER-20261231-143005.XML");
	export_files::clearSongs(songs);
	CHECK_FALSE(fs::exists(songs / "NIGHT BUS-20261231-143005.XML"));
	CHECK_EQUAL(5, std::distance(fs::directory_iterator(songs), fs::directory_iterator()));
	fs::create_directory_symlink(songs, root / "link");
	put(songs / "NIGHT BUS-20261231-143005.XML", "left");
	export_files::clearSongs(root / "link");
	CHECK(fs::exists(songs / "NIGHT BUS-20261231-143005.XML"));
	export_files::clearSongs(root / "nowhere");
}

// Whoever reads the free room for the WAV takes reads it anew then.
TEST(ExportJob, AnExportsEndIsTold) {
	std::atomic<int> ends{0};
	limits.ended = [&] { ends++; };
	with(std::string(kBegin) + kFinish);
	job->start(order());
	CHECK(untilIn(Phase::done));
	CHECK_EQUAL(1, ends.load());
	fs::remove(root / "card.img");
	job->start(order());
	CHECK(untilIn(Phase::failed));
	CHECK_EQUAL(2, ends.load());
	job.reset();
}

// Should memory run out, the exporter goes, not the instrument.
TEST(ExportJob, TheExporterIsTheFirstToGoWhenMemoryRunsOut) {
	with(std::string(kBegin) + "cat /proc/$$/oom_score_adj > \"$(dirname \"$0\")/score\"\n" + kFinish);
	job->start(order());
	CHECK(untilIn(Phase::done));
	STRCMP_EQUAL("1000\n", textOf(root / "score").c_str());
}

// Then nobody can be asked how the exporter ended, and its number may be another's by now.
TEST(ExportJob, AnExporterThatIsGoneWithoutATraceHasEnded) {
	limits.dead = 3'000ms;
	auto const before = ::signal(SIGCHLD, SIG_IGN);
	with(std::string(kBegin) + kFinish);
	auto const start = std::chrono::steady_clock::now();
	job->start(order());
	bool const done = untilIn(Phase::done);
	::signal(SIGCHLD, before);
	CHECK(done);
	CHECK(std::chrono::steady_clock::now() - start < 2s);
}

// The share's disk isn't there: a folder made in its place would fill another disk.
TEST(ExportJob, TheExportsFolderIsMadeOnlyInAShareThatIsThere) {
	fs::remove(exports);
	with(std::string(kBegin) + kFinish);
	job->watchRoom(true);
	CHECK(until([&] { return state.spare.has_value() && !state.shareFailed; }));
	CHECK(fs::exists(exports));
	job.reset();
	fs::remove_all(root / "share");
	with(std::string(kBegin) + kFinish);
	state = {};
	job->watchRoom(true);
	CHECK(until([&] { return state.shareFailed; }));
	job->start(order());
	CHECK(untilIn(Phase::failed));
	CHECK(state.why == Why::share);
	CHECK_FALSE(fs::exists(root / "share"));
}

TEST(ExportJob, TheEnginesStopEndsTheExport) {
	with(std::string(kBegin) + "echo 'export progress TRACKS 1 32 1 10'" + kWait);
	job->start(order());
	CHECK(until([&] { return state.at.step == Step::tracks; }));
	job.reset();
	leavesNothing();
}

TEST_GROUP(ExportNumbers){};

// A minute in stereo is 44,100 x 60 x 2 x 3 bytes.
TEST(ExportNumbers, TheRoomIsOfFilesInOneChannelToFilesInTwo) {
	CHECK((need(60) == Need{7'938'000, 15'876'000}));
	CHECK((need(0) == Need{}));
}

TEST(ExportNumbers, TheTimeLeftGoesByTheSpeedSoFar) {
	TimeLeft left;
	CHECK_FALSE(left.after(4.9, 50, 1000).has_value());
	LONGS_EQUAL(95, *left.after(5, 50, 1000));
	LONGS_EQUAL(95, *left.after(5.5, 60, 1000)); // once a second
	LONGS_EQUAL(54, *left.after(6, 100, 1000));
}

TEST(ExportNumbers, TheTimeLeftDoesntJumpUp) {
	TimeLeft left;
	LONGS_EQUAL(45, *left.after(5, 100, 1000));
	LONGS_EQUAL(45, *left.after(10, 100, 1000)); // it would be 90
	LONGS_EQUAL(45, *left.after(19, 100, 1000));
	LONGS_EQUAL(180, *left.after(20, 100, 1000)); // more for 10 s
}

TEST(ExportNumbers, ALineIsReadAsItWasWritten) {
	using namespace export_lines;
	Progress const at{Step::loops, 3, 4, 5'000'000'000, 6'000'000'000};
	STRCMP_EQUAL("export progress LOOPS 3 4 5000000000 6000000000", line(at).c_str());
	CHECK(progressIn(line(at)) == at);
	Thing const thing{Kind::silent, "808 CLAP 3"};
	CHECK(thingIn(line(thing)) == thing);
	CHECK(whyIn(line(export_lines::Why::share)) == export_lines::Why::share);
	CHECK_FALSE(progressIn("  01 BASS.WAV: stereo, peak -3.0 dBFS").has_value());
	CHECK_FALSE(progressIn("export progress LOOPS 3").has_value());
	CHECK_FALSE(progressIn("export progress NOPE 1 2 3 4").has_value());
	STRCMP_EQUAL("808 CLAP 3", nameAlone("SAMPLES/DRUMS/808 CLAP 3.WAV").c_str());
	STRCMP_EQUAL("01 BASS NO. 2 DEEP", nameAlone("01 BASS NO. 2 DEEP").c_str());
}
