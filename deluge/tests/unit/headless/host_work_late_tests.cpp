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
#include "scheduler_api.h"
#include "simulated_time.h"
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
