// The Mix page's volume turns (mix_command.h) on two threads at once, as the surface and the firmware run them: the
// surface adding a strip's steps, the firmware taking whole knob positions, both without waiting. No step is lost or
// taken twice: what the firmware took and what still waits come to every step asked for. Needs only the header.
#include "CppUTest/TestHarness.h"
#include "mix_command.h"
#include <atomic>
#include <cstdint>
#include <thread>

TEST_GROUP(MixCommandThreads) {
	void setup() override {
		mix_command::clear();
		mix_command::installed.store(true);
	}
	void teardown() override {
		mix_command::installed.store(false);
		mix_command::clear();
	}
};

// Thousands of turns both ways (+3 then -1, over and over), on every slot of both windows, while the firmware takes the
// steps as fast as it can: what it took and what still waits come to every step asked for. The surface's checks are
// counted and checked here, after it is joined: a CppUTest failure on another thread isn't the test's.
TEST(MixCommandThreads, NoStepIsLostOrTakenTwice) {
	constexpr int kRounds = 3000;
	std::atomic<bool> done{false};
	std::atomic<int> refused{0};
	std::thread surface([&] {
		for (int i = 0; i < kRounds; i++) {
			for (int window : {0, mix_command::kStrips}) {
				for (int strip = 0; strip < mix_command::kStrips; strip++) {
					int const turned = i % 2 == 0 ? 3 : -1;
					if (!mix_command::askTurn(window, strip, strip % 2 == 0 ? turned : -turned)) {
						refused.fetch_add(1, std::memory_order_relaxed);
					}
				}
			}
		}
		done.store(true, std::memory_order_release);
	});
	int64_t taken[mix_command::kSlots]{};
	auto takeAll = [&taken] {
		for (int at = 0; at < mix_command::kSlots; at++) {
			taken[at] += mix_command::takeSteps(at);
		}
	};
	while (!done.load(std::memory_order_acquire)) {
		takeAll();
	}
	surface.join();
	CHECK_EQUAL(0, refused.load());
	int64_t const each = int64_t(kRounds / 2) * (3 - 1);
	for (int at = 0; at < mix_command::kSlots; at++) {
		int64_t const sign = at % mix_command::kStrips % 2 == 0 ? 1 : -1;
		CHECK_EQUAL(sign * each, taken[at] + mix_command::steps[at].load());
	}
}
