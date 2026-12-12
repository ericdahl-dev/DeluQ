// The firmware run headless on a Linux host (DELUGE_HOST_MAIN_LOOP): its start-up, its task scheduler, its card and
// its songs, through the firmware's own interfaces.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "host_main.h"
#include "leak_checks.h"
#include "host_audio.h"
#include "model/song/song.h"
#include "processing/engines/audio_engine.h"
#include <cstdio>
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

int main(int argc, char** argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash must not swallow what was printed
	firmware_host::exitWithoutDestroyingTheFirmware(CommandLineTestRunner::RunAllTests(argc, argv));
}
