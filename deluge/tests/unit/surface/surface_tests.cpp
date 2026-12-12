// The Push 2 surface adapter's core, through its public functions: Push 2 MIDI in, PIC bytes out; PIC bytes from the
// firmware in, Push 2 MIDI out; an OLED frame in, a Push 2 display frame out.
//
// Sources for the expected values:
// - Push 2: Ableton's "Push 2 MIDI and Display Interface Manual",
//   https://github.com/Ableton/push-interface/blob/main/doc/AbletonPush2MIDIDisplayInterface.asc ("the Push 2 doc").
// - Deluge: the firmware's own encoding, cited by file.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "surface_core.h"
#include <vector>

using surface::Core;
using surface::MidiMessage;

namespace {
using Bytes = std::vector<uint8_t>;
} // namespace

TEST_GROUP(SurfacePads){};

// Push 2 doc, Pads: a press is note on (0x90), note = pad; "left bottom pad" is 0x24 (36) and "right bottom pad" 0x2B
// (43), so rows of 8 run upward from 36. Note 55 is the third row up, fourth pad from the left.
// Deluge: y = 0 is the bottom row (automation_view.cpp: "the last pad of the bottom row" is x 15, y 0), and a press
// is the pad's byte alone (deluge.cpp readButtonsAndPadsUnqueued). Pad (x 3, y 2), from Pad::toChar() (pad.cpp):
// 9 * y + x / 2 = 19, plus 9 * kDisplayHeight = 72 as x is odd: 91.
TEST(SurfacePads, APressInTheLeftWindowIsThePressOfTheSameMainGridPad) {
	Core core;
	auto out = core.fromPush({0x90, 55, 100});
	CHECK(out.toFirmware == Bytes{91});
}

// Push 2 doc, Buttons: a press is control change (0xB0) with value 127; MIDI Implementation Chart: CC 45 is the
// "arrow right button". After it, note 55 is pad (3 + 8, 2): Pad::toChar() gives 9 * 2 + 11 / 2 = 23, plus 72 as x
// is odd: 95.
TEST(SurfacePads, AfterMovingTheWindowRightTheSamePadPressesAColumnEightHigher) {
	Core core;
	core.fromPush({0xB0, 45, 127});
	auto out = core.fromPush({0x90, 55, 100});
	CHECK(out.toFirmware == Bytes{95});
}

// Push 2 doc, Pads: a release is note off (0x80), velocity 0. Deluge: the PIC's NEXT_PAD_OFF (252, pic.h) makes the
// next pad byte arrive with velocity 0, which sendPadOrButton() takes as a release (deluge.cpp). Pad (3, 2) is 91.
TEST(SurfacePads, AReleaseIsTheReleaseOfTheSamePad) {
	Core core;
	auto out = core.fromPush({0x80, 55, 0});
	CHECK(out.toFirmware == (Bytes{252, 91}));
}

int main(int argc, char** argv) {
	return CommandLineTestRunner::RunAllTests(argc, argv);
}
