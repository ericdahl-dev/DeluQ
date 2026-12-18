// The scroll command (scroll_command.h) on two threads at once, as the surface adapter and the firmware run it: the
// front panel over the PIC's plug on one, and on the other the firmware's side, reading the PIC link and taking scrolls
// as scroll_command_engine.cpp does (what was asked first, then the link). Needs only the serial ports module and the
// front panel, not the firmware: HeadlessTests runs it, and so does ThreadTests (../../threads), under
// ThreadSanitizer.
extern "C" {
#include "RZA1/uart/sio_char.h"
}
#include "CppUTest/TestHarness.h"
#include "definitions.h"
#include "front_panel.h"
#include "front_panel_plug.h"
#include "scroll_command.h"
#include "serial_ports.h"
#include <atomic>
#include <cstdint>
#include <thread>

TEST_GROUP(ScrollCommandThreads) {
	void setup() override {
		scroll_command::asked.store(0);
		scroll_command::installed.store(true);
	}
	void teardown() override {
		scroll_command::installed.store(false);
		scroll_command::asked.store(0);
	}
};

// A press and release, then a scroll, over and over, all asked for at once as a quick player would: when the firmware
// takes each scroll by its rule (scroll_command::takeable()), the bytes asked for before it have all been read, and
// none asked for after it has been sent.
TEST(ScrollCommandThreads, AScrollIsTakenAfterTheBytesBeforeItAndBeforeTheBytesAfterIt) {
	constexpr uint32_t kRounds = 2000;
	constexpr uint32_t kBytesARound = 3; // A button's press, and its release (kNextPadOff and the button)
	front_panel::PlugPort port;
	front_panel::PicFrontPanel panel(port);
	std::atomic<bool> done{false};
	std::thread surface([&] {
		for (uint32_t i = 0; i < kRounds; i++) {
			panel.press(front_panel::Button{8, 0});
			panel.release(front_panel::Button{8, 0});
			panel.scroll(front_panel::Scroll::bar, 1);
		}
		while (panel.scrollWaiting()) {
			panel.pump();
		}
		panel.pump();
		done.store(true, std::memory_order_release);
	});
	uint32_t read = 0;
	uint32_t taken = 0;
	uint32_t tooEarly = 0; // Scrolls seen before the bytes asked for before them
	uint32_t tooLate = 0;  // Scrolls taken after bytes asked for after them were read
	auto readAll = [&read] {
		char byte = 0;
		while (uartGetChar(UART_ITEM_PIC, &byte) != 0) {
			read++;
		}
	};
	while (taken < kRounds) {
		// The engine's rule (scroll_command_engine.cpp, takeOne()): taken once every byte before it is read
		uint8_t const what = scroll_command::takeable(serial_ports::picBytesWaiting);
		if (what == 0) {
			if (done.load(std::memory_order_acquire) && !scroll_command::pending()) {
				break; // Scrolls lost: the check below says so
			}
			readAll();
			continue;
		}
		uint32_t const before = (taken + 1) * kBytesARound;
		tooEarly += read < before ? 1 : 0;
		for (int i = 0; i < 20; i++) {
			std::this_thread::yield(); // A view's animation still running, say: the surface has time to send more
		}
		readAll();
		tooLate += read > before ? 1 : 0;
		CHECK(scroll_command::claim(what));
		scroll_command::finish(true);
		taken++;
	}
	surface.join();
	readAll();
	CHECK_TRUE(done.load());
	CHECK_EQUAL(kRounds, taken);
	CHECK_EQUAL(0u, tooEarly);
	CHECK_EQUAL(0u, tooLate);
	CHECK_EQUAL(kRounds * kBytesARound, read);
}
