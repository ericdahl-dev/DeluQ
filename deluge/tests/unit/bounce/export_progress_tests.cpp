// What an export says of itself for the program that started it (export_progress.h), and that it can be stopped at each of its steps.
#include "CppUTest/TestHarness.h"
#include "../headless/song_content.h"
#include "bounce.h"
#include "bounce_test_card.h"
#include "export_progress.h"
#include "exported_songs.h"
#include "host_stop.h"
#include "master_record.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using export_lines::Step;
using sampled_song::SongFile;

TEST_GROUP(ExportProgress) {
	fs::path share;
	std::vector<std::string> lines;
	void setup() override {
		char name[] = "/tmp/export-progress-XXXXXX";
		share = mkdtemp(name);
	}
	void teardown() override {
		bounce::progress::tell = nullptr;
		host_stop::reset();
		fs::remove_all(share);
	}
	/// Two bars in the song view.
	bounce::Result run(master_record::Files* files = nullptr) {
		fs::path const file = share / "SONG.XML";
		std::ofstream(file, std::ios::binary) << SongFile(120).synth("type=\"sine\"", "", SongFile::row(69, {{0, 24}}), 768).text();
		auto const result = bounce::run({.card = bounceTestCard(), .songFile = file.string(), .tracks = (share / "EXPORTS" / "SONG").string(), .clips = true, .files = files});
		bounce::progress::end(result);
		return result;
	}
};

TEST(ExportProgress, ItSaysEachStepOnceItBegins) {
	fs::create_directory(share / "EXPORTS");
	bounce::progress::tell = [&](std::string const& line) { lines.push_back(line); };
	auto const result = run();
	CHECK_TEXT(result.ok, result.error.c_str());
	std::vector<export_lines::Progress> steps; // the first line of each
	uint64_t done = 0;
	for (std::string const& line : lines) {
		auto const at = export_lines::progressIn(line);
		CHECK_TEXT(at.has_value(), line.c_str()); // all is right, so nothing else is said
		if (steps.empty() || steps.back().step != at->step) {
			steps.push_back(*at);
			done = 0;
		}
		CHECK_TEXT(at->done >= done, line.c_str());
		done = at->done;
	}
	LONGS_EQUAL(4, steps.size());
	CHECK(steps[0].step == Step::song);
	// Two bars of 88,200 frames, and a minute for the tails at most.
	CHECK((steps[1] == export_lines::Progress{Step::tracks, 1, 2, 0, 2 * 88200 + 60 * 44100}));
	CHECK(steps[2].step == Step::loops);
	LONGS_EQUAL(1, steps[2].of);
	CHECK(steps[2].total > 2 * 88200);
	CHECK(steps[3].step == Step::set);
}

TEST(ExportProgress, StoppedAtAnyStepItLeavesNothing) {
	fs::create_directory(share / "EXPORTS");
	for (Step const step : {Step::song, Step::tracks, Step::loops, Step::set}) {
		bounce::progress::tell = [&](std::string const& line) {
			if (auto const at = export_lines::progressIn(line); at && at->step == step) {
				host_stop::request();
			}
		};
		auto const result = run();
		host_stop::reset();
		CHECK_FALSE_TEXT(result.ok, export_lines::kSteps[size_t(step)].data());
		CHECK_TRUE_TEXT(fs::is_empty(share / "EXPORTS"), export_lines::kSteps[size_t(step)].data());
	}
}

// The finished WAVs are kept (bounce.h): the export is there, but not all of it, which is what the job goes by (export_job.h).
TEST(ExportProgress, WhatCouldntBeWrittenOfAnIncompleteExportIsMissing) {
	fs::create_directory(share / "EXPORTS");
	bounce::progress::tell = [&](std::string const& line) { lines.push_back(line); };
	exported::SmallDisk disk("CLIPS.JSON");
	CHECK_FALSE(run(&disk).ok);
	CHECK(fs::exists(share / "EXPORTS" / "SONG INCOMPLETE" / "CLIPS.TXT"));
	STRCMP_EQUAL("export check MISSING CLIPS.JSON", lines.back().c_str());
}

TEST(ExportProgress, ItSaysWhyThereIsNoFolder) {
	std::ofstream(share / "EXPORTS") << "a file where the folder should be";
	bounce::progress::tell = [&](std::string const& line) { lines.push_back(line); };
	CHECK_FALSE(run().ok);
	STRCMP_EQUAL("export failed SHARE", lines.back().c_str());
}
