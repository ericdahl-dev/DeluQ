// The firmware run headless on a Linux host (DELUGE_HOST_MAIN_LOOP): its start-up, its task scheduler, its card and
// its songs, through the firmware's own interfaces.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "host_main.h"
#include "leak_checks.h"
#include "host_audio.h"
#include "model/song/song.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "storage/storage_manager.h"
#include <string_view>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <cstdlib>

extern Song* currentSong;

namespace {
// Start-up happens once, as on the Deluge; each test that needs the firmware started asks for it.
void bootOnce() {
	static bool booted = false;
	if (!booted) {
		host_main::boot();
		booted = true;
	}
}
// Loads the card's song SONGS/HEADLESS.XML as a song chosen in the load-song UI is.
void loadHeadlessSong() {
	CHECK(StorageManager::initSD() == Error::NONE);
	currentSong->setSongFullPath("SONGS/HEADLESS.XML");
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
}
double envSeconds(char const* name, double otherwise) {
	char const* value = std::getenv(name);
	return value != nullptr ? std::atof(value) : otherwise;
}
} // namespace

TEST_GROUP(HeadlessBoot){};

// Start-up completes with no hardware, and leaves the firmware a song to work on.
TEST(HeadlessBoot, LeavesACurrentSong) {
	bootOnce();
	CHECK(currentSong != nullptr);
}

// The firmware's scheduler runs its tasks, the audio routine among them, while the sound card (HEADLESS_AUDIO, e.g.
// hw:EVO4) plays what it renders: for HEADLESS_SECONDS (default 10), the engine renders every sample the card plays,
// and the card never runs dry.
TEST_GROUP(HeadlessScheduler){};

TEST(HeadlessScheduler, RunsTheAudioRoutineWithNoUnderruns) {
	char const* device = std::getenv("HEADLESS_AUDIO");
	if (device == nullptr) {
		return;
	}
	const double seconds = envSeconds("HEADLESS_SECONDS", 10);
	bootOnce();
	CHECK(host_audio::start(device));
	const uint32_t samplesBefore = AudioEngine::audioSampleTimer;
	host_main::run(seconds);
	const uint32_t rendered = AudioEngine::audioSampleTimer - samplesBefore;
	host_audio::stop();
	auto const& stats = host_audio::getStats();
	printf("\nscheduler ran %.1f s: engine rendered %u samples (%.1f s), card played %zu periods, %zu underruns\n",
	            seconds, rendered, rendered / 44100.0, stats.periods, stats.underruns);
	CHECK(rendered >= (uint32_t)(0.95 * seconds * 44100));
	CHECK_EQUAL(0, stats.underruns);
}

// The card is the folder headless/card, made into a disk image (HEADLESS_CARD, e.g. card.img) as the run scripts make
// it: the firmware mounts it as it does the SD card, and FatFs reads its files.
TEST_GROUP(HeadlessCard){};

TEST(HeadlessCard, ReadsAFileFromTheCardFolder) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	CHECK(StorageManager::initSD() == Error::NONE);
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, "/HEADLESS.TXT", FA_READ));
	char text[64] = {};
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text, sizeof(text) - 1, &read));
	f_close(&file);
	STRCMP_EQUAL("The card folder, read through FatFs.\n", text);
}

// The card's song SONGS/HEADLESS.XML (made from the firmware's own blank song, saved) is at 100 BPM, with two clips.
// The firmware loads it as it does a song chosen in its load-song UI, which, as on the Deluge, opens on the card's song
// nearest the name asked for.
TEST_GROUP(HeadlessSong){};

TEST(HeadlessSong, LoadsTheSongsTempoAndClips) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	STRCMP_EQUAL("HEADLESS", currentSong->name.get());
	DOUBLES_EQUAL(100.0, currentSong->calculateBPM(), 0.01);
	CHECK_EQUAL(2, currentSong->sessionClips.getNumElements());
}

// The card's song plays, from the firmware's own play button's code, for HEADLESS_PLAY_SECONDS (default 60) through
// the sound card: what reaches the card is audible (peaks above -40 dBFS), and the card never runs dry. Each audio
// routine the scheduler runs is timed: the run reports the routine's share of real time and its longest call.
// HOST_AUDIO_TAP keeps a raw copy (S32_LE, 4 channels, 44.1 kHz) to listen to.
TEST_GROUP(HeadlessPlayback){};

TEST(HeadlessPlayback, PlaysTheSongAudiblyWithNoUnderruns) {
	char const* device = std::getenv("HEADLESS_AUDIO");
	if (device == nullptr || std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	const double seconds = envSeconds("HEADLESS_PLAY_SECONDS", 60);
	bootOnce();
	loadHeadlessSong();
	CHECK(host_audio::start(device));
	playbackHandler.setupPlaybackUsingInternalClock();
	const uint32_t samplesBefore = AudioEngine::audioSampleTimer;
	host_main::resetAudioRoutineTiming();
	host_main::run(seconds);
	const auto timing = host_main::audioRoutineTiming();
	const bool playing = playbackHandler.isEitherClockActive();
	playbackHandler.endPlayback();
	const uint32_t rendered = AudioEngine::audioSampleTimer - samplesBefore;
	host_audio::stop();
	auto const& stats = host_audio::getStats();
	const double peakDB = 20 * std::log10(std::max(stats.peak, 1) / 2147483647.0);
	printf("\nsong played %.1f s: engine rendered %u samples (%.1f s), card played %zu periods, %zu underruns, peak "
	       "%.1f dBFS\n",
	       seconds, rendered, rendered / 44100.0, stats.periods, stats.underruns, peakDB);
	printf("audio routine: %llu calls, %.1f %% of real time, worst call %.0f us\n", (unsigned long long)timing.calls,
	       100 * timing.seconds / seconds, timing.worstSeconds * 1e6);
	CHECK(playing);
	CHECK(timing.calls > 0);
	CHECK(rendered >= (uint32_t)(0.95 * seconds * 44100));
	CHECK_EQUAL(0, stats.underruns);
	CHECK(peakDB > -40);
}

int main(int argc, char** argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash must not swallow what was printed
	firmware_host::exitWithoutDestroyingTheFirmware(CommandLineTestRunner::RunAllTests(argc, argv));
}
