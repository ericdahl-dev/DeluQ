// The surface adapter (surface::Link) between the Push 2 and the running firmware: its Push 2 side a recording of
// what the adapter sends, its other side the PIC's plug in the serial ports module.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "drivers/pic/pic.h"
extern "C" {
#include "drivers/oled/oled.h"
}
#include "hid/button.h"
#include "hid/buttons.h"
#include "serial_ports.h"
#include "surface_link.h"
#include <vector>

// The buttons-and-pads task (deluge.cpp's registerTasks()).
void readButtonsAndPadsOnce();

namespace {
/// The Push 2 as the tests see it: what the adapter sent it.
struct RecordedPush : surface::Push2Io {
	std::vector<surface::MidiMessage> messages;
	std::vector<std::vector<uint8_t>> sysex;
	std::vector<std::vector<uint8_t>> frames;
	void send(surface::MidiMessage message) override { messages.push_back(message); }
	void sendSysex(std::span<uint8_t const> message) override { sysex.emplace_back(message.begin(), message.end()); }
	void sendDisplayFrame(std::span<uint8_t const> frame) override { frames.emplace_back(frame.begin(), frame.end()); }
};
} // namespace

TEST_GROUP(SurfaceLink){};

// Start-up's PIC handshake (host_main::boot(), as deluge_main() has it) with the surface link plugged in and pumping:
// the firmware asks for the PIC's version (245) and for the button states (22), the link drains both and passes them to
// the surface core, and the PIC chip's answer still waits for the firmware: 245, then version 1 with an OLED (1 | 128),
// then 253, which ends start-up's read. The link's core keeps its framing through those bytes: an LED the firmware
// lights next still lights the Push 2 button (shift's, as in AnLedTheFirmwareLightsLightsThePush2Button).
TEST(SurfaceLink, StartUpsPicHandshakeIsAnsweredWithTheLinkPluggedAndItsLedsStillReachThePush2) {
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	PIC::flush(); // What the firmware wrote before, passed on
	link.pump();
	push.messages.clear();

	PIC::requestFirmwareVersion();
	PIC::resendButtonStates();
	PIC::flush();
	link.pump();
	CHECK_EQUAL(3u, serial_ports::picRepliesWaiting());
	bool readingVersion = false;
	int version = -1;
	PIC::read(0x8000, [&readingVersion, &version](auto response) {
		auto const value = static_cast<int>(response);
		if (readingVersion) {
			readingVersion = false;
			version = value;
			return 0;
		}
		if (response == PIC::Response::FIRMWARE_VERSION_NEXT) {
			readingVersion = true;
			return 0;
		}
		return response == PIC::Response::UNKNOWN_BREAK ? 1 : 0;
	});
	CHECK_EQUAL(1 | 128, version);
	CHECK_EQUAL(0u, serial_ports::picRepliesWaiting());

	PIC::setLEDOn(8);
	PIC::flush();
	link.pump();
	CHECK((push.messages == std::vector<surface::MidiMessage>{{0xB0, 49, 127}}));
}

// Push 2 doc, Buttons: shift is CC 49, 127 pressed and 0 released (surface_mapping.cpp); the firmware's
// buttons-and-pads task reads the PIC's bytes for it, one a run.
TEST(SurfaceLink, APush2ButtonPressReachesTheFirmwaresButtonsAndPadsTask) {
	using namespace deluge::hid::button;
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	link.fromPush({0xB0, 49, 127});
	link.pump();
	readButtonsAndPadsOnce();
	CHECK(Buttons::isButtonPressed(SHIFT));

	link.fromPush({0xB0, 49, 0});
	link.pump();
	readButtonsAndPadsOnce();
	readButtonsAndPadsOnce();
	CHECK_FALSE(Buttons::isButtonPressed(SHIFT));
}

// The firmware lights shift's LED: SET_LED_ON (188) + LED index 8 (pic.h; x 8 + 9 * y 0). Push 2 doc: shift (CC 49)
// has a white LED, 127 full brightness (as in SurfaceButtons).
TEST(SurfaceLink, AnLedTheFirmwareLightsLightsThePush2Button) {
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	PIC::flush(); // What the firmware wrote before, passed on
	link.pump();
	push.messages.clear();
	PIC::setLEDOn(8);
	PIC::flush();
	link.pump();
	CHECK((push.messages == std::vector<surface::MidiMessage>{{0xB0, 49, 127}}));
}

// An OLED frame the firmware queues is shown on the Push 2's display, as the surface core draws it (displayFrame(),
// SurfaceDisplay's tests): the top left pixel lit (bit 0 of byte 0, Canvas::drawPixel()).
TEST(SurfaceLink, AnOledFrameTheFirmwareQueuesIsShownOnThePush2) {
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	std::array<uint8_t, 768> image{};
	image[0] = 1;
	enqueueOLEDFrame(image.data());
	link.pump();
	CHECK_EQUAL(1, push.frames.size());
	CHECK(push.frames[0] == surface::displayFrame(image));
}

// When the Push 2 is opened the link starts it as the surface core does: it reads the first palette entry it will
// change (Push 2 doc, Get LED Color Palette Entry: F0 00 21 1D 01 01, 04, the index, F7; entry 1, surface_mapping.h).
TEST(SurfaceLink, StartingThePush2ReadsItsPalette) {
	RecordedPush push;
	surface::Link link(push);
	link.start();
	CHECK_EQUAL(1, push.sysex.size());
	CHECK((push.sysex[0] == std::vector<uint8_t>{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, 0x01, 0xF7}));
}

namespace {
/// The Push 2's reply to Get LED Color Palette Entry (Push 2 doc): 04, the index, then r g b w, each as its low 7 bits
/// and its high bit. All zero here.
std::vector<uint8_t> paletteReply(uint8_t entry) {
	return {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, entry, 0, 0, 0, 0, 0, 0, 0, 0, 0xF7};
}
} // namespace

// The Push 2's sysex replies reach the core: once it has read entries 1 to 63 it sets them to the Deluge's colors and
// reapplies the palette (Push 2 doc, Set LED Color Palette Entry 03, Reapply Color Palette 05); stopping puts them
// back, 63 entries and a reapply.
TEST(SurfaceLink, ThePush2sPaletteRepliesReachTheCoreAndStopPutsThePaletteBack) {
	RecordedPush push;
	surface::Link link(push);
	link.start();
	for (uint8_t entry = 1; entry <= 63; entry++) {
		link.fromPushSysex(paletteReply(entry));
	}
	CHECK_EQUAL(1 + 62 + 63 + 1, push.sysex.size()); // the first ask, the next 62, the 63 sets and a reapply
	CHECK_EQUAL(0x05, push.sysex.back()[6]);
	push.sysex.clear();
	link.stop();
	CHECK_EQUAL(63 + 1, push.sysex.size());
	CHECK_EQUAL(0x03, push.sysex.front()[6]);
	CHECK_EQUAL(0x05, push.sysex.back()[6]);
}

