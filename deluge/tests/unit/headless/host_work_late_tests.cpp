// The host's work between two slices of the main loop (host_main::run()'s betweenSlices: the sound card looked for, the
// song's start, a step of the share sync) takes time the firmware's tasks had, and the audio routine with them
// (Dex ea1nswib). The scheduler runs every task past its longest interval before the audio routine, until that is past
// its own, a whole ring (128 frames, 2.9 ms): then the engine is a lap behind, and 4 periods are played late. In
// simulated time, in which only what a test says takes time, does.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "card_by_hand.h"
#include "engine_late.h"
#include "host_main.h"
#include "processing/engines/audio_engine.h"
#include "scheduler_api.h"
#include "simulated_time.h"
#include <algorithm>
#include <vector>

namespace {
SimulatedTime* simulated = nullptr;

uint64_t latePeriods() {
	engine_late::Counts counts{};
	engine_late::read(counts);
	return counts.latePeriods;
}
} // namespace

TEST_GROUP(HostWorkBetweenSlices) {
	std::vector<TaskID> tasks;
	void teardown() override {
		for (TaskID const task : tasks) {
			removeTask(task);
		}
		simulated = nullptr;
	}
	/// Tasks due a little over a slice (0.1 s) after they last ran, so overdue once the host's work has followed one. They
	/// take 1.8 ms between them.
	void addTasksOverdueAfterASlice() {
		for (int i = 0; i < 6; i++) {
			tasks.push_back(addRepeatingTask([] { simulated->spend(0.0003); }, 40, 0.05, 0.1005, 0.101,
			                                 "overdue after host work", RESOURCE_NONE));
		}
	}
};

// A millisecond and a half of host work, with 1.8 ms of tasks overdue after it: 3.3 ms in all, more than the ring holds.
// The audio routine runs between the two, so no period is late.
TEST(HostWorkBetweenSlices, NoPeriodIsLateWhenTasksAreOverdueAfterIt) {
	bootOnce();
	host_main::run(0.2);
	CardByHand card;
	SimulatedTime time([&card] { card.takePeriod(); });
	simulated = &time;
	time.run(0.1); // the ring full
	addTasksOverdueAfterASlice();
	uint64_t const before = latePeriods();
	int slices = 0;
	host_main::run(0.5, [&] {
		slices++;
		time.spend(0.0015);
	});
	CHECK(slices > 1);
	CHECK_EQUAL(before, latePeriods());
}

// Two milliseconds of host work, a step of the share sync as the song starts, and its pieces 0.25 ms each. In one go it
// leaves the engine so little queued that its direness goes to the top, 14, and culls a voice. With the audio routine
// asked for between the pieces the ring stays as full as ever.
TEST(HostWorkBetweenSlices, WorkDoneInPiecesRaisesNoDireness) {
	bootOnce();
	host_main::run(0.2);
	CardByHand card;
	SimulatedTime time([&card] { card.takePeriod(); });
	simulated = &time;
	time.run(0.1);
	auto const highestDireness = [&](bool audioBetween) {
		time.run(2.5); // down to 0 again: it falls 1 per 1/8 s
		AudioEngine::cpuDireness = 0;
		int highest = 0;
		int slices = 0;
		host_main::run(0.3, [&] {
			slices++;
			for (int piece = 0; piece < 8; piece++) {
				time.spend(0.00025);
				if (audioBetween) {
					host_main::audioRoutineIfDue();
				}
			}
			host_main::audioRoutineNow();
			highest = std::max<int>(highest, AudioEngine::cpuDireness);
		});
		CHECK(slices > 1);
		return highest;
	};
	CHECK_EQUAL(14, highestDireness(false)); // what it is about
	CHECK_EQUAL(0, highestDireness(true));
}
