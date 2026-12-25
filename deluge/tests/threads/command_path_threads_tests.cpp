// The Command path (../unit/firmware/command_path.h) on two threads at once, as the surface and the firmware run it: the
// front panel over the PIC's plug on one, and on the other the firmware's side, reading the PIC link and taking commands
// as command_path_engine.cpp does. The surface's side checks nothing itself: a CppUTest failure on another thread isn't
// the test's.
extern "C" {
#include "RZA1/uart/sio_char.h"
}
#include "CppUTest/TestHarness.h"
#include "command_path.h"
#include "definitions.h"
#include "front_panel.h"
#include "front_panel_plug.h"
#include "serial_ports.h"
#include <atomic>
#include <cstdint>
#include <thread>
#include <variant>

using command_path::Param;
using command_path::TurnParam;

namespace {
int readAll() {
	int read = 0;
	char byte = 0;
	while (uartGetChar(UART_ITEM_PIC, &byte) != 0) {
		read++;
	}
	return read;
}
} // namespace

TEST_GROUP(CommandPathThreads) {
	void setup() override { command_path::queue().open(); }
	void teardown() override { command_path::queue().close(); }
};

// Every knob of both windows turned thousands of times, both ways (+3 then -1, over and over), with a press now and
// then: what the firmware took comes to every step asked for, for each knob. None is lost, or taken twice, however the
// turns merge.
TEST(CommandPathThreads, NoStepIsLostOrTakenTwice) {
	constexpr int kRounds = 3000;
	std::atomic<bool> done{false};
	front_panel::PlugPort port;
	front_panel::PicFrontPanel panel(port);
	uint32_t const start = port.queuedBytes();
	std::thread surface([&] {
		uint32_t presses = 0;
		for (int i = 0; i < kRounds; i++) {
			for (int knob = 0; knob < 16; knob++) {
				int const steps = i % 2 == 0 ? 3 : -1;
				panel.command(TurnParam{.window = knob / 8 * 8,
				                        .strip = knob % 8,
				                        .param = Param::volume,
				                        .steps = knob % 2 == 0 ? steps : -steps});
			}
			if (i % 7 == 0) {
				panel.press(front_panel::Button{8, 0});
				presses++;
			}
			panel.pump();
		}
		// A last press: once it is sent, everything before it has been
		panel.press(front_panel::Button{8, 0});
		presses++;
		while (port.queuedBytes() - start != presses) {
			panel.pump();
		}
		done.store(true, std::memory_order_release);
	});
	int64_t taken[16]{};
	for (bool last = false;;) {
		readAll();
		while (auto const command = command_path::queue().take(serial_ports::picBytesRead())) {
			auto const& turn = std::get<TurnParam>(command->command);
			taken[turn.window + turn.strip] += turn.steps;
		}
		if (last) {
			break;
		}
		last = done.load(std::memory_order_acquire); // Once more after that: everything has been sent
	}
	surface.join();
	for (int knob = 0; knob < 16; knob++) {
		CHECK_EQUAL(int64_t(kRounds / 2) * (3 - 1) * (knob % 2 == 0 ? 1 : -1), taken[knob]);
	}
}

// A press and a turn, over and over: whenever the firmware is given a turn, it has read the press before it. The turn
// says how many presses there were.
TEST(CommandPathThreads, ACommandNeverComesBeforeThePressBeforeIt) {
	constexpr int kRounds = 5000;
	front_panel::PlugPort port;
	front_panel::PicFrontPanel panel(port);
	std::thread surface([&] {
		for (int i = 1; i <= kRounds; i++) {
			panel.press(front_panel::Button{8, 0});
			panel.command(TurnParam{.window = 0, .strip = 0, .param = Param::volume, .steps = i});
			if (i % 3 == 0) {
				panel.pump();
			}
		}
	});
	int read = 0;
	int turns = 0;
	int tooEarly = 0;
	auto const take = [&] {
		while (auto const command = command_path::queue().take(serial_ports::picBytesRead())) {
			turns++;
			tooEarly += std::get<TurnParam>(command->command).steps > read;
		}
	};
	auto const readOne = [&] {
		char byte = 0;
		read += uartGetChar(UART_ITEM_PIC, &byte) != 0;
	};
	for (int i = 0; i < kRounds; i++) {
		take();
		readOne();
	}
	// The surface may have finished with verbs still waiting for room: from here on this thread pumps them
	surface.join();
	while (turns < kRounds) {
		panel.pump();
		take();
		readOne();
	}
	CHECK_EQUAL(kRounds, read);
	CHECK_EQUAL(0, tooEarly);
}
