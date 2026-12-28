// Every MIDI message the surface runner sends the Push 2, in order, pinned: at the start, as the firmware's lights change,
// as its controls are played, with the Mix page and its keys, at an unplug and the replug, and at the stop. So that a
// change of who keeps what about the Push (Dex 1ju3sf73) is seen not to change what the Push gets. The Push 2 is the
// pretend one, on the test's USB (fake_usb.h); the firmware is this test, on the PIC link.
//
// What is expected is push_wire_pin.inc, made by this test from the runner as it was (2026-12-24, c320a785), and read
// through then. To make it again after a change that is meant to change the wire:
//   PUSH_WIRE_PIN=deluge/tests/unit/headless/push_wire_pin.inc HeadlessTests -sg PushWirePin
// then read the difference: it is what the Push 2 will see. Needs only the serial ports module and the surface adapter:
// HeadlessTests runs it, and so does ThreadTests.
#include "CppUTest/TestHarness.h"
#include "command_path.h"
#include "fake_usb.h"
#include "host_encoder_pins.h"
#include "pic_protocol.h"
#include "pretend_push.h"
#include "scroll_command.h"
#include "surface_runner.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>
#include <vector>
extern "C" {
#include "drivers/uart/uart.h"
}
#undef printf
#undef snprintf

namespace {
using namespace fake_usb;

/// A step of the test and what the Push 2 got in it.
struct Step {
	char const* name;
	char const* wire;
	size_t messages; ///< How many messages that is
};
Step const kExpected[] = {
#include "push_wire_pin.inc"
};

/// The messages as text: notes and controls as "90 24=10 25=00", each status once; sysex after its header as its bytes, a
/// run of palette entries asked for or set as one line, the colors as a checksum.
std::string text(std::span<Bytes const> messages) {
	std::string out;
	char part[64];
	auto const line = [&out] {
		if (!out.empty()) {
			out += '\n';
		}
	};
	int status = -1;
	int onLine = 0;
	for (size_t i = 0; i < messages.size(); i++) {
		Bytes const& m = messages[i];
		if (m[0] != 0xF0) {
			if (m[0] != status || onLine == 16) {
				line();
				std::snprintf(part, sizeof part, "%02X", m[0]);
				out += part;
				status = m[0];
				onLine = 0;
			}
			std::snprintf(part, sizeof part, " %02X=%02X", m[1], m[2]);
			out += part;
			onLine++;
			continue;
		}
		status = -1;
		line();
		bool const ableton = m.size() > 7 && m[1] == 0x00;
		if (ableton && (m[6] == 0x03 || m[6] == 0x04)) {
			size_t last = i;
			uint32_t sum = 0;
			for (size_t k = i; k < messages.size() && messages[k].size() == m.size() && messages[k][6] == m[6]
			                   && messages[k][7] == m[7] + (k - i);
			     k++) {
				last = k;
				for (uint8_t const byte : messages[k]) {
					sum = sum * 31 + byte;
				}
			}
			std::snprintf(part, sizeof part, "palette %s %d-%d", m[6] == 0x03 ? "set" : "get", m[7],
			              messages[last][7]);
			out += part;
			if (m[6] == 0x03) {
				std::snprintf(part, sizeof part, " sum %08X", unsigned(sum));
				out += part;
			}
			i = last;
			continue;
		}
		out += "sysex";
		for (size_t k = ableton ? 6 : 1; k + 1 < m.size(); k++) {
			std::snprintf(part, sizeof part, " %02X", m[k]);
			out += part;
		}
	}
	return out;
}

/// The firmware's side of the PIC link: bytes it sends, as PIC::send() (pic.h) puts them in its buffer, flushed.
void fromFirmware(Bytes const& bytes) {
	auto& at = uartItems[UART_ITEM_PIC].txBufferWritePos;
	for (uint8_t const byte : bytes) {
		picTxBuffer[at] = byte;
		at = (at + 1) & (PIC_TX_BUFFER_SIZE - 1);
	}
	uartFlushIfNotSending(UART_ITEM_PIC);
}
/// Two columns' colors (pic.h, SET_COLOUR_FOR_TWO_COLUMNS), each row's red the same.
Bytes columns(int pair, uint8_t red) {
	Bytes bytes(pic_protocol::kTwoColumnsLength);
	bytes[0] = uint8_t(pic_protocol::kSetColourForTwoColumns + pair);
	for (size_t i = 1; i < bytes.size(); i += 3) {
		bytes[i] = red;
	}
	return bytes;
}
uint8_t led(int x, int y, bool on) {
	return uint8_t((on ? pic_protocol::kSetLedOn : pic_protocol::kSetLedOff) + x + 9 * y);
}

/// Ten tracks, the second the one worked on, the third off, the fourth soloed.
void tenTracks(surface::hdmi::DashboardData& data) {
	engine_status::Status& status = data.status;
	status = {};
	status.song = true;
	status.trackCount = status.gridCount = 10;
	status.currentTrack = 1;
	for (int i = 0; i < 10; i++) {
		status.grid[i] = uint8_t(i);
		status.tracks[i].kind = engine_status::Kind::synth;
		status.tracks[i].hue = int16_t(19 * i);
		std::snprintf(status.tracks[i].name, sizeof status.tracks[i].name, "T%d", i);
	}
	status.tracks[2].off = true;
	status.tracks[3].soloed = true;
	data.statusRead = true;
}
} // namespace

TEST_GROUP(PushWirePin) {
	pretend::Push push;
	FakeUsb usb;
	surface::Runner runner;
	std::ofstream made;     ///< PUSH_WIRE_PIN's
	size_t seen = 0;        ///< Messages of the steps before
	size_t at = 0;          ///< The step
	std::string wrong;      ///< What differed

	/// What the Push 2 got since the last step is what this one should give it. Its messages waited for, and then a
	/// little longer for any too many.
	void step(char const* name) {
		if (char const* const path = std::getenv("PUSH_WIRE_PIN"); path != nullptr) {
			if (!made.is_open()) {
				made.open(path);
			}
			size_t before = 0;
			do {
				before = usb.messages().size();
				std::this_thread::sleep_for(std::chrono::milliseconds(300));
			} while (usb.messages().size() != before);
			auto const all = usb.messages();
			made << "{\"" << name << "\", R\"(" << text(std::span(all).subspan(seen)) << ")\", " << all.size() - seen << "},\n";
			seen = all.size();
			return;
		}
		if (at >= std::size(kExpected)) {
			wrong += std::string("no step is expected at ") + name + "\n";
			return;
		}
		Step const& expected = kExpected[at++];
		soon([&] { return usb.messages().size() >= seen + expected.messages; });
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		auto const all = usb.messages();
		std::string const got = text(std::span(all).subspan(seen));
		seen = all.size();
		if (std::strcmp(name, expected.name) != 0 || got != expected.wire) {
			wrong += std::string("== ") + name + " (expected " + expected.name + "), expected:\n" + expected.wire + "\n-- got:\n" + got + "\n";
		}
	}
	void play(Bytes bytes) { usb.arrive(std::move(bytes)); }
	void tap(uint8_t cc) { play({0xB0, cc, 127, 0xB0, cc, 0}); }

	void teardown() override {
		command_path::say({});
		// A swipe on the touch strip turns the vertical encoder: the turns it asked for and the firmware hasn't read are
		// not for the next test, which would find them in the pins.
		host_encoder_pins::forget();
	}
};

TEST(PushWirePin, EveryMessageOverARun) {
	scroll_command::publish({});
	command_path::say({});
	uartFlushIfNotSending(UART_ITEM_PIC); // what earlier tests left, gone with nothing plugged
	usb.connect(push);
	usb.plug();
	auto options = onUsb(usb);
	options.push2Display = false;
	options.dashboard = tenTracks;
	runner.start(options);
	step("start");

	fromFirmware(columns(0, 255));
	fromFirmware(columns(5, 120)); // outside the window
	fromFirmware(columns(8, 40));  // the sidebar
	step("the firmware's pads");
	fromFirmware({led(8, 3, true), led(8, 0, true), led(5, 0, true)}); // PLAY, SHIFT, SYNTH
	step("its LEDs");
	fromFirmware({led(8, 0, false)});
	step("one of them out");
	scroll_command::publish({.earlierBar = false, .laterBar = true, .earlierScreen = false, .laterScreen = true});
	step("where it can scroll");
	command_path::say({.rows = touch_strip_command::RowPlace{2, 6}, .selects = true});
	step("a clip's view, among its rows");

	tap(20); // a knob's push, which lights itself
	step("a button that shows it is held");
	tap(30);
	step("Setup");
	play({0x90, 40, 100, 0x80, 40, 0});
	step("a pad");
	tap(45);
	step("the window right");
	tap(44);
	step("and left");
	play({0x90, 12, 127, 0xE0, 0, 0, 0xE0, 0, 0x20, 0x90, 12, 0});
	step("the touch strip");

	tap(112);
	step("Mix");
	fromFirmware(columns(8, 255));
	step("the mute column under it");
	tap(103);
	step("PAN");
	play({0xB0, 60, 127});
	step("Mute held");
	tap(20);
	play({0xB0, 60, 0});
	step("and let go");
	command_path::say({.rows = touch_strip_command::RowPlace{2, 6}, .selects = false});
	step("no track can be selected");
	tap(112);
	step("Mix left");
	tap(112);
	step("Mix again");

	play({0x90, 36, 100, 0xB0, 49, 127, 0xB0, 30, 127});
	step("a pad, Shift and Setup held");
	usb.unplug();
	int const looks = usb.midiLooks();
	soon([&] { return usb.midiLooks() > looks; });
	fromFirmware(columns(1, 255)); // meanwhile
	push.powerCycle();
	usb.plug();
	step("switched off and on");
	runner.stop();
	step("the stop");
	CHECK_TRUE(push.factoryColors());
	CHECK_TRUE(push.dark());
	CHECK_FALSE(push.userMode);
	if (!made.is_open()) {
		CHECK_EQUAL(std::size(kExpected), at);
		if (!wrong.empty()) {
			FAIL(wrong.c_str());
		}
	}
}
