// What the full-length files of an export are of (bounce.h, Options::tracksOf): the arrangement, the song view, or nothing.
#include "CppUTest/TestHarness.h"
#include "../headless/song_content.h"
#include "bounce.h"
#include "bounce_test_card.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
using bounce::Of;
using sampled_song::SongFile;

namespace {
constexpr uint64_t kBar = 88200; // 4/4 at 120 BPM
}

TEST_GROUP(ExportChoice) {
	fs::path share;
	void setup() override {
		char name[] = "/tmp/export-choice-XXXXXX";
		share = mkdtemp(name);
	}
	void teardown() override { fs::remove_all(share); }
	/// A clip of two bars that is on in the song view, or isn't; with an arrangement, it is in it from the second bar for two.
	bounce::Result run(Of of, bool arranged, bool on = true, bool clips = true) {
		std::string song = SongFile(120).synth("type=\"sine\"", "", SongFile::row(69, {{0, 24}}), 768).text();
		auto const replace = [&](std::string const& from, std::string const& to) {
			size_t const at = song.find(from);
			CHECK(at != std::string::npos);
			song.replace(at, from.size(), to);
		};
		if (arranged) {
			replace("<sound presetName=\"0\"", "<sound clipInstances=\"0x000001800000030000000000\" presetName=\"0\"");
		}
		if (!on) {
			replace("isPlaying=\"1\"", "isPlaying=\"0\"");
		}
		std::ofstream(share / "SONG.XML", std::ios::binary) << song;
		fs::remove_all(share / "OUT");
		return bounce::run({.card = bounceTestCard(), .songFile = (share / "SONG.XML").string(), .tracks = (share / "OUT").string(), .clips = clips, .tracksOf = of});
	}
	bool aTrackIsThere() {
		return std::any_of(fs::directory_iterator(share / "OUT"), fs::directory_iterator(), [](auto const& entry) { return entry.path().extension() == ".WAV"; });
	}
};

TEST(ExportChoice, TheSongViewThoughThereIsAnArrangement) {
	auto result = run(Of::theSong, true, true, false);
	CHECK_TEXT(result.ok, result.error.c_str());
	UNSIGNED_LONGLONGS_EQUAL(3 * kBar, result.songFrames);
	result = run(Of::songView, true, true, false);
	CHECK_TEXT(result.ok, result.error.c_str());
	UNSIGNED_LONGLONGS_EQUAL(2 * kBar, result.songFrames);
	CHECK(aTrackIsThere());
	result = run(Of::arrangement, true, true, false);
	CHECK_TEXT(result.ok, result.error.c_str());
	UNSIGNED_LONGLONGS_EQUAL(3 * kBar, result.songFrames);
}

TEST(ExportChoice, NothingIsTheLoopsAlone) {
	auto const result = run(Of::nothing, true);
	CHECK_TEXT(result.ok, result.error.c_str());
	CHECK_FALSE(aTrackIsThere());
	CHECK(!fs::is_empty(share / "OUT" / "Clips"));
	CHECK(fs::exists(share / "OUT" / "CLIPS.TXT"));
}

TEST(ExportChoice, WhatIsntThereIsAnErrorAndLeavesNothing) {
	CHECK_FALSE(run(Of::arrangement, false).ok);
	CHECK_FALSE(fs::exists(share / "OUT"));
	CHECK_FALSE(run(Of::songView, true, false, false).ok); // no clip is on
	CHECK_FALSE(fs::exists(share / "OUT"));
	CHECK_FALSE(run(Of::nothing, true, true, false).ok); // neither files nor loops
	CHECK_FALSE(fs::exists(share / "OUT"));
}
