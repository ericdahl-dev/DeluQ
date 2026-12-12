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
#include <algorithm>
#include <iterator>
#include <vector>

using surface::Core;
using surface::DelugeEncoder;
using surface::EncoderTurn;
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

// A pad pressed in the left window and released after the window moved is released where it was pressed, pad (3, 2),
// 91, or the firmware would hold it forever and release a pad never pressed.
TEST(SurfacePads, APadHeldWhileTheWindowMovesIsReleasedWhereItWasPressed) {
	Core core;
	core.fromPush({0x90, 55, 100});
	core.fromPush({0xB0, 45, 127});
	auto out = core.fromPush({0x80, 55, 0});
	CHECK(out.toFirmware == (Bytes{252, 91}));
}

namespace {
// The PIC's SET_COLOUR_FOR_TWO_COLUMNS (1 + the column pair, pic.h): 16 colors, R G B each, column 2 * pair from y 0
// up, then column 2 * pair + 1 (sortLedsForCol(), pad_leds.cpp). Every pad black but those given.
struct PadColor {
	int x, y;
	uint8_t r, g, b;
};
Bytes twoColumnColors(int pair, std::vector<PadColor> const& colors) {
	Bytes bytes(1 + 16 * 3, 0);
	bytes[0] = 1 + pair;
	for (auto const& c : colors) {
		size_t at = 1 + 3 * ((c.x - 2 * pair) * 8 + c.y);
		bytes[at] = c.r;
		bytes[at + 1] = c.g;
		bytes[at + 2] = c.b;
	}
	return bytes;
}
} // namespace

TEST_GROUP(SurfacePadColors){};

// Push 2 doc, LEDs: a pad's color is a note on, velocity = palette index. Black is entry 0; red (255, 0, 0) the
// reprogrammed entry 48, green (0, 255, 0) entry 12 (SurfacePalette). Pad notes as in SurfacePads: column 2 is notes 38, 46 ... 94
// from the bottom, column 3 is 39 ... 95.
TEST(SurfacePadColors, AVisiblePadsColorIsSentAndAHiddenPadsIsNot) {
	Core core;
	auto visible = core.fromFirmware(twoColumnColors(1, {{2, 0, 255, 0, 0}, {3, 5, 0, 255, 0}}));
	std::vector<MidiMessage> expected{
	    {0x90, 38, 48}, {0x90, 46, 0}, {0x90, 54, 0}, {0x90, 62, 0}, {0x90, 70, 0}, {0x90, 78, 0},
	    {0x90, 86, 0},  {0x90, 94, 0}, {0x90, 39, 0}, {0x90, 47, 0}, {0x90, 55, 0}, {0x90, 63, 0},
	    {0x90, 71, 0},  {0x90, 79, 12}, {0x90, 87, 0}, {0x90, 95, 0},
	};
	CHECK(visible.toPush == expected);

	auto hidden = core.fromFirmware(twoColumnColors(4, {{8, 0, 255, 0, 0}}));
	CHECK(hidden.toPush.empty());
}

// Columns 8-9 colored while hidden; moving the window right (CC 45) shows them. Every pad, notes 36 to 99, gets a
// color: (8, 0) is the bottom-left pad, note 36, red (48); (9, 7) is the second pad of the top row, note 93, green
// (12).
TEST(SurfacePadColors, MovingTheWindowRepaintsEveryPadFromTheRememberedColors) {
	Core core;
	core.fromFirmware(twoColumnColors(4, {{8, 0, 255, 0, 0}, {9, 7, 0, 255, 0}}));
	auto out = core.fromPush({0xB0, 45, 127});
	int painted[128];
	std::fill(std::begin(painted), std::end(painted), -1);
	int padMessages = 0;
	for (auto const& m : out.toPush) {
		if (m.status == 0x90) {
			padMessages++;
			painted[m.data1] = m.data2;
		}
	}
	CHECK_EQUAL(64, padMessages);
	for (int note = 36; note <= 99; note++) {
		int expected = note == 36 ? 48 : note == 93 ? 12 : 0;
		CHECK_EQUAL_TEXT(expected, painted[note], "note");
	}
}

TEST_GROUP(SurfaceWindow){};

namespace {
bool sent(std::vector<MidiMessage> const& messages, MidiMessage wanted) {
	return std::find(messages.begin(), messages.end(), wanted) != messages.end();
}
} // namespace

// The lit arrow shows which way there is more grid. Push 2 doc, LEDs: a button's LED is a control change to its CC,
// value = palette index; the arrows are CC 44 (left) and 45 (right); the white palette's 127 is white, 0 black.
TEST(SurfaceWindow, TheLitArrowShowsWhichWayThereIsMoreGrid) {
	Core core;
	auto right = core.fromPush({0xB0, 45, 127});
	CHECK(sent(right.toPush, {0xB0, 44, 127}));
	CHECK(sent(right.toPush, {0xB0, 45, 0}));

	auto left = core.fromPush({0xB0, 44, 127});
	CHECK(sent(left.toPush, {0xB0, 44, 0}));
	CHECK(sent(left.toPush, {0xB0, 45, 127}));
}

TEST_GROUP(SurfaceSidebar){};

// Push 2 doc, MIDI Implementation Chart: CC 43 is "scene 1 button" (top) down to CC 36 "scene 8 button"; CC 102-109
// are "track 1-8 button above display". Scene 3 (CC 41) is the third row from the top, y 5; track 3's upper button
// (CC 104) is the same row of the mute column. Deluge: x 16 is the mute (clip status) column, x 17 the audition
// (section) column (session_view.cpp; deluge.cpp padUsesVelocity). Pad::toChar() (pad.cpp): (17, 5) is
// 9 * 5 + 8 + 72 = 125; (16, 5) is 9 * 5 + 8 = 53.
TEST(SurfaceSidebar, SceneButtonsPressTheAuditionColumnAndUpperButtonsTheMuteColumn) {
	Core core;
	CHECK(core.fromPush({0xB0, 41, 127}).toFirmware == Bytes{125});
	CHECK(core.fromPush({0xB0, 104, 127}).toFirmware == Bytes{53});
}

// Buttons release with value 0; the firmware's release is NEXT_PAD_OFF (252) then the pad's byte (deluge.cpp).
TEST(SurfaceSidebar, ReleasingASidebarButtonReleasesItsPad) {
	Core core;
	CHECK(core.fromPush({0xB0, 41, 0}).toFirmware == (Bytes{252, 125}));
	CHECK(core.fromPush({0xB0, 104, 0}).toFirmware == (Bytes{252, 53}));
}

// The firmware sends the sidebar as the ninth column pair: SET_COLOUR_FOR_TWO_COLUMNS + 8 (byte 9), 16 colors, column
// 16 (mute) from y 0 up, then column 17 (audition) (pic.h setColourForTwoColumns(); pad_leds.cpp
// sendOutSidebarColours() calls sortLedsForCol(kDisplayWidth)). Push 2 doc, MIDI Mapping figure: the scene and upper-row
// buttons have RGB LEDs, so a color goes through the same palette entries as a pad (SurfacePalette): red (255, 0, 0)
// is 48, green (0, 255, 0) 12, black 0. Mute (16, 2) red is track 3 above the display, CC 109 - 2 = 107; audition
// (17, 5) green is scene 3, CC 36 + 5 = 41 (as in the presses above). The other 14 buttons are sent black.
TEST(SurfaceSidebar, ASidebarColorLightsTheMatchingSceneOrUpperRowButton) {
	Core core;
	auto out = core.fromFirmware(twoColumnColors(8, {{16, 2, 255, 0, 0}, {17, 5, 0, 255, 0}}));
	CHECK_EQUAL(16, out.toPush.size());
	CHECK(sent(out.toPush, {0xB0, 107, 48}));
	CHECK(sent(out.toPush, {0xB0, 41, 12}));
	CHECK(sent(out.toPush, {0xB0, 102, 0}));
	CHECK(sent(out.toPush, {0xB0, 36, 0}));
}

// start() is the core's "the Push 2 is (re)initialized": the I/O calls it each time the Push 2 is opened, at boot or
// after it was plugged back in, and the Push 2's button LEDs then show nothing the core sent before. So start() sends
// every remembered sidebar color again: the 16 sidebar buttons, mute (16, 2) red on CC 107 among them.
TEST(SurfaceSidebar, StartResendsTheRememberedSidebarColors) {
	Core core;
	core.fromFirmware(twoColumnColors(8, {{16, 2, 255, 0, 0}, {17, 5, 0, 255, 0}}));
	auto out = core.start();
	CHECK_EQUAL(16, out.toPush.size());
	CHECK(sent(out.toPush, {0xB0, 107, 48}));
	CHECK(sent(out.toPush, {0xB0, 41, 12}));
}

// The sidebar message is 49 bytes like any column pair (pic.h setColourForTwoColumns(): the message byte, then
// kDisplayHeight * 2 = 16 RGB colors), so its color bytes are never read as messages. Mute (16, 0) is (248, 223, 0):
// 248 is SELECT_OLED and 223 the PLAY LED's SET_LED_ON, but here they are a color, levels 3 3 0, entry 60. The real
// 223 after it lights play once (green, 126), and no OLED acknowledgement goes back.
TEST(SurfaceSidebar, TheParserStaysInStepOverASidebarMessage) {
	Core core;
	Bytes bytes = twoColumnColors(8, {{16, 0, 248, 223, 0}});
	bytes.push_back(223);
	auto out = core.fromFirmware(bytes);
	CHECK(out.toFirmware.empty());
	CHECK_EQUAL(17, out.toPush.size());
	CHECK(sent(out.toPush, {0xB0, 109, 60}));
	CHECK((out.toPush.back() == MidiMessage{0xB0, 85, 126}));
}

TEST_GROUP(SurfaceButtons){};

// Push 2 doc, MIDI Implementation Chart: CC 85 is the "play button"; Buttons: press value 127, release 0.
// Deluge: PLAY is at (8, 3) (playButtonCoord, definitions_cxx.hpp), its byte 9 * (y + 16) + x = 179 (button.h
// fromCartesian); a release is NEXT_PAD_OFF (252) then the byte (deluge.cpp). Its LED is x + 9 * y = 35
// (indicator_leds.h fromCartesian, NUM_LED_COLS 9): SET_LED_ON is 188 + 35 = 223, SET_LED_OFF 152 + 35 = 187
// (pic.h). On the Push 2, a button LED is a control change to its CC; play's lit color is green, 126 (below).
TEST(SurfaceButtons, PlayPressesAndReleasesTheDelugePlayButtonAndShowsItsLed) {
	Core core;
	CHECK(core.fromPush({0xB0, 85, 127}).toFirmware == Bytes{179});
	CHECK(core.fromPush({0xB0, 85, 0}).toFirmware == (Bytes{252, 179}));
	CHECK((core.fromFirmware(Bytes{223}).toPush == std::vector<MidiMessage>{{0xB0, 85, 126}}));
	CHECK((core.fromFirmware(Bytes{187}).toPush == std::vector<MidiMessage>{{0xB0, 85, 0}}));
}

// Push 2 doc, MIDI Mapping figure: the play button (CC 85) has an RGB LED, so its value is an RGB palette index; Default
// Color Palettes: 126 is green (0, 255, 0), 0 black. The Deluge's PLAY LED is 35: SET_LED_ON 223, SET_LED_OFF 187
// (as above).
TEST(SurfaceButtons, ALitPlayLedIsGreenAndUnlitIsOff) {
	Core core;
	CHECK((core.fromFirmware(Bytes{223}).toPush == std::vector<MidiMessage>{{0xB0, 85, 126}}));
	CHECK((core.fromFirmware(Bytes{187}).toPush == std::vector<MidiMessage>{{0xB0, 85, 0}}));
}

// Push 2 doc, MIDI Mapping figure: record (CC 86), automate (CC 89) and the track buttons below the display (CC 20-27)
// have RGB LEDs; Default Color Palettes: 127 is red, 122 white. Deluge (definitions_cxx.hpp, indicator_leds.h
// fromCartesian, x + 9 * y): RECORD (8, 2) is LED 26, SET_LED_ON 188 + 26 = 214; LEARN (7, 0), on automate, is LED 7,
// 195; SYNTH (5, 0), on track 3 below the display (CC 22), is LED 5, 193.
TEST(SurfaceButtons, ALitRecordLedIsRedAndOtherRgbButtonsAreWhite) {
	Core core;
	CHECK((core.fromFirmware(Bytes{214}).toPush == std::vector<MidiMessage>{{0xB0, 86, 127}}));
	CHECK((core.fromFirmware(Bytes{195}).toPush == std::vector<MidiMessage>{{0xB0, 89, 122}}));
	CHECK((core.fromFirmware(Bytes{193}).toPush == std::vector<MidiMessage>{{0xB0, 22, 122}}));
}

// Push 2 doc, MIDI Mapping figure: shift (CC 49) has a white LED, whose value is a brightness; Default Color Palettes:
// white 127 is the brightest (128). SHIFT (8, 0) is LED 8, SET_LED_ON 196.
TEST(SurfaceButtons, ALitWhiteButtonKeepsFullBrightness) {
	Core core;
	CHECK((core.fromFirmware(Bytes{196}).toPush == std::vector<MidiMessage>{{0xB0, 49, 127}}));
}

TEST_GROUP(SurfaceEncoders){};

// The Deluge's encoders are not on the PIC link (hid/encoders.cpp reads their pins), so a turn comes out as detents
// for a named Deluge encoder, positive clockwise. Push 2 doc, Encoders, examples: CC 14 value 124 is "tempo encoder
// turned left by 4 steps", CC 79 value 10 "master encoder turned right by 10 steps". The tempo encoder is detented, a
// step a detent; the master encoder is smooth, 8 steps a detent (SurfaceEncoders below), so 10 steps are 1.
TEST(SurfaceEncoders, ATurnIsThatManyDetentsOfTheMappedEncoderInTheSameDirection) {
	Core core;
	CHECK((core.fromPush({0xB0, 14, 124}).encoderTurns == std::vector<EncoderTurn>{{DelugeEncoder::TEMPO, -4}}));
	CHECK((core.fromPush({0xB0, 79, 10}).encoderTurns == std::vector<EncoderTurn>{{DelugeEncoder::SELECT, 1}}));
}

// Push 2 doc, Encoders: "The total step count sent for a 360° turn is approx. 210, except for the detented tempo
// encoder, where one turn is 18 steps." A track encoder's steps are divided down, one Deluge detent per 8 steps
// (surface_mapping): track 1 (CC 71), the upper gold knob, sends 7 steps right (value 7), no detent; one more (value 1)
// is the first. 8 steps left (value 128 - 8 = 120) are one detent left.
TEST(SurfaceEncoders, EightTrackEncoderStepsAreOneDetent) {
	Core core;
	CHECK(core.fromPush({0xB0, 71, 7}).encoderTurns.empty());
	CHECK((core.fromPush({0xB0, 71, 1}).encoderTurns == std::vector<EncoderTurn>{{DelugeEncoder::MOD_1, 1}}));

	Core left;
	CHECK((left.fromPush({0xB0, 71, 120}).encoderTurns == std::vector<EncoderTurn>{{DelugeEncoder::MOD_1, -1}}));
}

// Steps short of a detent carry to the next message: 5 then 5 right on track 2 (CC 72, the lower gold knob) are one
// detent. A turn the other way drops the steps carried, so a reversal starts counting from 0: 5 right, then 3 left
// (value 125) and 5 left (value 123), 8 left in all, are one detent left, where carrying the 5 would give none.
TEST(SurfaceEncoders, StepsCarryAcrossMessagesAndAReversalStartsAgain) {
	Core core;
	CHECK(core.fromPush({0xB0, 72, 5}).encoderTurns.empty());
	CHECK((core.fromPush({0xB0, 72, 5}).encoderTurns == std::vector<EncoderTurn>{{DelugeEncoder::MOD_0, 1}}));

	Core reversed;
	CHECK(reversed.fromPush({0xB0, 72, 5}).encoderTurns.empty());
	CHECK(reversed.fromPush({0xB0, 72, 125}).encoderTurns.empty());
	CHECK((reversed.fromPush({0xB0, 72, 123}).encoderTurns == std::vector<EncoderTurn>{{DelugeEncoder::MOD_0, -1}}));
}

// Push 2 doc, Encoders: 1-63 is right, 127-64 left, so 0 is no movement. It sends no turn on the tempo encoder (a
// step a detent) or a track encoder, and leaves the steps carried alone: 5 right, 0, 3 right on track 7 (CC 77,
// horizontal) are one detent.
TEST(SurfaceEncoders, AValueOfZeroSendsNoTurn) {
	Core core;
	CHECK(core.fromPush({0xB0, 14, 0}).encoderTurns.empty());
	CHECK(core.fromPush({0xB0, 77, 5}).encoderTurns.empty());
	CHECK(core.fromPush({0xB0, 77, 0}).encoderTurns.empty());
	CHECK((core.fromPush({0xB0, 77, 3}).encoderTurns == std::vector<EncoderTurn>{{DelugeEncoder::SCROLL_X, 1}}));
}

TEST_GROUP(SurfaceDisplay){};

namespace {
// Spike 01 (push2-seq spikes/01-push2-on-unoq/push2_display_test.py), from the Push 2 doc's display chapter: 160
// lines of 2048 bytes (960 pixels, 2 bytes each, little-endian, then 128 filler bytes), every line XORed with
// E7 F3 E7 FF repeating. White (0xFFFF) on the wire is 18 0C at a line offset that is a multiple of 4, 18 00 two
// bytes on; black (0x0000) is the mask itself.
constexpr size_t kLineBytes = 2048;
constexpr uint8_t kMask[4] = {0xE7, 0xF3, 0xE7, 0xFF};
size_t at(int line, int pixel) {
	return line * kLineBytes + pixel * 2;
}
bool white(Bytes const& frame, int line, int pixel) {
	size_t i = at(line, pixel);
	return (frame[i] ^ kMask[i % 4]) == 0xFF && (frame[i + 1] ^ kMask[(i + 1) % 4]) == 0xFF;
}
} // namespace

// The OLED image is 6 rows of 128 bytes, each byte 8 pixels down from bit 0 (Canvas::drawPixel(), canvas.cpp; 768
// bytes, the DMA transfer in oled.cpp). Scaled 3x it is 384x144, centered in 960x160 from (288, 8). Lit, so that no
// flip or rotation matches: OLED (0, 0), (1, 0) to its right and (0, 9) below. On the display: pixels 288-290 and
// 291-293 on lines 8-10, and pixels 288-290 on lines 35-37; 27 in all, every other pixel black.
TEST(SurfaceDisplay, AnOledFrameIsAPush2FrameScaledAndCenteredWithTheMaskApplied) {
	uint8_t oled[6 * 128] = {};
	oled[0] = 0x01;   // (0, 0)
	oled[1] = 0x01;   // (1, 0)
	oled[128] = 0x02; // (0, 9): second row of bytes, bit 1
	Bytes frame = surface::displayFrame(oled);

	CHECK_EQUAL(160 * 2048, frame.size());
	// Literal wire bytes, as spike 01's selftest checks them
	CHECK_EQUAL(0x18, frame[at(8, 288)]);
	CHECK_EQUAL(0x0C, frame[at(8, 288) + 1]);
	CHECK_EQUAL(0x18, frame[at(8, 289)]);
	CHECK_EQUAL(0x00, frame[at(8, 289) + 1]);
	CHECK_EQUAL(0xE7, frame[at(8, 287)]);
	CHECK_EQUAL(0xFF, frame[at(8, 287) + 1]);
	CHECK_EQUAL(0xE7, frame[at(7, 288)]);
	CHECK_EQUAL(0xF3, frame[at(7, 288) + 1]);
	CHECK_EQUAL(0xE7, frame[1920]); // the first line's filler, zero before the mask
	CHECK_EQUAL(0xF3, frame[1921]);
	CHECK_EQUAL(0xE7, frame[1922]);
	CHECK_EQUAL(0xFF, frame[1923]);

	auto lit = [](int line, int pixel) {
		bool const topRow = line >= 8 && line <= 10 && pixel >= 288 && pixel <= 293;
		bool const lower = line >= 35 && line <= 37 && pixel >= 288 && pixel <= 290;
		return topRow || lower;
	};
	int wrong = 0;
	for (int line = 0; line < 160; line++) {
		for (int pixel = 0; pixel < 960; pixel++) {
			wrong += white(frame, line, pixel) != lit(line, pixel);
		}
	}
	CHECK_EQUAL(0, wrong);
}

TEST_GROUP(SurfaceOledHandshake){};

// On the host the OLED's frames are copied as the firmware queues them, so it never selects the OLED over the PIC link
// (docs/adr/0001). The core answers SELECT_OLED (248) and DESELECT_OLED (249) with nothing: a stray 248 or 249 read
// by the firmware would be taken for an acknowledgement (deluge.cpp: value == oledWaitingForMessage).
TEST(SurfaceOledHandshake, SelectAndDeselectGetNoAnswer) {
	Core core;
	CHECK(core.fromFirmware(Bytes{248}).toFirmware.empty());
	CHECK(core.fromFirmware(Bytes{249}).toFirmware.empty());
}

TEST_GROUP(SurfaceFirmwareMessages){};

// The firmware's bytes reach the core in whatever pieces the serial tap hands over: a color message split in two is
// one message. Column 2's bottom pad red is note 38, 48 (as in SurfacePadColors).
TEST(SurfaceFirmwareMessages, AColorMessageSplitAcrossTwoCallsIsOneMessage) {
	Core core;
	Bytes message = twoColumnColors(1, {{2, 0, 255, 0, 0}});
	auto first = core.fromFirmware(std::span<const uint8_t>(message).first(20));
	auto second = core.fromFirmware(std::span<const uint8_t>(message).subspan(20));
	CHECK(first.toPush.empty());
	CHECK_EQUAL(16, second.toPush.size());
	CHECK(sent(second.toPush, {0x90, 38, 48}));
}

// Messages with argument bytes are taken whole, so an argument is never read as a message. The firmware's start-up
// (deluge.cpp deluge_main()): enableOLED 247; setDebounce(20) 18 20; setRefreshTime(23) 19 23;
// setMinInterruptInterval(8) 244 8; setFlashLength(6) 23 6; setUARTSpeed() 225 19 (4 MHz / 200 kHz - 0.5). The
// arguments 20 and 8 are also a gold knob and a color message's first bytes. Then SET_LED_ON (188) for the shift
// button's LED, index 8 (x 8 + 9 * y 0, shiftButtonCoord), taken alone: shift is Push 2 CC 49 (as in SurfaceButtons).
TEST(SurfaceFirmwareMessages, TheStartUpSequenceIsTakenWhole) {
	Core core;
	auto out = core.fromFirmware(Bytes{247, 18, 20, 19, 23, 244, 8, 23, 6, 225, 19, 196});
	CHECK(out.toFirmware.empty());
	CHECK_EQUAL(1, out.toPush.size());
	CHECK_EQUAL(0xB0, out.toPush[0].status);
	CHECK_EQUAL(49, out.toPush[0].data1);
}

// SET_GOLD_KNOB_0_INDICATORS (20) carries kNumGoldKnobIndicatorLEDs = 4 brightness bytes (pic.h,
// definitions_cxx.hpp): 248 and 200 among them are brightnesses, not an OLED select or an LED.
TEST(SurfaceFirmwareMessages, AGoldKnobsBrightnessesAreNotReadAsMessages) {
	Core core;
	auto out = core.fromFirmware(Bytes{20, 248, 200, 0, 0});
	CHECK(out.toFirmware.empty());
	CHECK(out.toPush.empty());
}

TEST_GROUP(SurfacePalette){};

namespace {
// Push 2 doc, General Sysex Format: F0, Ableton's ID 00 21 1D, device 01, model 01, the command ID, its arguments, F7.
Bytes sysex(Bytes const& idAndArguments) {
	Bytes bytes{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01};
	bytes.insert(bytes.end(), idAndArguments.begin(), idAndArguments.end());
	bytes.push_back(0xF7);
	return bytes;
}
// Push 2 doc, Get LED Color Palette Entry (0x04): the reply is the index, then r, g, b and w, each a 7-bit LSB and
// the high bit. The values here stand for whatever the Push 2 holds: r, g, b all `level`, w `white`, each below 128.
Bytes entryReply(uint8_t index, uint8_t level, uint8_t white) {
	return sysex({0x04, index, level, 0, level, 0, level, 0, white, 0});
}
} // namespace

// The doc gives only some default palette entries ("Default Color Palettes (subset)") and says to read the rest with
// Get LED Color Palette Entry (0x04), so the core reads every entry it will change before changing it. Push 2 doc,
// General Command Format: "Before sending the next command the host should wait for the reply", so one at a time:
// start asks for entry 1, and entry 1's reply asks for entry 2.
TEST(SurfacePalette, StartupReadsEachEntryItWillChangeOneAtATime) {
	Core core;
	CHECK((core.start().sysexToPush == std::vector<Bytes>{sysex({0x04, 1})}));
	CHECK((core.fromPushSysex(entryReply(1, 10, 20)).sysexToPush == std::vector<Bytes>{sysex({0x04, 2})}));
}

// Once entry 63 is read, every entry 1-63 is set to its Deluge color, then the palette is reapplied once (Push 2 doc,
// RGB LED Color Processing: "After modifiying palette entries, the host should send the 'Reapply Color Palette'
// sysex command", ID 0x05, no arguments). The Deluge colors (surface_mapping) are 4 levels a channel, 0 40 120 255,
// entry 16 r + 4 g + b by level. Set LED Color Palette Entry (0x03): the index, then r, g, b, w, each the low 7 bits
// and the high bit (the doc's example: 255 is 7F 01). 40 is 28 00, 120 is 78 00. White is left as read, so entry i,
// read with w = i, keeps w = i. Entry 48 is (255, 0, 0); 21 is (40, 40, 40); 42 is (120, 120, 120); 63 is
// (255, 255, 255).
TEST(SurfacePalette, StartupSetsEachEntryToItsDelugeColorThenReappliesOnce) {
	Core core;
	core.start();
	for (uint8_t i = 1; i < 63; i++) {
		core.fromPushSysex(entryReply(i, 10, i));
	}
	auto out = core.fromPushSysex(entryReply(63, 10, 63));
	CHECK_EQUAL(64, out.sysexToPush.size());
	CHECK((out.sysexToPush[47] == sysex({0x03, 48, 0x7F, 1, 0, 0, 0, 0, 48, 0})));
	CHECK((out.sysexToPush[20] == sysex({0x03, 21, 0x28, 0, 0x28, 0, 0x28, 0, 21, 0})));
	CHECK((out.sysexToPush[41] == sysex({0x03, 42, 0x78, 0, 0x78, 0, 0x78, 0, 42, 0})));
	CHECK((out.sysexToPush[62] == sysex({0x03, 63, 0x7F, 1, 0x7F, 1, 0x7F, 1, 63, 0})));
	CHECK((out.sysexToPush[63] == sysex({0x05})));
}

// The Set for each entry 1-63 carries the levels 0 40 120 255, entry 16 r + 4 g + b by level. As Set LED Color
// Palette Entry bytes (low 7 bits, high bit): 0 is 00 00, 40 is 28 00, 120 is 78 00, 255 is 7F 01. Entry i is read
// with w = i, kept as read.
TEST(SurfacePalette, TheSetForEachEntryCarriesTheLevels0And40And120And255) {
	Core core;
	core.start();
	for (uint8_t i = 1; i < 63; i++) {
		core.fromPushSysex(entryReply(i, 10, i));
	}
	auto out = core.fromPushSysex(entryReply(63, 10, 63));
	constexpr uint8_t kLevelBytes[4][2] = {{0x00, 0}, {0x28, 0}, {0x78, 0}, {0x7F, 1}};
	for (uint8_t i = 1; i <= 63; i++) {
		auto const* r = kLevelBytes[i / 16];
		auto const* g = kLevelBytes[i / 4 % 4];
		auto const* b = kLevelBytes[i % 4];
		CHECK((out.sysexToPush[i - 1] == sysex({0x03, i, r[0], r[1], g[0], g[1], b[0], b[1], i, 0})));
	}
}

// A pad color goes to the reprogrammed entry nearest it, each channel to the nearest of 0 40 120 255: orange
// (170, 85, 0) is levels 2 2 0, entry 16 * 2 + 4 * 2 = 40, and (100, 30, 200) levels 2 1 3, entry 39. The nearest of
// the 7 stock colors would be red 127 for the first and blue 125 for the second. Pad (0, 0) is note 36, (0, 1) note 44.
TEST(SurfacePalette, APadColorIsSentAsItsReprogrammedEntry) {
	Core core;
	auto out = core.fromFirmware(twoColumnColors(0, {{0, 0, 170, 85, 0}, {0, 1, 100, 30, 200}}));
	CHECK(sent(out.toPush, {0x90, 36, 40}));
	CHECK(sent(out.toPush, {0x90, 44, 39}));
}

// A dim Deluge color stays visible: each channel goes to the nearest of 0 40 120 255, so red 30 is level 1 (10 from
// 40, 30 from 0), entry 16, not black. 20, halfway between 0 and 40, goes to the brighter level, so (20, 0, 0) is
// entry 16 too. Pad (0, 0) is note 36, (0, 1) note 44.
TEST(SurfacePalette, ADimColorIsSentAsANonBlackEntry) {
	Core core;
	auto out = core.fromFirmware(twoColumnColors(0, {{0, 0, 30, 0, 0}, {0, 1, 20, 0, 0}}));
	CHECK(sent(out.toPush, {0x90, 36, 16}));
	CHECK(sent(out.toPush, {0x90, 44, 16}));
}

// At a clean exit each changed entry is set back to exactly what was read from it, high bits included, then the
// palette is reapplied once, so the Push 2 shows Ableton's colors again. Entry 1 is read as r 255 (7F 01), g 16,
// b 160 (20 01), w 48; entry i otherwise as r = g = b = w = i.
TEST(SurfacePalette, ShutdownSetsEachEntryBackAsReadThenReappliesOnce) {
	Core core;
	core.start();
	core.fromPushSysex(sysex({0x04, 1, 0x7F, 1, 0x10, 0, 0x20, 1, 0x30, 0}));
	for (uint8_t i = 2; i <= 63; i++) {
		core.fromPushSysex(entryReply(i, i, i));
	}
	auto out = core.stop();
	CHECK_EQUAL(64, out.sysexToPush.size());
	CHECK((out.sysexToPush[0] == sysex({0x03, 1, 0x7F, 1, 0x10, 0, 0x20, 1, 0x30, 0})));
	CHECK((out.sysexToPush[62] == sysex({0x03, 63, 63, 0, 63, 0, 63, 0, 63, 0})));
	CHECK((out.sysexToPush[63] == sysex({0x05})));
}

// Stopped before startup changed the palette (here only entry 1 was read), there is nothing to put back: setting the
// entries from what was never read would leave Ableton's palette black until the Push 2 is power-cycled.
TEST(SurfacePalette, ShutdownBeforeThePaletteWasSetLeavesItAlone) {
	Core core;
	core.start();
	core.fromPushSysex(entryReply(1, 10, 20));
	CHECK(core.stop().sysexToPush.empty());
}

// The white value's high bit is carried both ways: entry 1 is read with w 200, 48 1 (200 - 128 = 72 = 0x48, high bit
// 1), and both its Set (color (0, 0, 40), b 28 00) and its restore keep 48 01. The 63 Sets go out for entries 1 to 63
// in order: the index is the byte after the command ID (header 6 bytes, ID at 6, index at 7).
TEST(SurfacePalette, WhitesHighBitIsKeptAndTheSetsGoOutInEntryOrder) {
	Core core;
	core.start();
	core.fromPushSysex(sysex({0x04, 1, 0x10, 0, 0x20, 0, 0x30, 0, 0x48, 1}));
	for (uint8_t i = 2; i < 63; i++) {
		core.fromPushSysex(entryReply(i, 10, i));
	}
	auto out = core.fromPushSysex(entryReply(63, 10, 63));
	CHECK((out.sysexToPush[0] == sysex({0x03, 1, 0, 0, 0, 0, 0x28, 0, 0x48, 1})));
	for (int k = 0; k < 63; k++) {
		CHECK_EQUAL(0x03, out.sysexToPush[k][6]);
		CHECK_EQUAL(k + 1, out.sysexToPush[k][7]);
	}
	CHECK((core.stop().sysexToPush[0] == sysex({0x03, 1, 0x10, 0, 0x20, 0, 0x30, 0, 0x48, 1})));
}

// After start() asks for entry 1, only entry 1's reply counts. Ignored, each sending nothing: a reply for an entry not
// asked for (2), entries out of the range read (0, 64), one a byte short, one whose header isn't Ableton's (byte 3
// 1E, not 1D; Push 2 doc, General Sysex Format) and one not ending in F7. Then entry 1's own reply asks for entry 2.
TEST(SurfacePalette, AReplyIsTakenOnlyForTheEntryAskedFor) {
	Core core;
	core.start();
	CHECK(core.fromPushSysex(entryReply(2, 10, 20)).sysexToPush.empty());
	CHECK(core.fromPushSysex(entryReply(0, 10, 20)).sysexToPush.empty());
	CHECK(core.fromPushSysex(entryReply(64, 10, 20)).sysexToPush.empty());
	CHECK(core.fromPushSysex(sysex({0x04, 1, 10, 0, 10, 0, 10, 0, 20})).sysexToPush.empty());
	Bytes otherMaker = entryReply(1, 10, 20);
	otherMaker[3] = 0x1E;
	CHECK(core.fromPushSysex(otherMaker).sysexToPush.empty());
	Bytes unterminated = entryReply(1, 10, 20);
	unterminated.back() = 0x00;
	CHECK(core.fromPushSysex(unterminated).sysexToPush.empty());
	CHECK((core.fromPushSysex(entryReply(1, 10, 20)).sysexToPush == std::vector<Bytes>{sysex({0x04, 2})}));
}

// The Push 2 opened again without a power cycle still holds the Deluge colors, so reading it again would save those as
// the entries to put back. Once all 63 entries are read, a later start() reads nothing: it sets the 63 entries and
// reapplies at once (64 messages, no Get), and stop() still puts back the first values read (entry i read as i).
TEST(SurfacePalette, ALaterStartSetsThePaletteWithoutReadingItAgain) {
	Core core;
	core.start();
	for (uint8_t i = 1; i <= 63; i++) {
		core.fromPushSysex(entryReply(i, i, i));
	}
	auto again = core.start();
	CHECK_EQUAL(64, again.sysexToPush.size());
	CHECK((again.sysexToPush[0] == sysex({0x03, 1, 0, 0, 0, 0, 0x28, 0, 1, 0})));
	CHECK((again.sysexToPush[63] == sysex({0x05})));
	auto out = core.stop();
	CHECK((out.sysexToPush[0] == sysex({0x03, 1, 1, 0, 1, 0, 1, 0, 1, 0})));
	CHECK((out.sysexToPush[62] == sysex({0x03, 63, 63, 0, 63, 0, 63, 0, 63, 0})));
}

// stop() ends the palette work: a reply that arrives after it (here entry 1's, stop() having come mid-read) asks for
// nothing more, and once stop() has put the palette back, a second stop() has nothing to put back.
TEST(SurfacePalette, AfterStopALateReplyOrASecondStopSendsNothing) {
	Core reading;
	reading.start();
	reading.stop();
	CHECK(reading.fromPushSysex(entryReply(1, 10, 20)).sysexToPush.empty());

	Core core;
	core.start();
	for (uint8_t i = 1; i <= 63; i++) {
		core.fromPushSysex(entryReply(i, 10, i));
	}
	CHECK_EQUAL(64, core.stop().sysexToPush.size());
	CHECK(core.stop().sysexToPush.empty());
}

int main(int argc, char** argv) {
	return CommandLineTestRunner::RunAllTests(argc, argv);
}
