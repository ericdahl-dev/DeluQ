// The front panel over the PIC link (front_panel::PicFrontPanel, ../firmware/front_panel.h), through its verbs and its
// mirror, with a port that stands in for the PIC's Plug and the encoders' pins: it keeps what the panel sends the
// firmware, hands over what a test says the firmware sent, and takes as much as the firmware's buffer has room for.
//
// Sources for the expected values: the firmware's own encoding, cited by file (pic.h PIC::Message and Response,
// hid/button.h, hid/matrix/pad.cpp).
#include "CppUTest/TestHarness.h"
#include "front_panel.h"
#include <algorithm>
#include <optional>
#include <variant>
#include <vector>

using front_panel::Button;
using front_panel::Changes;
using front_panel::Encoder;
using front_panel::Pad;
using front_panel::PicFrontPanel;
using front_panel::PicPort;
using front_panel::Rgb;

namespace {
using Bytes = std::vector<uint8_t>;

/// What the panel sent the firmware, a PIC byte, an encoder turn or a command, in order.
struct Turned {
	Encoder encoder;
	int detents;
	bool operator==(Turned const&) const = default;
};
/// A command, with the song it was posted for.
struct Commanded {
	command_path::Command command;
	uint32_t song;
	bool operator==(Commanded const&) const = default;
};
using Sent = std::variant<uint8_t, Turned, Commanded>;

struct FakePort : PicPort {
	std::vector<Sent> sent;          ///< What reached the firmware, in order
	Bytes fromFirmware;              ///< What the firmware has sent and the panel not yet drained
	size_t room = 1000;              ///< How many more bytes the firmware's buffer takes
	size_t lost = 0;                 ///< Bytes to say were lost at the next exchange
	std::optional<front_panel::OledFrame> frame;

	Moved exchange(std::span<uint8_t const> toFirmware, std::span<uint8_t> out) override {
		size_t const queued = std::min(room, toFirmware.size());
		for (size_t i = 0; i < queued; i++) {
			sent.emplace_back(toFirmware[i]);
		}
		room -= queued;
		size_t const drained = std::min(out.size(), fromFirmware.size());
		std::copy_n(fromFirmware.begin(), drained, out.begin());
		fromFirmware.erase(fromFirmware.begin(), fromFirmware.begin() + std::ptrdiff_t(drained));
		Moved moved{queued, drained, lost};
		lost = 0;
		return moved;
	}
	bool takeFrame(front_panel::OledFrame& out) override {
		if (!frame) {
			return false;
		}
		out = *frame;
		frame.reset();
		return true;
	}
	void turn(Encoder encoder, int detents) override { sent.emplace_back(Turned{encoder, detents}); }
	bool takesAtOnce = true;    ///< Whether the firmware does a command that holds as it is sent
	uint32_t playing = 1;       ///< The song that plays
	bool commandsFull = false;  ///< Whether there is no room for a command
	uint32_t song() const override { return playing; }
	bool command(command_path::Command const& command, uint32_t song) override {
		if (!commandsFull) {
			sent.emplace_back(Commanded{command, song});
			holds = !takesAtOnce && command_path::ruleOf(command).holdsWhatFollows;
		}
		return !commandsFull;
	}
	bool holds = false; ///< Whether a command sent holds back what follows it
	bool commandHolds() override { return holds; }

	Bytes bytes() const {
		Bytes b;
		for (auto const& s : sent) {
			if (auto const* byte = std::get_if<uint8_t>(&s)) {
				b.push_back(*byte);
			}
		}
		return b;
	}
};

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

TEST_GROUP(FrontPanelPresses){};

// A press is the pad's byte alone, a release NEXT_PAD_OFF (252, pic.h) then the byte (deluge.cpp
// readButtonsAndPadsUnqueued). Pad (3, 2), from Pad::toChar() (pad.cpp): 9 * y + x / 2 = 19, plus 9 * kDisplayHeight
// = 72 as x is odd: 91. Pad (2, 2): 19. Sidebar pad (17, 5), the audition column: 9 * 5 + 8 + 72 = 125; (16, 5): 53.
TEST(FrontPanelPresses, APadPressIsItsByteAndAReleaseIsNextPadOffThenTheByte) {
	FakePort port;
	PicFrontPanel panel(port);
	panel.press(Pad{3, 2});
	panel.release(Pad{3, 2});
	panel.press(Pad{2, 2});
	panel.press(Pad{17, 5});
	panel.press(Pad{16, 5});
	panel.pump();
	CHECK((port.bytes() == Bytes{91, 252, 91, 19, 125, 53}));
}

// A button's byte is button::fromCartesian() (hid/button.h): 9 * (y + 2 * kDisplayHeight) + x. Play is {8, 3}
// (playButtonCoord): 9 * 19 + 8 = 179; its release 252, 179.
TEST(FrontPanelPresses, AButtonPressIsItsByteAndAReleaseIsNextPadOffThenTheByte) {
	FakePort port;
	PicFrontPanel panel(port);
	panel.press(Button{8, 3});
	panel.release(Button{8, 3});
	panel.pump();
	CHECK((port.bytes() == Bytes{179, 252, 179}));
}

// pic.h PIC::Response::NO_PRESSES_HAPPENING, a byte alone; behind the releases asked for before it.
TEST(FrontPanelPresses, NothingHeldIsItsByteBehindTheReleases) {
	FakePort port;
	PicFrontPanel panel(port);
	panel.release(Pad{3, 2});
	panel.nothingHeld();
	panel.pump();
	CHECK_EQUAL(3, port.sent.size());
	CHECK(port.sent.front() == Sent(uint8_t(252)));
	CHECK(port.sent.back() == Sent(uint8_t(254)));
}

// Nothing reaches the firmware before pump(): the verbs wait, in order.
TEST(FrontPanelPresses, NothingIsSentBeforeThePump) {
	FakePort port;
	PicFrontPanel panel(port);
	panel.press(Button{8, 3});
	panel.turn(Encoder::TEMPO, 1);
	CHECK(port.sent.empty());
}

// A scroll keeps its place among the presses, so the firmware knows of a Shift pressed before it: SHIFT is {8, 0}
// (shiftButtonCoord), byte 9 * 16 + 8 = 152, its release 252 then 152. With no room for the press, the scroll waits
// behind it.
// Between two pumps: what waits goes, in the same order and held back by the same things, and what the firmware has sent
// stays for the pump.
TEST(FrontPanelPresses, SendSendsWhatWaitsInOrderAndReadsNothing) {
	FakePort port;
	PicFrontPanel panel(port);
	port.fromFirmware = twoColumnColors(0, {{0, 0, 1, 2, 3}});
	port.takesAtOnce = false;
	panel.press(Pad{3, 2});
	panel.turn(Encoder::TEMPO, 1);
	panel.press(Pad{2, 0});
	panel.scroll(front_panel::Scroll::bar, 1);
	panel.press(Pad{0, 0});
	panel.send();
	CHECK((port.sent == std::vector<Sent>{uint8_t(91), Turned{Encoder::TEMPO, 1}, uint8_t(1),
	                                       Commanded{command_path::ScrollBy{front_panel::Scroll::bar, 1}, 1}}));
	CHECK_EQUAL(49u, port.fromFirmware.size());
	CHECK((panel.mirror().pads[0][0] == Rgb{0, 0, 0}));
	port.holds = false; // taken
	panel.send();
	CHECK((port.sent.back() == Sent{uint8_t(0)}));
	CHECK_EQUAL(16u, panel.pump().pads.size()); // the firmware's colors, both columns
}

TEST(FrontPanelPresses, AScrollWaitsItsTurnBehindThePressesBeforeIt) {
	FakePort port;
	PicFrontPanel panel(port);
	port.room = 0;
	panel.press(Button{8, 0});
	panel.scroll(front_panel::Scroll::bar, 1);
	panel.release(Button{8, 0});
	panel.pump();
	CHECK(port.sent.empty());
	port.room = 10;
	panel.pump();
	CHECK((port.sent
	       == std::vector<Sent>{uint8_t(152), Commanded{command_path::ScrollBy{front_panel::Scroll::bar, 1}, 1}, uint8_t(252), uint8_t(152)}));
}

// What follows a scroll waits until the firmware has taken it, so the firmware reads no press asked for after it
// first: a pad pressed just after Page is the pad's own press, not a held pad that turns Page into an edit. The pad's
// byte and the turn behind it go once the firmware has the scroll.
TEST(FrontPanelPresses, WhatFollowsAScrollWaitsUntilTheFirmwareTakesIt) {
	FakePort port;
	PicFrontPanel panel(port);
	port.takesAtOnce = false;
	panel.scroll(front_panel::Scroll::bar, 1);
	panel.press(Pad{0, 0});
	panel.turn(Encoder::SCROLL_X, 1);
	panel.pump();
	CHECK((port.sent == std::vector<Sent>{Commanded{command_path::ScrollBy{front_panel::Scroll::bar, 1}, 1}}));
	CHECK(panel.scrollWaiting());
	port.holds = false; // Taken
	panel.pump();
	CHECK_EQUAL(3u, port.sent.size());
	CHECK((port.sent[2] == Sent{Turned{Encoder::SCROLL_X, 1}}));
	CHECK_FALSE(panel.scrollWaiting());
}

// A scroll held behind a full PIC buffer hasn't been asked for yet, but is waiting all the same.
TEST(FrontPanelPresses, AScrollBehindAFullBufferIsWaiting) {
	FakePort port;
	PicFrontPanel panel(port);
	port.room = 0;
	panel.press(Button{8, 0});
	panel.scroll(front_panel::Scroll::screen, -1);
	panel.pump();
	CHECK(port.sent.empty());
	CHECK(panel.scrollWaiting());
}

// A call in turn (note repeat's pads, which reach the firmware through the repeater's ring) comes at the pump, once the
// bytes asked for before it are queued for the firmware, and before those asked for after it: Shift (152) before it,
// a pad (0) after.
TEST(FrontPanelPresses, ACallInTurnComesOnceTheBytesBeforeItAreQueued) {
	FakePort port;
	PicFrontPanel panel(port);
	std::vector<Sent> sentAtCall;
	bool called = false;
	panel.press(Button{8, 0});
	panel.inTurn([&] {
		called = true;
		sentAtCall = port.sent;
	});
	panel.press(Pad{0, 0});
	CHECK_FALSE(called);
	panel.pump();
	CHECK(called);
	CHECK((sentAtCall == std::vector<Sent>{uint8_t(152)}));
	CHECK((port.bytes() == Bytes{152, 0}));
}

// Behind a press the firmware has no room for, or a scroll it hasn't taken, a call in turn waits.
TEST(FrontPanelPresses, ACallInTurnWaitsBehindAFullBufferAndAScroll) {
	FakePort port;
	PicFrontPanel panel(port);
	int calls = 0;
	port.room = 0;
	port.takesAtOnce = false;
	panel.press(Button{8, 0});
	panel.scroll(front_panel::Scroll::bar, 1);
	panel.inTurn([&] { calls++; });
	panel.pump();
	CHECK_EQUAL(0, calls);
	port.room = 10;
	panel.pump();
	CHECK_EQUAL(0, calls); // The scroll is asked for, not taken
	port.holds = false;
	panel.pump();
	CHECK_EQUAL(1, calls);
	panel.pump();
	CHECK_EQUAL(1, calls);
}

TEST_GROUP(FrontPanelEncoders){};

// A turn goes to the encoders' pins as it was asked for.
TEST(FrontPanelEncoders, ATurnReachesTheEncodersPins) {
	FakePort port;
	PicFrontPanel panel(port);
	panel.turn(Encoder::TEMPO, -3);
	panel.turn(Encoder::MOD_1, 2);
	panel.pump();
	CHECK((port.sent == std::vector<Sent>{Turned{Encoder::TEMPO, -3}, Turned{Encoder::MOD_1, 2}}));
}

// One queue: a turn after a press reaches the firmware after it, and a press after a turn after it. Shift is {8, 0}
// (shiftButtonCoord): 9 * 16 + 8 = 152.
TEST(FrontPanelEncoders, PressesAndTurnsReachTheFirmwareInTheOrderAskedFor) {
	FakePort port;
	PicFrontPanel panel(port);
	panel.press(Button{8, 0});
	panel.turn(Encoder::SELECT, 1);
	panel.release(Button{8, 0});
	panel.pump();
	CHECK((port.sent == std::vector<Sent>{uint8_t(152), Turned{Encoder::SELECT, 1}, uint8_t(252), uint8_t(152)}));
}

// While the firmware's PIC buffer is full, a turn asked for after a press that didn't fit waits with it, and both go
// at a later pump, in order.
TEST(FrontPanelEncoders, ATurnWaitsBehindAPressTheFirmwareHadNoRoomFor) {
	FakePort port;
	port.room = 0;
	PicFrontPanel panel(port);
	panel.press(Button{8, 0});
	panel.turn(Encoder::SELECT, 1);
	panel.pump();
	CHECK(port.sent.empty());
	port.room = 1000;
	panel.pump();
	CHECK((port.sent == std::vector<Sent>{uint8_t(152), Turned{Encoder::SELECT, 1}}));
}

TEST_GROUP(FrontPanelMirror){};

// SET_COLOUR_FOR_TWO_COLUMNS for pair 1 (columns 2 and 3): the mirror holds each pad's color, and the changes name
// all 16 pads the message set, column 2 from the bottom, then column 3.
TEST(FrontPanelMirror, AColorMessageSetsSixteenPadsColors) {
	FakePort port;
	PicFrontPanel panel(port);
	port.fromFirmware = twoColumnColors(1, {{2, 0, 255, 0, 0}, {3, 5, 0, 255, 0}});
	Changes changes = panel.pump();
	CHECK((panel.mirror().pad({2, 0}) == Rgb{255, 0, 0}));
	CHECK((panel.mirror().pad({3, 5}) == Rgb{0, 255, 0}));
	CHECK((panel.mirror().pad({2, 1}) == Rgb{0, 0, 0}));
	CHECK_EQUAL(16, changes.pads.size());
	CHECK((changes.pads.front() == Pad{2, 0}));
	CHECK((changes.pads.back() == Pad{3, 7}));
}

// Pair 8 is the sidebar: columns 16 (mute) and 17 (audition).
TEST(FrontPanelMirror, PairEightIsTheSidebar) {
	FakePort port;
	PicFrontPanel panel(port);
	port.fromFirmware = twoColumnColors(8, {{16, 2, 255, 0, 0}, {17, 5, 0, 255, 0}});
	panel.pump();
	CHECK((panel.mirror().pad({16, 2}) == Rgb{255, 0, 0}));
	CHECK((panel.mirror().pad({17, 5}) == Rgb{0, 255, 0}));
}

// The firmware's bytes come in whatever pieces the serial tap hands over: a color message split over two pumps is one
// message, changed at the second.
TEST(FrontPanelMirror, AColorMessageSplitAcrossTwoPumpsIsOneMessage) {
	FakePort port;
	PicFrontPanel panel(port);
	Bytes message = twoColumnColors(1, {{2, 0, 255, 0, 0}});
	port.fromFirmware.assign(message.begin(), message.begin() + 20);
	CHECK(panel.pump().pads.empty());
	port.fromFirmware.assign(message.begin() + 20, message.end());
	CHECK_EQUAL(16, panel.pump().pads.size());
	CHECK((panel.mirror().pad({2, 0}) == Rgb{255, 0, 0}));
}

// SET_LED_ON (188) and SET_LED_OFF (152) + LED index x + 9 y (pic.h): play's LED, {8, 3}, is index 35: 223 lights it,
// 187 puts it out.
TEST(FrontPanelMirror, AnLedTheFirmwareLightsIsLitInTheMirror) {
	FakePort port;
	PicFrontPanel panel(port);
	port.fromFirmware = {223};
	Changes on = panel.pump();
	CHECK(panel.mirror().led({8, 3}));
	CHECK((on.leds == std::vector<Button>{{8, 3}}));
	port.fromFirmware = {187};
	panel.pump();
	CHECK_FALSE(panel.mirror().led({8, 3}));
}

// SET_GOLD_KNOB_0_INDICATORS (20) and _1_ (21) carry kNumGoldKnobIndicatorLEDs = 4 brightnesses each (pic.h,
// definitions_cxx.hpp), bottom LED first: the mirror keeps them, and 248 and 200 among them are brightnesses, not an
// OLED select or an LED.
TEST(FrontPanelMirror, TheGoldKnobsIndicatorsAreKeptAndTheirBrightnessesAreNotMessages) {
	FakePort port;
	PicFrontPanel panel(port);
	port.fromFirmware = {20, 248, 200, 0, 0, 21, 1, 2, 3, 4};
	Changes changes = panel.pump();
	CHECK(changes.knobIndicators[0]);
	CHECK(changes.knobIndicators[1]);
	CHECK(changes.leds.empty());
	CHECK_EQUAL(248, panel.mirror().knobIndicators[0][0]);
	CHECK_EQUAL(200, panel.mirror().knobIndicators[0][1]);
	CHECK_EQUAL(4, panel.mirror().knobIndicators[1][3]);
}

// Messages with argument bytes are taken whole, so an argument is never read as a message. The firmware's start-up
// (deluge.cpp deluge_main()): enableOLED 247; setDebounce(20) 18 20; setRefreshTime(23) 19 23;
// setMinInterruptInterval(8) 244 8; setFlashLength(6) 23 6; setUARTSpeed() 225 19. The arguments 20 and 8 are also a
// gold knob's and a color message's first bytes. Then SET_LED_ON for shift's LED (index 8), taken alone.
TEST(FrontPanelMirror, TheStartUpSequenceIsTakenWhole) {
	FakePort port;
	PicFrontPanel panel(port);
	port.fromFirmware = {247, 18, 20, 19, 23, 244, 8, 23, 6, 225, 19, 196};
	Changes changes = panel.pump();
	CHECK((changes.leds == std::vector<Button>{{8, 0}}));
	CHECK(changes.pads.empty());
	CHECK_FALSE(changes.knobIndicators[0]);
}

// The OLED's frames come whole through the port (ADR 0001), not as PIC bytes: the mirror holds the latest, and SELECT_OLED
// (248) and DESELECT_OLED (249) send the firmware nothing back (a stray 248 or 249 would be read as an acknowledgement).
TEST(FrontPanelMirror, AnOledFrameIsKeptAndTheOledsSelectGetsNoAnswer) {
	FakePort port;
	PicFrontPanel panel(port);
	front_panel::OledFrame frame{};
	frame[0] = 1;
	port.frame = frame;
	port.fromFirmware = {248, 249};
	Changes changes = panel.pump();
	CHECK(changes.oled);
	CHECK(panel.mirror().oled == frame);
	CHECK(port.sent.empty());
	CHECK_FALSE(panel.pump().oled);
}

// Bytes the firmware's buffer wrote over before a pump drained them are counted.
TEST(FrontPanelMirror, LostBytesAreCounted) {
	FakePort port;
	PicFrontPanel panel(port);
	port.lost = 7;
	panel.pump();
	CHECK_EQUAL(7, panel.picBytesLost());
}

// The sidebar message is 49 bytes like any column pair (pic.h setColourForTwoColumns()), so its color bytes are never
// read as messages. Mute (16, 0) is (248, 223, 0): 248 is SELECT_OLED and 223 the PLAY LED's SET_LED_ON, but here
// they are a color. The real 223 after it lights play's LED, {8, 3}, once, and nothing goes back to the firmware.
TEST(FrontPanelMirror, TheReaderStaysInStepOverASidebarMessage) {
	FakePort port;
	PicFrontPanel panel(port);
	port.fromFirmware = twoColumnColors(8, {{16, 0, 248, 223, 0}});
	port.fromFirmware.push_back(223);
	Changes changes = panel.pump();
	CHECK((panel.mirror().pad({16, 0}) == Rgb{248, 223, 0}));
	CHECK((changes.leds == std::vector<Button>{{8, 3}}));
	CHECK(port.sent.empty());
}

namespace {
constexpr command_path::TurnParam kTurn{.window = 0, .strip = 3, .param = command_path::Param::volume, .steps = 5};
} // namespace

TEST_GROUP(FrontPanelCommands){};

// A command goes in turn with what was asked for before and after it. Play: 179 (above).
TEST(FrontPanelCommands, ACommandGoesInTurnWithPressesAndTurns) {
	FakePort port;
	PicFrontPanel panel(port);
	panel.press(Button{8, 3});
	panel.command(kTurn);
	panel.release(Button{8, 3});
	panel.turn(Encoder::TEMPO, 1);
	panel.pump();
	CHECK((port.sent
	       == std::vector<Sent>{uint8_t(179), Commanded{kTurn, 1}, uint8_t(252), uint8_t(179), Turned{Encoder::TEMPO, 1}}));
}

// With the firmware's buffer full, a press waits, and a command asked for after it too.
TEST(FrontPanelCommands, ACommandDoesNotOvertakeAPressTheFirmwareHasNoRoomFor) {
	FakePort port;
	PicFrontPanel panel(port);
	port.room = 0;
	panel.press(Button{8, 3});
	panel.command(kTurn);
	panel.pump();
	CHECK(port.sent.empty());
	port.room = 10;
	panel.pump();
	CHECK((port.sent == std::vector<Sent>{uint8_t(179), Commanded{kTurn, 1}}));
}

// With no room for a command it waits, and what follows it too; both go once there is.
TEST(FrontPanelCommands, ACommandThereIsNoRoomForWaitsAndSoDoesWhatFollowsIt) {
	FakePort port;
	PicFrontPanel panel(port);
	port.commandsFull = true;
	panel.command(kTurn);
	panel.press(Button{8, 3});
	panel.pump();
	CHECK(port.sent.empty());
	port.commandsFull = false;
	panel.pump();
	CHECK((port.sent == std::vector<Sent>{Commanded{kTurn, 1}, uint8_t(179)}));
}

// A command is for the song that plays when it is asked for, however long it waits here.
TEST(FrontPanelCommands, ACommandIsForTheSongItWasAskedForOn) {
	FakePort port;
	PicFrontPanel panel(port);
	panel.command(kTurn);
	port.playing = 2;
	panel.command(kTurn);
	panel.pump();
	CHECK((port.sent == std::vector<Sent>{Commanded{kTurn, 1}, Commanded{kTurn, 2}}));
}

// A command that holds what follows it, as selecting a track does: a press after it waits until the firmware has taken it.
TEST(FrontPanelCommands, WhatFollowsACommandThatHoldsWaitsForIt) {
	FakePort holding;
	holding.takesAtOnce = false;
	PicFrontPanel held(holding);
	held.command(command_path::SelectTrack{.window = 0, .strip = 2});
	held.press(Button{8, 3});
	held.pump();
	held.pump();
	CHECK_EQUAL(1u, holding.sent.size());
	holding.holds = false;
	held.pump();
	CHECK_EQUAL(2u, holding.sent.size());
	CHECK((holding.sent[1] == Sent{uint8_t(179)}));
}

// Another song in the last one's place (PicPort::song()): the presses, turns and pads of note repeat's that still wait are
// forgotten, each press with its release whenever that comes. What was held is let go, and the commands go, for the song
// they were asked for on.
TEST(FrontPanelCommands, ANewSongForgetsThePressesAndTurnsThatWait) {
	FakePort port;
	PicFrontPanel panel(port);
	int pressed = 0;
	int let = 0;
	panel.press(Button{8, 0}); // Shift, held from before
	panel.pump();
	port.takesAtOnce = false;
	panel.scroll(front_panel::Scroll::bar, 1);
	panel.press(Pad{0, 0});
	panel.release(Pad{0, 0});
	panel.press(Button{8, 3});
	panel.turn(Encoder::TEMPO, 1);
	panel.inTurn([&] { pressed++; }, true);
	panel.inTurn([&] { let++; });
	panel.release(Button{8, 0});
	panel.pump();
	CHECK_EQUAL(2u, port.sent.size());
	port.playing = 2;
	port.holds = false;
	panel.release(Button{8, 3}); // whose press was forgotten
	panel.press(Pad{0, 0});      // for the new song
	panel.pump();
	CHECK((port.sent
	       == std::vector<Sent>{uint8_t(152), Commanded{command_path::ScrollBy{front_panel::Scroll::bar, 1}, 1}, uint8_t(252),
	                            uint8_t(152), uint8_t(0)}));
	CHECK_EQUAL(0, pressed);
	CHECK_EQUAL(1, let);
}

// That nothing is held (nothingHeld()) is no press: it isn't forgotten, nor taken for one whose release is to be, nor for
// the second half of a release before it.
TEST(FrontPanelCommands, ANewSongLeavesThatNothingIsHeld) {
	FakePort port;
	PicFrontPanel panel(port);
	port.room = 2;
	panel.press(Button{8, 0});
	panel.release(Button{8, 0}); // half of it goes
	panel.nothingHeld();
	panel.press(Pad{0, 0});
	panel.release(Pad{0, 0});
	panel.nothingHeld();
	panel.pump();
	CHECK((port.bytes() == Bytes{152, 252}));
	port.playing = 2;
	port.room = 100;
	panel.pump();
	CHECK((port.bytes() == Bytes{152, 252, 152, 254, 254}));
	panel.press(Pad{0, 0}); // for the new song, and nothing of the old left over
	panel.release(Pad{0, 0});
	panel.nothingHeld();
	panel.pump();
	CHECK((port.bytes() == Bytes{152, 252, 152, 254, 254, 0, 252, 0, 254}));
}

// Half a release sent, no more room, and then a new song: the other half still goes.
TEST(FrontPanelCommands, ANewSongLeavesAReleaseHalfSentWhole) {
	FakePort port;
	PicFrontPanel panel(port);
	port.room = 2;
	panel.press(Button{8, 0});
	panel.release(Button{8, 0});
	panel.press(Pad{0, 0});
	panel.pump();
	CHECK((port.bytes() == Bytes{152, 252}));
	port.playing = 2;
	port.room = 10;
	panel.pump();
	CHECK((port.bytes() == Bytes{152, 252, 152}));
}
