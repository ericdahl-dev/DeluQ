// The engine's state as the HDMI dashboard reads it (engine_status.h), collected on the firmware's thread from the
// card's song (SONGS/HEADLESS.XML: 100 BPM, two clips).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "engine_status.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include <vector>
#include "headless_song.h"
#include "host_main.h"
#include "instruments.h"
#include "playback/mode/arrangement.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include <chrono>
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

namespace {
/// Runs the main loop until the task publishes this song name, or a minute passes; the state last published. How long
/// that takes is the machine's: the task gives way to all the others, so a loop held off for a while runs it late.
engine_status::Status publishedWith(char const* songName) {
	engine_status::Status status{};
	auto const giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(60);
	do {
		host_main::run(0.05);
		CHECK_TRUE(engine_status::read(status));
	} while (std::strcmp(status.songName, songName) != 0 && std::chrono::steady_clock::now() < giveUp);
	return status;
}
} // namespace

// Once installed, the firmware's scheduler publishes the state, and any thread reads it; after uninstall() there is
// nothing to read.
TEST(EngineStatus, TheSchedulerPublishesItForOtherThreads) {
	bootOnce();
	engine_status::Status status{};
	CHECK_FALSE(engine_status::read(status));
	CHECK_TRUE(engine_status::install());
	currentSong->name.set("FIRST");
	publishedWith("FIRST");
	currentSong->name.set("SECOND");
	publishedWith("SECOND");
	bool read = false;
	std::thread([&] { read = engine_status::read(status); }).join();
	currentSong->name.clear();
	CHECK_TRUE(read);
	STRCMP_EQUAL("SECOND", status.songName);
	engine_status::uninstall();
	CHECK_FALSE(engine_status::read(status));
}

namespace {
// The engine's clock set playing from the song's start, the audio routine not running: time is the samples a test adds.
// What it changes is put back at the end.
struct ClockByHand {
	uint8_t const state = playbackHandler.playbackState;
	uint32_t const samples = AudioEngine::audioSampleTimer;
	ClockByHand() {
		playbackHandler.lastTimerTickActioned = 0;
		playbackHandler.lastSwungTickActioned = 0;
		playbackHandler.nextTimerTickScheduled = INT32_MAX;
		playbackHandler.swungTicksTilNextEvent = INT32_MAX;
		playbackHandler.timeLastTimerTickBig = uint64_t(samples) << 32;
		playbackHandler.ticksLeftInCountIn = 0;
		playbackHandler.recording = RecordingMode::OFF;
		playbackHandler.playbackState = PLAYBACK_SWITCHED_ON | PLAYBACK_CLOCK_INTERNAL_ACTIVE;
	}
	~ClockByHand() {
		playbackHandler.playbackState = state;
		playbackHandler.ticksLeftInCountIn = 0;
		playbackHandler.recording = RecordingMode::OFF;
		playbackHandler.nextTimerTickScheduled = 0;
		playbackHandler.lastTimerTickActioned = 0;
		playbackHandler.swungTicksTilNextEvent = 0;
		AudioEngine::audioSampleTimer = samples;
	}
	void at(double seconds) { AudioEngine::audioSampleTimer = samples + uint32_t(seconds * 44100); }
};

// The instrument tests' song (a synth, a kit, an audio output), the booted one set aside.
struct SongAside {
	Song* const booted;
	SongAside() : booted((bootOnce(), currentSong)) { AudioEngine::audioRoutineLocked = true; }
	~SongAside() {
		currentSong = booted;
		AudioEngine::audioRoutineLocked = false;
	}
};

void checkPosition(int bar, int beat) {
	engine_status::Status status{};
	engine_status::collect(status);
	CHECK_TRUE(status.playing);
	LONGS_EQUAL(bar, status.bar);
	LONGS_EQUAL(beat, status.beat);
}
} // namespace

// The card's song is at 100 BPM: a beat is 0.6 s and a bar 2.4 s.
TEST(EngineStatus, ThePlayPositionFollowsTheClock) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	ClockByHand clock;
	checkPosition(1, 1);
	clock.at(0.55);
	checkPosition(1, 1);
	clock.at(0.65);
	checkPosition(1, 2);
	clock.at(2.35);
	checkPosition(1, 4);
	clock.at(2.45);
	checkPosition(2, 1);
	clock.at(24.0 + 1.25); // ten bars and two beats on
	checkPosition(11, 3);
}

// Counting in to a recording, the clock runs, then starts again from 0 with the song (PlaybackHandler's
// ticksLeftInCountIn): until then there is no position.
TEST(EngineStatus, ACountInHasNoPosition) {
	bootOnce();
	ClockByHand clock;
	playbackHandler.recording = RecordingMode::NORMAL;
	playbackHandler.ticksLeftInCountIn = 96;
	clock.at(0.7);
	engine_status::Status status{};
	engine_status::collect(status);
	CHECK_TRUE(status.playing);
	CHECK_TRUE(status.countIn);
	CHECK_EQUAL(0, status.bar);
	CHECK_EQUAL(0, status.beat);
	playbackHandler.ticksLeftInCountIn = 0;
	engine_status::collect(status);
	CHECK_FALSE(status.countIn);
	CHECK_TRUE(status.recording);
	CHECK_EQUAL(1, status.bar);
	// Stopped during a count-in, its ticks stay: it is over all the same.
	playbackHandler.ticksLeftInCountIn = 96;
	playbackHandler.playbackState = 0;
	engine_status::collect(status);
	CHECK_FALSE(status.countIn);
}

// The task goes on publishing while a song loads over the last (loading yields to the scheduler), and then has the new
// one.
TEST(EngineStatus, ASongLoadsWithTheTaskInstalled) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	currentSong->name.set("BEFORE");
	CHECK_TRUE(engine_status::install());
	engine_status::Status status{};
	CHECK_TRUE(engine_status::read(status));
	STRCMP_EQUAL("BEFORE", status.songName);
	for (int load = 0; load < 3; load++) {
		loadHeadlessSong();
	}
	status = publishedWith("HEADLESS");
	STRCMP_EQUAL("HEADLESS", status.songName);
	CHECK_EQUAL(2, status.trackCount);
}

// The current clip's output, and names: an output of MIDI channel 3 has none but that; a long one keeps its end, where
// its number is.
TEST(EngineStatus, NamesTheCurrentTrackMidiChannelsAndLongPresets) {
	SongAside aside;
	Instruments world;
	world.synth->name.set("Analog Strings Ensemble 2");
	MIDIInstrument* const midi = create<MIDIInstrument>();
	midi->setChannel(2);
	currentSong->addOutput(midi);
	currentSong->setCurrentClip(world.synth_clip);
	engine_status::Status status{};
	engine_status::collect(status);
	currentSong->setCurrentClip(nullptr);
	STRCMP_EQUAL("Analog Strings Ensemble 2", status.current.name);
	CHECK(status.current.kind == engine_status::Kind::synth);
	CHECK_EQUAL(4, status.trackCount);
	int found = 0;
	for (int i = 0; i < status.trackCount; i++) {
		engine_status::Track const& track = status.tracks[i];
		found += track.kind == engine_status::Kind::midi && std::strcmp(track.name, "MIDI 3") == 0;
	}
	CHECK_EQUAL(1, found);
}

// Past 64 outputs the rest are counted, not listed.
TEST(EngineStatus, CountsMoreOutputsThanItLists) {
	SongAside aside;
	Instruments world;
	for (int i = 0; i < 70; i++) {
		MIDIInstrument* const midi = create<MIDIInstrument>();
		midi->setChannel(i % 16);
		currentSong->addOutput(midi);
	}
	engine_status::Status status{};
	engine_status::collect(status);
	CHECK_EQUAL(73, status.trackCount);
	CHECK(status.tracks[engine_status::kMaxTracks - 1].kind != engine_status::Kind::none);
}

// The Session grid's columns, as SessionView::gridTrackFromIndex() has them: outputs with an active clip, the song's
// last first; an output with no clip isn't in the grid. And which of the tracks is the current clip's.
TEST(EngineStatus, ListsTheSessionGridsColumnsAndTheCurrentTrack) {
	SongAside aside;
	Instruments world; // a synth, a kit and an audio output, each with its clip
	MIDIInstrument* const midi = create<MIDIInstrument>();
	currentSong->addOutput(midi); // no clip
	currentSong->songGridScrollX = 1;
	currentSong->setCurrentClip(world.kit_clip);
	engine_status::Status status{};
	engine_status::collect(status);
	currentSong->setCurrentClip(nullptr);
	currentSong->songGridScrollX = 0;
	CHECK_EQUAL(4, status.trackCount);
	CHECK_EQUAL(3, status.gridCount);
	CHECK_EQUAL(1, status.gridScroll);
	// SessionView::gridTrackFromIndex(): column 0 is the song's last output with an active clip, and so on back.
	int index = 0;
	std::vector<int> withClips; // the tracks' indexes, in the song's order
	for (Output const* output = currentSong->firstOutput; output != nullptr; output = output->next, index++) {
		if (output->getActiveClip() != nullptr) {
			withClips.push_back(index);
		}
	}
	CHECK_EQUAL(3, withClips.size());
	for (int g = 0; g < 3; g++) {
		CHECK_EQUAL(withClips[2 - g], status.grid[g]);
	}
	CHECK(status.currentTrack >= 0);
	CHECK(status.tracks[status.currentTrack].kind == engine_status::Kind::kit);
}

// Session: a clip's status pad off is "off", not muted; a soloed clip is soloed, and the song has one.
TEST(EngineStatus, InSessionAClipOffIsOffAndASoloedClipSoloed) {
	SongAside aside;
	Instruments world;
	world.synth->colour = 150;
	world.synth_clip->activeIfNoSolo = false;
	world.kit_clip->soloingInSessionMode = true;
	currentSong->anyClipsSoloing = true;
	engine_status::Status status{};
	engine_status::collect(status);
	CHECK_FALSE(status.arranger);
	CHECK_TRUE(status.anySolo);
	int checked = 0;
	for (int i = 0; i < status.trackCount; i++) {
		engine_status::Track const& track = status.tracks[i];
		CHECK_FALSE(track.muted);
		if (track.kind == engine_status::Kind::synth) {
			CHECK_EQUAL(150, track.hue);
			CHECK_TRUE(track.off);
			CHECK_FALSE(track.soloed);
			checked++;
		}
		else if (track.kind == engine_status::Kind::kit) {
			CHECK_FALSE(track.off);
			CHECK_TRUE(track.soloed);
			checked++;
		}
	}
	CHECK_EQUAL(2, checked);
}

// Arranger: the outputs' own mute and solo; the clips' are Session's and don't count.
TEST(EngineStatus, InArrangerTheOutputsMuteAndSoloCount) {
	SongAside aside;
	Instruments world;
	world.synth_clip->activeIfNoSolo = false; // Session's, not shown here
	world.synth->mutedInArrangementMode = true;
	world.kit->soloingInArrangementMode = true;
	currentSong->anyOutputsSoloingInArrangement = true;
	PlaybackMode* const mode = currentPlaybackMode;
	currentPlaybackMode = &arrangement;
	engine_status::Status status{};
	engine_status::collect(status);
	currentPlaybackMode = mode;
	CHECK_TRUE(status.arranger);
	CHECK_TRUE(status.anySolo);
	for (int i = 0; i < status.trackCount; i++) {
		engine_status::Track const& track = status.tracks[i];
		CHECK_FALSE(track.off);
		CHECK_EQUAL(track.kind == engine_status::Kind::synth, track.muted);
		CHECK_EQUAL(track.kind == engine_status::Kind::kit, track.soloed);
	}
}

// With the view on the screen and nothing over it, no menu.
TEST(EngineStatus, NoMenuOverTheView) {
	bootOnce();
	engine_status::Status status{};
	engine_status::collect(status);
	CHECK_FALSE(status.menu);
}

// Which view is up, for the HDMI screen's help page.
TEST(EngineStatus, SaysWhichViewIsUp) {
	using engine_status::RootView;
	bootOnce();
	RootUI* const before = getRootUI();
	engine_status::Status status{};
	auto const with = [&](RootUI* root) {
		setRootUILowLevel(root);
		engine_status::collect(status);
		return status.rootView;
	};
	bool const right = with(&sessionView) == RootView::song && with(&arrangerView) == RootView::arranger
	                   && with(&instrumentClipView) == RootView::clip && with(&audioClipView) == RootView::clip
	                   && with(&automationView) == RootView::automation;
	setRootUILowLevel(before);
	CHECK_TRUE(right);
}
