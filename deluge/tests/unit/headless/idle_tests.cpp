// The firmware's main loop idles between tasks (Dex 80wkw1k7, engine patch 0006): with nothing due, the scheduler's
// idle hook (TaskManager::idleHook) sleeps the firmware's thread until the next task is due, so on the UNO Q the
// thread no longer spins one core at 100% running the audio routine again and again. The audio itself is played by
// the ALSA player's thread (host_audio_alsa.cpp), which this frees the CPU for.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "host_main.h"
#include <chrono>
#include <cstdio>
#include <ctime>

namespace {
double threadCpuSeconds() {
	timespec now{};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
	return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}
} // namespace

TEST_GROUP(HeadlessIdle){};

// Over a second of the main loop, the firmware's thread spends well under half that second on the CPU (it spent all
// of it before the idle hook: the scheduler ran the audio routine again whenever nothing else was due).
TEST(HeadlessIdle, TheMainLoopsThreadIdlesWhenNothingIsDue) {
	bootOnce();
	host_main::run(0.2); // past start-up's first tasks
	double const cpuBefore = threadCpuSeconds();
	double const ran = host_main::run(1.0);
	double const cpu = threadCpuSeconds() - cpuBefore;
	std::printf("main loop: %.0f %% of its thread's time on the CPU (%.3f s of %.3f s)\n", 100 * cpu / ran, cpu, ran);
	CHECK(cpu < 0.5 * ran);
}
