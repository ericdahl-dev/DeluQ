// The encoders' turns (host_encoder_pins.h) from the surface's thread to the firmware's: none lost, none counted twice, and
// the firmware's thread asking all the while whether one is under way. Under ThreadSanitizer.
#include "CppUTest/TestHarness.h"
#include "host_encoder_pins.h"
#include <atomic>
#include <thread>

namespace {
int detents = 0; // The firmware's thread's
void count(front_panel::Encoder /*encoder*/, int one) {
	detents += one;
}
/// The firmware's poll of the horizontal encoder: both its pins.
void poll() {
	host_encoder_pins::read(1, 11);
	host_encoder_pins::read(1, 12);
}
} // namespace

TEST_GROUP(EncoderTurns) {
	void setup() override {
		detents = 0;
		host_encoder_pins::giveDetentsTo(&count);
	}
	void teardown() override { host_encoder_pins::giveDetentsTo(nullptr); }
};

// 20000 turns of 3 detents and a detent back after every other, more than wait at once now and then.
TEST(EncoderTurns, TurnsAfterPressesAllReachTheFirmwaresThread) {
	constexpr int kTurns = 20000;
	std::atomic<bool> done{false};
	std::thread surface([&done] {
		for (int i = 0; i < kTurns; i++) {
			host_encoder_pins::turnAfter(0, front_panel::Encoder::SCROLL_X, 3);
			if (i % 2 != 0) {
				host_encoder_pins::turnAfter(0, front_panel::Encoder::SCROLL_X, -1);
			}
		}
		done = true;
	});
	while (!done || host_encoder_pins::turning()) {
		poll();
	}
	surface.join();
	CHECK_EQUAL(3 * kTurns - kTurns / 2, detents);
	CHECK_FALSE(host_encoder_pins::turning());
}
