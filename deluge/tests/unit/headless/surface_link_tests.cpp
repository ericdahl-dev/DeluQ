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

// Push 2 doc, Buttons: shift is CC 49, 127 pressed and 0 released (surface_mapping.cpp); the firmware's buttons-and-pads
// task reads the PIC's bytes for it, one a run.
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
	PIC::flush();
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
