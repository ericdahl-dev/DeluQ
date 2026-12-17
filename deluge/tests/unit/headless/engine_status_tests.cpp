// The engine's state as the HDMI dashboard reads it (engine_status.h), collected on the firmware's thread from the
// card's song (SONGS/HEADLESS.XML: 100 BPM, two clips).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "engine_status.h"
#include "headless_song.h"
#include "host_main.h"
#include "playback/playback_handler.h"
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <thread>

TEST_GROUP(EngineStatus) {
	void teardown() override {
		engine_status::uninstall();
	}
};

// With the card's song loaded and stopped: its name, tempo, and its outputs in the song's order.
TEST(EngineStatus, NamesTheCardsSongItsTempoAndItsTracks) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	engine_status::Status status{};
	engine_status::collect(status);
	CHECK_TRUE(status.song);
	STRCMP_EQUAL("HEADLESS", status.songName);
	DOUBLES_EQUAL(100.0, status.bpm, 0.01);
	CHECK_FALSE(status.playing);
	CHECK_EQUAL(0, status.bar);
	CHECK_EQUAL(0, status.beat);
	CHECK_EQUAL(2, status.trackCount);
	// Its two synths have numbers for names, which say nothing on their own across a room.
	CHECK(status.tracks[0].kind == engine_status::Kind::synth);
	CHECK(status.tracks[1].kind == engine_status::Kind::synth);
	std::set<std::string> const names{status.tracks[0].name, status.tracks[1].name};
	CHECK((names == std::set<std::string>{"SYNTH 0", "SYNTH 1"}));
}

// While the old song is torn down before a new one loads, the engine has no song: nothing is read through it.
TEST(EngineStatus, WithNoSongEverythingIsEmpty) {
	bootOnce();
	Song* const booted = currentSong;
	engine_status::Status status;
	std::memset(&status, 0xFF, sizeof status);
	currentSong = nullptr;
	engine_status::collect(status);
	currentSong = booted;
	CHECK_FALSE(status.song);
	CHECK_EQUAL(0, status.trackCount);
	STRCMP_EQUAL("", status.songName);
}

// Once installed, the firmware's scheduler publishes the state, and any thread reads it; after uninstall() there is
// nothing to read.
TEST(EngineStatus, TheSchedulerPublishesItForOtherThreads) {
	bootOnce();
	engine_status::Status status{};
	CHECK_FALSE(engine_status::read(status));
	CHECK_TRUE(engine_status::install());
	currentSong->name.set("FIRST");
	host_main::run(0.25);
	currentSong->name.set("SECOND");
	host_main::run(0.25);
	bool read = false;
	std::thread([&] { read = engine_status::read(status); }).join();
	currentSong->name.clear();
	CHECK_TRUE(read);
	STRCMP_EQUAL("SECOND", status.songName);
	engine_status::uninstall();
	CHECK_FALSE(engine_status::read(status));
}
