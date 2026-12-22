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

// Thousands of single steps one way, on every slot of both windows, while the firmware takes positions as fast as it
// can: every step is accounted for, as positions taken (three units each) or units still waiting.
TEST(MixCommandThreads, NoStepIsLostOrTakenTwice) {
	constexpr int kRounds = 3000;
	std::atomic<bool> done{false};
	std::thread surface([&] {
		for (int i = 0; i < kRounds; i++) {
			for (int window : {0, mix_command::kStrips}) {
				for (int strip = 0; strip < mix_command::kStrips; strip++) {
					CHECK(mix_command::askTurn(window, strip, strip % 2 == 0 ? 1 : -1));
				}
			}
		}
		done.store(true, std::memory_order_release);
	});
	int64_t taken[mix_command::kSlots]{};
	auto takeAll = [&taken] {
		for (int at = 0; at < mix_command::kSlots; at++) {
			taken[at] += mix_command::takeKnobPositions(at);
		}
	};
	while (!done.load(std::memory_order_acquire)) {
		takeAll();
	}
	surface.join();
	takeAll();
	for (int at = 0; at < mix_command::kSlots; at++) {
		int64_t const sign = at % mix_command::kStrips % 2 == 0 ? 1 : -1;
		int64_t const units = taken[at] * mix_command::kUnitsPerKnobPosition + mix_command::units[at].load();
		CHECK_EQUAL(sign * kRounds * mix_command::kUnitsPerStep, units);
	}
}
