// LaneCrew (lane_crew.h): every piece once, what the pieces write seen by the caller, helpers that sleep and wake, and a
// crew that changes size. Run under the thread sanitizer too (deluge/tests/threads).
#include "lane_crew.h"
#include "CppUTest/TestHarness.h"
#include <algorithm>
#include <array>
#include <ctime>
#include <numeric>

namespace {
/// Not atomic on purpose: the crew is what keeps them apart.
struct Work {
	std::array<int, LaneCrew::kMostPieces> runs{};
	std::array<int, LaneCrew::kMostPieces> values{};
	std::array<std::array<int, 16>, LaneCrew::kMostLanes> laneSums{};
	int input = 0;
};
void piece(void* context, int lane, int index) {
	auto& work = *static_cast<Work*>(context);
	work.runs[index]++;
	work.values[index] = work.input * index;
	work.laneSums[lane][0] += work.input * index;
	int volatile busy = 0;
	for (int i = 0; i < 100 * (index % 5); i++) {
		busy = busy + i;
	}
}
void restNs(long ns) {
	timespec const t{.tv_sec = 0, .tv_nsec = ns};
	nanosleep(&t, nullptr);
}
/// `runs` runs of 1 to 40 pieces, each checked.
void work(LaneCrew& crew, int runs, long restEvery) {
	for (int r = 0; r < runs; r++) {
		Work work;
		work.input = r + 1;
		int const count = 1 + r % 40;
		crew.run(count, &piece, &work);
		CHECK_TRUE(std::all_of(work.runs.begin(), work.runs.begin() + count, [](int n) { return n == 1; }));
		CHECK_TRUE(std::all_of(work.runs.begin() + count, work.runs.end(), [](int n) { return n == 0; }));
		int sum = 0;
		for (auto const& lane : work.laneSums) {
			sum += lane[0];
		}
		CHECK_EQUAL(work.input * count * (count - 1) / 2, sum);
		CHECK_EQUAL(work.input * (count - 1), work.values[count - 1]);
		if (restEvery != 0 && r % restEvery == 0) {
			restNs(3 * LaneCrew::kSpinNs); // long enough for every helper to be asleep
		}
	}
}
} // namespace

TEST_GROUP(LaneCrewTest){};

TEST(LaneCrewTest, EveryPieceIsRunOnceWhateverTheLanes) {
	LaneCrew crew;
	for (int lanes = 1; lanes <= LaneCrew::kMostLanes; lanes++) {
		CHECK_EQUAL(lanes, crew.set(lanes));
		work(crew, 2000, 0);
	}
}
TEST(LaneCrewTest, HelpersThatFellAsleepWakeForTheNextRun) {
	LaneCrew crew;
	crew.set(3);
	work(crew, 1000, 3);
}
TEST(LaneCrewTest, TheRunNumberGoesRound) {
	LaneCrew crew;
	crew.set(2);
	for (int r = 0; r < 70000; r++) { // over 16 bits
		Work work;
		work.input = 1;
		crew.run(2, &piece, &work);
		CHECK_EQUAL(1, work.runs[0]);
		CHECK_EQUAL(1, work.runs[1]);
	}
}
TEST(LaneCrewTest, ACrewIsLetGoAndTakenOnAgain) {
	for (int r = 0; r < 100; r++) {
		LaneCrew crew;
		crew.set(1 + r % LaneCrew::kMostLanes);
		work(crew, 20, 0);
		crew.set(1 + (r + 1) % LaneCrew::kMostLanes);
		work(crew, 20, 0);
	}
}
