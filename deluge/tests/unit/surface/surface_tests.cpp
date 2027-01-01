// The Push 2 surface adapter's core, through its public functions, played against the front panel's test peer
// (panel_peer.h): Push 2 MIDI in, front-panel verbs out (press, release, turn); what the front panel's mirror says
// changed in, Push 2 MIDI out. And the Push 2 display frame drawn from an OLED image (push2_frame.h). The PIC's encoding
// of those verbs and changes is the front panel's (front_panel_tests.cpp).
//
// Sources for the expected values:
// - Push 2: Ableton's "Push 2 MIDI and Display Interface Manual",
//   https://github.com/Ableton/push-interface/blob/main/doc/AbletonPush2MIDIDisplayInterface.asc ("the Push 2 doc").
// - Deluge: the firmware's own encoding, cited by file.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "display_pin.h"
#include "push_device_from_status.h"
#include "midi_in.h"
#include "panel_peer.h"
#include "push2_frame.h"
#include "surface_core.h"
#include <algorithm>
#include <iterator>
#include <random>
#include <utility>
#include <vector>

using front_panel::Button;
using front_panel::Changes;
using front_panel::Mirror;
using front_panel::Pad;
using front_panel::PanelPeer;
using front_panel::Rgb;
using front_panel::Scroll;
using front_panel::Verb;
using surface::Core;
using surface::DelugeEncoder;
using surface::MidiMessage;

namespace {
using Bytes = std::vector<uint8_t>;
using Verbs = std::vector<Verb>;
Mirror const kDark{}; ///< The front panel before the firmware has shown anything
/// The value each note (0x90) or control change (0xB0) was last sent with, -1 if it wasn't: what the Push 2 shows
/// after the messages, in order.
struct Shown {
	int notes[128];
	int ccs[128];
	explicit Shown(std::vector<MidiMessage> const& messages) {
		std::fill(std::begin(notes), std::end(notes), -1);
		std::fill(std::begin(ccs), std::end(ccs), -1);
		for (auto const& m : messages) {
			if (m.status == 0x90) {
				notes[m.data1] = m.data2;
			}
			else if (m.status == 0xB0) {
				ccs[m.data1] = m.data2;
			}
		}
	}
};
} // namespace

TEST_GROUP(SurfacePads){};

// Push 2 doc, Pads: a press is note on (0x90), note = pad; "left bottom pad" is 0x24 (36) and "right bottom pad" 0x2B
// (43), so rows of 8 run upward from 36. Note 55 is the third row up, fourth pad from the left.
// Deluge: y = 0 is the bottom row (automation_view.cpp: "the last pad of the bottom row" is x 15, y 0): pad (3, 2).
TEST(SurfacePads, APressInTheLeftWindowIsThePressOfTheSameMainGridPad) {
	Core core;
	PanelPeer panel;
	core.fromPush({0x90, 55, 100}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Pad{3, 2})}));
}

// Push 2 doc, Buttons: a press is control change (0xB0) with value 127; MIDI Implementation Chart: CC 45 is the
// "arrow right button". After it, note 55 is pad (3 + 8, 2).
TEST(SurfacePads, AfterMovingTheWindowRightTheSamePadPressesAColumnEightHigher) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 45, 127}, panel);
	core.fromPush({0x90, 55, 100}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Pad{11, 2})}));
}

// Push 2 doc, Pads: a release is note off (0x80), velocity 0: the release of pad (3, 2).
TEST(SurfacePads, AReleaseIsTheReleaseOfTheSamePad) {
	Core core;
	PanelPeer panel;
	core.fromPush({0x80, 55, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::release(Pad{3, 2})}));
}

// A pad pressed in the left window and released after the window moved is released where it was pressed, pad (3, 2),
// or the firmware would hold it forever and release a pad never pressed.
TEST(SurfacePads, APadHeldWhileTheWindowMovesIsReleasedWhereItWasPressed) {
	Core core;
	PanelPeer panel;
	core.fromPush({0x90, 55, 100}, panel);
	core.fromPush({0xB0, 45, 127}, panel);
	core.fromPush({0x80, 55, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Pad{3, 2}), Verb::release(Pad{3, 2})}));
}

// A pad pressed again whose release never came (Dex b5qj43l1): what it held is let go first, where it was pressed, also when
// the window has moved since; its release is then of the new place, and nothing is left held.
TEST(SurfacePads, APadPressedAgainWithNoReleaseLetsGoOfWhatItHeld) {
	Core core;
	PanelPeer panel;
	core.fromPush({0x90, 55, 100}, panel);
	core.fromPush({0xB0, 45, 127}, panel); // arrow right: the window to column 8, no scroll
	core.fromPush({0xB0, 45, 0}, panel);
	core.fromPush({0x90, 55, 100}, panel);
	core.fromPush({0x80, 55, 0}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::press(Pad{3, 2}), Verb::release(Pad{3, 2}), Verb::press(Pad{11, 2}), Verb::release(Pad{11, 2})}));
	panel.verbs.clear();
	core.releaseAll(panel);
	CHECK(panel.verbs.empty());
}

// The Push 2 gone with an encoder turned less than a detent (Dex b5qj43l1): plugged back in, its first detent takes as many
// steps as from rest.
TEST(SurfacePads, APush2GoneForgetsAnEncodersHalfDetent) {
	auto const stepsToADetent = [](Core& core) {
		PanelPeer panel;
		int steps = 0;
		while (panel.verbs.empty() && steps < 100) {
			core.fromPush({0xB0, 71, 1}, panel);
			steps++;
		}
		return steps;
	};
	Core rested;
	int const whole = stepsToADetent(rested);
	CHECK_COMPARE(whole, >, 1);
	CHECK_COMPARE(whole, <, 100);
	Core core;
	PanelPeer panel;
	for (int i = 1; i < whole; i++) {
		core.fromPush({0xB0, 71, 1}, panel);
	}
	CHECK(panel.verbs.empty());
	core.releaseAll(panel);
	CHECK_EQUAL(whole, stepsToADetent(core));
}

namespace {
/// Bytes as read from the Push 2's port, parsed (midi_in.h) and played on the core.
struct CoreFromBytes : surface::MidiInSink {
	Core& core;
	PanelPeer& panel;
	CoreFromBytes(Core& c, PanelPeer& p) : core(c), panel(p) {}
	void message(MidiMessage m) override { core.fromPush(m, panel); }
	void sysex(std::span<uint8_t const> m) override { core.fromPushSysex(m); }
};
} // namespace

// MIDI 1.0: a note on with velocity 0 is a note off, and running status leaves the status byte out of the second
// message. Bytes 90 37 64 37 00 (pad 55 pressed at 100, then velocity 0) are the press and the release of pad (3, 2).
TEST(SurfacePads, ANoteOnWithVelocityZeroUnderRunningStatusIsARelease) {
	Core core;
	PanelPeer panel;
	CoreFromBytes played(core, panel);
	surface::MidiInParser parser;
	Bytes const read{0x90, 0x37, 0x64, 0x37, 0x00};
	parser.feed(read, played);
	CHECK((panel.verbs == Verbs{Verb::press(Pad{3, 2}), Verb::release(Pad{3, 2})}));
}

namespace {
// What the front panel says when the firmware sets a column pair's colors (SET_COLOUR_FOR_TWO_COLUMNS, pic.h): all 16
// pads changed, column 2 * pair from y 0 up, then column 2 * pair + 1, each black in the mirror but those given.
struct PadColor {
	int x, y;
	uint8_t r, g, b;
};
Changes twoColumnColors(Mirror& mirror, int pair, std::vector<PadColor> const& colors) {
	Changes changes;
	for (int i = 0; i < 16; i++) {
		Pad const pad{2 * pair + i / 8, i % 8};
		mirror.pads[pad.x][pad.y] = {0, 0, 0};
		changes.pads.push_back(pad);
	}
	for (auto const& c : colors) {
		mirror.pads[c.x][c.y] = {c.r, c.g, c.b};
	}
	return changes;
}

/// What the front panel says when the firmware lights or puts out a button's LED.
Changes led(Mirror& mirror, Button button, bool on) {
	mirror.leds[button.x][button.y] = on;
	Changes changes;
	changes.leds.push_back(button);
	return changes;
}
} // namespace

// The Push 2 gone (unplugged) while a pad, a button and a sidebar button are held (Dex drxaap06): no release will
// come from it, so each is released on the panel, or the firmware holds them forever. Pad (3, 2) is note 55
// (SurfacePads), PLAY (8, 3) is CC 85 (SurfaceButtons), scene 3 (CC 41) is sidebar pad (17, 5) (SurfaceSidebar).
// What was already released is not released again, and a second release of everything releases nothing.
TEST(SurfacePads, APush2GoneReleasesEveryPadAndButtonStillHeld) {
	Core core;
	PanelPeer panel;
	core.fromPush({0x90, 55, 100}, panel);
	core.fromPush({0xB0, 85, 127}, panel);
	core.fromPush({0xB0, 41, 127}, panel);
	core.fromPush({0x90, 36, 100}, panel);
	core.fromPush({0x80, 36, 0}, panel); // pad (0, 0) pressed and released: not held
	panel.verbs.clear();
	core.releaseAll(panel);
	CHECK_EQUAL(3, panel.verbs.size());
	CHECK(std::ranges::find(panel.verbs, Verb::release(Pad{3, 2})) != panel.verbs.end());
	CHECK(std::ranges::find(panel.verbs, Verb::release(Button{8, 3})) != panel.verbs.end());
	CHECK(std::ranges::find(panel.verbs, Verb::release(Pad{17, 5})) != panel.verbs.end());
	panel.verbs.clear();
	core.releaseAll(panel);
	CHECK(panel.verbs.empty());
}

// The PIC's own safeguard, which the surface has to play: once nothing is held the firmware is told so, and lets go of
// whatever it still has as held. Once, a quarter of a second after the last release, and not while anything is held: a pad
// of note repeat's (which never passes the panel), a sidebar pad or a button.
TEST(SurfacePads, OnceNothingIsHeldTheFirmwareIsTold) {
	Core core;
	PanelPeer panel;
	double now = 100;
	auto const told = [&] { return std::ranges::count(panel.verbs, Verb::nothingHeld()); };
	auto const wait = [&](double seconds) {
		for (double const until = now + seconds; now < until; now += 0.01) {
			core.tick(now, panel);
		}
	};
	wait(1);
	CHECK_EQUAL(0, told()); // nothing was held yet
	core.fromPush({0x90, 55, 100}, panel);  // a pad
	core.fromPush({0xB0, 49, 127}, panel);  // Shift
	core.fromPush({0xB0, 102, 127}, panel); // a mute key
	wait(1);
	core.fromPush({0x80, 55, 0}, panel);
	wait(1);
	core.fromPush({0xB0, 49, 0}, panel);
	wait(1);
	CHECK_EQUAL(0, told()); // the mute key is still held
	core.fromPush({0xB0, 102, 0}, panel);
	wait(Core::kNothingHeldAfter - 0.05);
	CHECK_EQUAL(0, told());
	wait(0.1);
	CHECK_EQUAL(1, told());
	CHECK(panel.verbs.back() == Verb::nothingHeld()); // after the release
	wait(5);
	CHECK_EQUAL(1, told()); // once

	// A tap between two ticks counts too, and taps closer together than that are told of once.
	for (int i = 0; i < 10; i++) {
		core.fromPush({0x90, 55, 100}, panel);
		core.fromPush({0x80, 55, 0}, panel);
		wait(0.1);
	}
	CHECK_EQUAL(1, told());
	wait(1);
	CHECK_EQUAL(2, told());
	core.fromPush({0xB0, 71, 1}, panel); // an encoder holds nothing
	wait(1);
	CHECK_EQUAL(2, told());
}

// The Push 2 gone with a pad held that was pressed before the window moved (Dex cvkp2qx6): it is released where it was
// pressed, pad (3, 2), not at the column the Push 2 pad shows now (11, 2), and only once.
TEST(SurfacePads, APush2GoneReleasesAPadHeldAcrossAWindowMoveWhereItWasPressed) {
	Core core;
	PanelPeer panel;
	core.fromPush({0x90, 55, 100}, panel);
	core.fromPush({0xB0, 45, 127}, panel); // arrow right: the window to column 8, no scroll
	core.fromPush({0xB0, 45, 0}, panel);
	CHECK_EQUAL(8, core.windowLeft());
	panel.verbs.clear();
	core.releaseAll(panel);
	CHECK((panel.verbs == Verbs{Verb::release(Pad{3, 2})}));
}

// The Push 2 gone with nothing held: nothing is played on the panel.
// docs/ux/push-button-leds.md section 3.1: a held button with no Deluge LED (Master, CC 28) is bright; the Push 2
// gone releases it, and its LED goes back to dim 16 with the release.
TEST(SurfacePads, APush2GoneDimsAButtonLitWhileHeld) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 28, 127}, panel);
	CHECK((core.releaseAll(panel).toPush == std::vector<MidiMessage>{{0xB0, 28, 16}}));
}

TEST(SurfacePads, APush2GoneWithNothingHeldReleasesNothing) {
	Core core;
	PanelPeer panel;
	core.releaseAll(panel);
	CHECK(panel.verbs.empty());
}

// The Push 2 gone with SHIFT (CC 49, button {8, 0}) and an upper-row button held (CC 102, track 1: the mute column's
// top pad (16, 7), surface_mapping.h), and SESSION (CC 51, {3, 1}) and upper-row track 2 (CC 103, (16, 6)) pressed and
// released: exactly the two still held are released, once each, in any order.
TEST(SurfacePads, APush2GoneReleasesAHeldShiftAndUpperRowButtonOnce) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 102, 127}, panel);
	core.fromPush({0xB0, 51, 127}, panel);
	core.fromPush({0xB0, 51, 0}, panel);
	core.fromPush({0xB0, 103, 127}, panel);
	core.fromPush({0xB0, 103, 0}, panel);
	panel.verbs.clear();
	core.releaseAll(panel);
	CHECK_EQUAL(2, panel.verbs.size());
	CHECK(std::ranges::find(panel.verbs, Verb::release(Button{8, 0})) != panel.verbs.end());
	CHECK(std::ranges::find(panel.verbs, Verb::release(Pad{16, 7})) != panel.verbs.end());
}

TEST_GROUP(SurfacePadColors){};

// Push 2 doc, LEDs: a pad's color is a note on, velocity = palette index. Black is entry 0; red (255, 0, 0) the
// reprogrammed entry 48, green (0, 255, 0) entry 12 (SurfacePalette). Pad notes as in SurfacePads: column 2 is notes 38, 46 ... 94
// from the bottom, column 3 is 39 ... 95.
TEST(SurfacePadColors, AVisiblePadsColorIsSentAndAHiddenPadsIsNot) {
	Core core;
	Mirror mirror;
	auto visible = core.fromPanel(twoColumnColors(mirror, 1, {{2, 0, 255, 0, 0}, {3, 5, 0, 255, 0}}), mirror);
	std::vector<MidiMessage> expected{
	    {0x90, 38, 48}, {0x90, 46, 0}, {0x90, 54, 0}, {0x90, 62, 0}, {0x90, 70, 0}, {0x90, 78, 0},
	    {0x90, 86, 0},  {0x90, 94, 0}, {0x90, 39, 0}, {0x90, 47, 0}, {0x90, 55, 0}, {0x90, 63, 0},
	    {0x90, 71, 0},  {0x90, 79, 12}, {0x90, 87, 0}, {0x90, 95, 0},
	};
	CHECK(visible.toPush == expected);

	auto hidden = core.fromPanel(twoColumnColors(mirror, 4, {{8, 0, 255, 0, 0}}), mirror);
	CHECK(hidden.toPush.empty());
}

// Columns 8-9 colored while hidden; moving the window right (CC 45) shows them, from the mirror. Every pad, notes 36
// to 99, gets a color: (8, 0) is the bottom-left pad, note 36, red (48); (9, 7) is the second pad of the top row,
// note 93, green (12).
TEST(SurfacePadColors, MovingTheWindowRepaintsEveryPadFromTheMirror) {
	Core core;
	PanelPeer panel;
	core.fromPanel(twoColumnColors(panel.shown, 4, {{8, 0, 255, 0, 0}, {9, 7, 0, 255, 0}}), panel.shown);
	auto out = core.fromPush({0xB0, 45, 127}, panel);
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

// A lit arrow shows which way there is more grid (docs/push2-ux-spec.md 9.2: "Left/Right: dim when there are more
// columns that way"). Push 2 doc, LEDs: a button's LED is a control change to its CC, value = palette index; the
// arrows are CC 44 (left) and 45 (right); in the default white palette 16 is dark gray (dim), 0 black. Before the
// firmware says it can scroll, the screens left and right of the Deluge's are not there.
TEST(SurfaceWindow, ADimArrowShowsWhichWayThereIsMoreGrid) {
	Core core;
	PanelPeer panel;
	auto right = core.fromPush({0xB0, 45, 127}, panel);
	CHECK(sent(right.toPush, {0xB0, 44, 16}));
	CHECK(sent(right.toPush, {0xB0, 45, 0}));

	auto left = core.fromPush({0xB0, 44, 127}, panel);
	CHECK(sent(left.toPush, {0xB0, 44, 0}));
	CHECK(sent(left.toPush, {0xB0, 45, 16}));
	CHECK(panel.verbs.empty()); // Moving the window within the Deluge's screen plays nothing on the Deluge
}

// Left and Right make one continuous motion (docs/push2-ux-spec.md 7.1): Right from the right half scrolls the engine
// a screen later, through the scroll command, and shows that screen's left half; Left from the left half a screen
// earlier, showing its right half. 1-8, 9-16, 17-24...
TEST(SurfaceWindow, PastTheDelugesScreenTheArrowsScrollItAScreen) {
	Core core;
	PanelPeer panel;
	core.scrollable({.earlierScreen = true, .laterScreen = true});
	core.fromPush({0xB0, 45, 127}, panel);
	CHECK_EQUAL(8, core.windowLeft());
	core.fromPush({0xB0, 45, 127}, panel);
	CHECK_EQUAL(0, core.windowLeft());
	core.fromPush({0xB0, 44, 127}, panel);
	CHECK_EQUAL(8, core.windowLeft());
	CHECK((panel.verbs == Verbs{Verb::scroll(Scroll::screen, 1), Verb::scroll(Scroll::screen, -1)}));
}

// Where the firmware can't scroll a screen that way (the clip's end or start, Session's grid, a menu) the window stops
// at the Deluge's screen's edge, its arrow dark.
TEST(SurfaceWindow, AtTheEndTheWindowStops) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 45, 127}, panel);
	core.fromPush({0xB0, 45, 127}, panel);
	CHECK_EQUAL(8, core.windowLeft());
	core.fromPush({0xB0, 44, 127}, panel);
	core.fromPush({0xB0, 44, 127}, panel);
	CHECK_EQUAL(0, core.windowLeft());
	CHECK(panel.verbs.empty());
}

// Having asked for a screen later, the core takes no screen past it to be there until the firmware says so, so presses
// quicker than the firmware's scroll don't ask for one past the end. The way back is there.
TEST(SurfaceWindow, AfterAScreenTheNextIsNotThereUntilTheFirmwareSays) {
	Core core;
	PanelPeer panel;
	core.scrollable({.laterScreen = true});
	for (int i = 0; i < 4; i++) {
		core.fromPush({0xB0, 45, 127}, panel);
	}
	CHECK_EQUAL(8, core.windowLeft());
	core.fromPush({0xB0, 44, 127}, panel);
	core.fromPush({0xB0, 44, 127}, panel);
	CHECK_EQUAL(8, core.windowLeft());
	CHECK((panel.verbs == Verbs{Verb::scroll(Scroll::screen, 1), Verb::scroll(Scroll::screen, -1)}));
}

// The arrows' LEDs follow what the firmware says: at the window's left half, Left is dim when a screen earlier is
// there; at its right half, Right is dim when a screen later is. Only what changes is sent.
TEST(SurfaceWindow, TheArrowsShowTheScreensTheFirmwareCanScrollTo) {
	Core core;
	PanelPeer panel;
	auto earlier = core.scrollable({.earlierScreen = true});
	CHECK(sent(earlier.toPush, {0xB0, 44, 16}));
	CHECK_FALSE(sent(earlier.toPush, {0xB0, 45, 16})); // Unchanged: the window's right half was already there
	auto moved = core.fromPush({0xB0, 45, 127}, panel);
	CHECK(sent(moved.toPush, {0xB0, 45, 0}));
	auto later = core.scrollable({.earlierScreen = true, .laterScreen = true});
	CHECK(sent(later.toPush, {0xB0, 45, 16}));
	CHECK(core.scrollable({.earlierScreen = true, .laterScreen = true}).toPush.empty());
}

// The Push 2 sends an arrow's press once and its release once (Push 2 doc, Buttons: 127, then 0). Held, an arrow
// moves on by itself, as a key repeats: after Core::kArrowRepeatDelay, then every Core::kArrowRepeatEvery, as tick()
// sees the time go by, until it is released.
TEST(SurfaceWindow, AHeldArrowMovesOnUntilReleased) {
	Core core;
	PanelPeer panel;
	core.scrollable({.earlierScreen = true, .laterScreen = true});
	core.fromPush({0xB0, 45, 127}, panel);
	CHECK_EQUAL(8, core.windowLeft());
	core.tick(10.0, panel); // The first time seen since the press
	core.tick(10.0 + Core::kArrowRepeatDelay - 0.01, panel);
	CHECK_EQUAL(8, core.windowLeft());
	core.tick(10.0 + Core::kArrowRepeatDelay + 0.01, panel);
	CHECK_EQUAL(0, core.windowLeft());
	core.tick(10.0 + Core::kArrowRepeatDelay + Core::kArrowRepeatEvery + 0.02, panel);
	CHECK_EQUAL(8, core.windowLeft());
	core.fromPush({0xB0, 45, 0}, panel);
	core.tick(20.0, panel);
	core.tick(30.0, panel);
	CHECK_EQUAL(8, core.windowLeft());
	CHECK((panel.verbs == Verbs{Verb::scroll(Scroll::screen, 1)}));
}

// The Push 2 gone with an arrow held: releaseAll() stops its repeat. Only time goes by after it.
TEST(SurfaceWindow, AHeldArrowStopsWhenThePushGoes) {
	Core core;
	PanelPeer panel;
	core.scrollable({.laterScreen = true});
	core.fromPush({0xB0, 45, 127}, panel);
	core.tick(10.0, panel);
	core.releaseAll(panel);
	core.tick(20.0, panel);
	core.tick(30.0, panel);
	CHECK_EQUAL(8, core.windowLeft());
	CHECK(panel.verbs.empty());
}

// stop() at a clean exit: a held arrow's repeat ends with it.
TEST(SurfaceWindow, AHeldArrowStopsAtStop) {
	Core core;
	PanelPeer panel;
	core.scrollable({.laterScreen = true});
	core.fromPush({0xB0, 45, 127}, panel);
	core.tick(10.0, panel);
	core.stop(panel);
	core.tick(20.0, panel);
	core.tick(30.0, panel);
	CHECK_EQUAL(8, core.windowLeft());
	CHECK(panel.verbs.empty());
}

// A screen the firmware took without scrolling (screensRefused()): the window had moved on to the next screen's half
// at once, and moves back, its pads and LEDs with it, as if the arrow had stopped at the edge.
TEST(SurfaceWindow, ARefusedScreenMovesTheWindowBack) {
	Core core;
	PanelPeer panel;
	core.scrollable({.earlierScreen = true, .laterScreen = true});
	core.fromPush({0xB0, 45, 127}, panel);
	core.fromPush({0xB0, 45, 127}, panel);
	CHECK_EQUAL(0, core.windowLeft());
	auto const out = core.screensRefused(0, 1, panel);
	CHECK_EQUAL(8, core.windowLeft());
	CHECK_FALSE(out.toPush.empty()); // The window's pads
	core.fromPush({0xB0, 44, 127}, panel); // To the left half, within the screen
	core.fromPush({0xB0, 44, 127}, panel); // A screen earlier
	CHECK_EQUAL(8, core.windowLeft());
	core.screensRefused(1, 0, panel);
	CHECK_EQUAL(0, core.windowLeft());
}

TEST_GROUP(SurfaceSidebar){};

// Push 2 doc, MIDI Implementation Chart: CC 43 is "scene 1 button" (top) down to CC 36 "scene 8 button"; CC 102-109
// are "track 1-8 button above display". Scene 3 (CC 41) is the third row from the top, y 5; track 3's upper button
// (CC 104) is the same row of the mute column. Deluge: x 16 is the mute (clip status) column, x 17 the audition
// (section) column (session_view.cpp; deluge.cpp padUsesVelocity).
TEST(SurfaceSidebar, SceneButtonsPressTheAuditionColumnAndUpperButtonsTheMuteColumn) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 41, 127}, panel);
	core.fromPush({0xB0, 104, 127}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Pad{17, 5}), Verb::press(Pad{16, 5})}));
}

// Buttons release with value 0.
TEST(SurfaceSidebar, ReleasingASidebarButtonReleasesItsPad) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 41, 0}, panel);
	core.fromPush({0xB0, 104, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::release(Pad{17, 5}), Verb::release(Pad{16, 5})}));
}

// The sidebar is the ninth column pair, columns 16 (mute) and 17 (audition) (pad_leds.cpp sendOutSidebarColours()).
// Push 2 doc, MIDI Mapping figure: the scene and upper-row buttons have RGB LEDs, so a color goes through the same
// palette entries as a pad (SurfacePalette): red (255, 0, 0) is 48, green (0, 255, 0) 12, black 0. Mute (16, 2) red
// is track 3 above the display, CC 109 - 2 = 107; audition (17, 5) green is scene 3, CC 36 + 5 = 41 (as in the presses
// above). The other 14 buttons are sent black.
TEST(SurfaceSidebar, ASidebarColorLightsTheMatchingSceneOrUpperRowButton) {
	Core core;
	Mirror mirror;
	auto out = core.fromPanel(twoColumnColors(mirror, 8, {{16, 2, 255, 0, 0}, {17, 5, 0, 255, 0}}), mirror);
	CHECK_EQUAL(16, out.toPush.size());
	CHECK(sent(out.toPush, {0xB0, 107, 48}));
	CHECK(sent(out.toPush, {0xB0, 41, 12}));
	CHECK(sent(out.toPush, {0xB0, 102, 0}));
	CHECK(sent(out.toPush, {0xB0, 36, 0}));
}

// docs/ux/push-button-leds.md section 3.3: in a clip view (the firmware says where the view is among its rows: a
// RowPlace) a black audition square still auditions its row, so its scene button is dim, stock 124 (20, 20, 20), not
// off. The mute column's black stays off, and so does every black in song view (no RowPlace). Scene 3 (CC 41) is
// (17, 5), green 12; the mute column's (16, 2) on CC 107, red 48.
TEST(SurfaceSidebar, InAClipViewABlackAuditionSquareIsDim) {
	Core core;
	Mirror mirror;
	core.rowPlace(touch_strip_command::RowPlace{2, 3});
	Shown clip(core.fromPanel(twoColumnColors(mirror, 8, {{16, 2, 255, 0, 0}, {17, 5, 0, 255, 0}}), mirror).toPush);
	CHECK_EQUAL(12, clip.ccs[41]);
	CHECK_EQUAL(124, clip.ccs[36]);
	CHECK_EQUAL(124, clip.ccs[43]);
	CHECK_EQUAL(48, clip.ccs[107]);
	CHECK_EQUAL(0, clip.ccs[102]);
	core.rowPlace(std::nullopt);
	Shown song(core.fromPanel(twoColumnColors(mirror, 8, {{17, 5, 0, 255, 0}}), mirror).toPush);
	CHECK_EQUAL(12, song.ccs[41]);
	CHECK_EQUAL(0, song.ccs[36]);
}

// Section 5: the clip view up or gone (its RowPlace there or not) sends each scene button whose Deluge color is black,
// 124 or 0, with Quantize's light, and nothing else: here scene 1 (CC 43, (17, 7)) red stays as it is.
TEST(SurfaceSidebar, TheClipViewUpOrGoneSendsOnlyTheBlackSceneButtons) {
	Core core;
	Mirror mirror;
	core.fromPanel(twoColumnColors(mirror, 8, {{17, 7, 255, 0, 0}}), mirror);
	std::vector<MidiMessage> up, gone;
	for (uint8_t cc = 36; cc <= 42; cc++) {
		up.push_back({0xB0, cc, 124});
		gone.push_back({0xB0, cc, 0});
	}
	up.push_back({0xB0, 116, 16}); // and Quantize, which works there
	gone.push_back({0xB0, 116, 0});
	CHECK((core.rowPlace(touch_strip_command::RowPlace{2, 3}).toPush == up));
	CHECK(core.rowPlace(touch_strip_command::RowPlace{3, 2}).toPush.empty()); // Still a clip view
	CHECK((core.rowPlace(std::nullopt).toPush == gone));
	CHECK(core.rowPlace(std::nullopt).toPush.empty());
}

// A start in a clip view shows the black audition squares dim too.
TEST(SurfaceSidebar, AStartInAClipViewShowsTheBlackSceneButtonsDim) {
	Core core;
	core.rowPlace(touch_strip_command::RowPlace{2, 3});
	Shown const shown(core.start(kDark).toPush);
	for (int cc = 36; cc <= 43; cc++) {
		CHECK_EQUAL(124, shown.ccs[cc]);
	}
	CHECK_EQUAL(0, shown.ccs[102]);
}

// start() is the core's "the Push 2 is (re)initialized": the I/O calls it each time the Push 2 is opened, at boot or
// after it was plugged back in, and the Push 2's button LEDs then show nothing the core sent before. So start() sends
// every sidebar color the mirror holds, mute (16, 2) red on CC 107 among them (after the blanking, SurfaceStartAndStop).
TEST(SurfaceSidebar, StartSendsTheSidebarColorsTheMirrorHolds) {
	Core core;
	Mirror mirror;
	twoColumnColors(mirror, 8, {{16, 2, 255, 0, 0}, {17, 5, 0, 255, 0}});
	auto out = core.start(mirror);
	CHECK(sent(out.toPush, {0xB0, 107, 48}));
	CHECK(sent(out.toPush, {0xB0, 41, 12}));
}

TEST_GROUP(SurfaceStartAndStop){};

namespace {
/// Every Push 2 button with an LED, by CC: Push 2 doc, Push2-map.json ("Buttons"), all 65 of them.
constexpr uint8_t kButtonsWithLeds[] = {3,  9,  118, 119, 60, 61, 29, 35, 117, 116, 88,  87,  90,  89,  86,  85,  102, 103,
                                        104, 105, 106, 107, 108, 109, 20, 21, 22, 23, 24, 25, 26, 27, 43, 42, 41, 40,
                                        39, 38, 37, 36, 30, 59, 52, 53, 110, 112, 111, 113, 28, 46, 47, 44, 45, 56, 57,
                                        58, 31, 50, 51, 55, 54, 62, 63, 49, 48};
} // namespace

// Ticket 59jyduv9: on start the Push 2 shows no leftovers from earlier runs or Ableton. start() first sends every pad
// (notes 36-99) and every button with an LED (Push2-map.json) black, 0, so a pad or button the firmware never lights
// (the mod buttons, say, or the touch strip's neighbors) is dark, then shows what the mirror holds. Here the mirror is
// dark and the palette not read yet.
TEST(SurfaceStartAndStop, StartBlanksEveryPadAndButtonLed) {
	Core core;
	auto const out = core.start(kDark).toPush;
	for (int i = 0; i < 64 + 65; i++) { // Every pad, then every button, black first
		CHECK_EQUAL(0, out[i].data2);
	}
	Shown const shown(out);
	for (int note = 36; note <= 99; note++) {
		CHECK_EQUAL_TEXT(0, shown.notes[note], "pad note");
	}
	// What each button shows after the blanking: StartShowsEveryMappedButtonDim
}

// docs/ux/push-button-leds.md sections 2, 3 and 5: after the blanking, start() shows every button the core maps as it
// stands, dim where it does something but isn't on. Nothing lit, the palette not read: the white buttons standing for
// the Deluge's dim 16; Play, Record, Automate, Mute, Solo and the lower row (RGB) stock 123, light gray; Mix dim 16 (the page not
// shown); the right arrow dim 16 (the window at the left), the left arrow and Page off (nothing that way). Setup (CC
// 30) is the runner's, and Quantize dim only in a clip's view, sent after the core's start, so 0 here. Every button DeluQ doesn't map, and the sidebar with
// the Deluge's pads black, stays off.
TEST(SurfaceStartAndStop, StartShowsEveryMappedButtonDim) {
	Core core;
	Shown const shown(core.start(kDark).toPush);
	struct Want {
		uint8_t cc;
		int value;
	};
	constexpr Want kWant[] = {
	    {85, 123}, {86, 123}, {89, 123},                                                           // Play, Record, Automate
	    {20, 123}, {21, 123}, {22, 123}, {23, 123}, {24, 123}, {25, 123}, {26, 123}, {27, 123},   // lower row
	    {49, 16},  {51, 16},  {113, 16}, {50, 16}, {119, 16}, {111, 16}, {87, 16}, {58, 16},     // Shift ... Scale
	    {31, 16},  {3, 16},   {116, 0}, {56, 16}, {110, 16}, {28, 16},  {9, 16},                // Layout ... Metronome
	    {112, 16}, {45, 16},  {44, 0},   {62, 0},  {63, 0},   {30, 0},                            // Mix, arrows, Page, Setup
	    {60, 123}, {61, 123},                                                                      // Mute, Solo
	};
	for (auto const& w : kWant) {
		CHECK_EQUAL_TEXT(w.value, shown.ccs[w.cc], "button CC");
	}
	for (uint8_t cc : kButtonsWithLeds) {
		if (std::ranges::none_of(kWant, [cc](Want const& w) { return w.cc == cc; })) {
			CHECK_EQUAL_TEXT(0, shown.ccs[cc], "unmapped or sidebar button CC");
		}
	}
}

// After the blanking, start() shows what the firmware has already shown: the window's pads from the mirror (pad (0, 0)
// red, entry 48, note 36; (7, 7) green, entry 12, note 99), the lit play LED (PLAY (8, 3), CC 85, green 126), and the
// arrows. Nothing waits for the firmware to show it again.
TEST(SurfaceStartAndStop, StartShowsThePadsAndLedsTheMirrorHolds) {
	Core core;
	Mirror mirror;
	mirror.pads[0][0] = {255, 0, 0};
	mirror.pads[7][7] = {0, 255, 0};
	mirror.leds[8][3] = true;
	Shown const shown(core.start(mirror).toPush);
	CHECK_EQUAL(48, shown.notes[36]);
	CHECK_EQUAL(12, shown.notes[99]);
	CHECK_EQUAL(0, shown.notes[37]);
	CHECK_EQUAL(126, shown.ccs[85]);
	CHECK_EQUAL(0, shown.ccs[44]);
	CHECK_EQUAL(16, shown.ccs[45]);
}

TEST_GROUP(SurfaceButtons){};

// Push 2 doc, MIDI Implementation Chart: CC 85 is the "play button"; Buttons: press value 127, release 0.
// Deluge: PLAY is at (8, 3) (playButtonCoord, definitions_cxx.hpp), and its LED is the button's own. On the Push 2, a
// button LED is a control change to its CC; play's lit color is green, 126 (below).
TEST(SurfaceButtons, PlayPressesAndReleasesTheDelugePlayButtonAndShowsItsLed) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 85, 127}, panel);
	core.fromPush({0xB0, 85, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Button{8, 3}), Verb::release(Button{8, 3})}));
	Mirror mirror;
	CHECK((core.fromPanel(led(mirror, {8, 3}, true), mirror).toPush == std::vector<MidiMessage>{{0xB0, 85, 126}}));
	// Put out, it is dim, not dark (docs/ux/push-button-leds.md section 2): before DeluQ's palette is set, stock 123,
	// light gray.
	CHECK((core.fromPanel(led(mirror, {8, 3}, false), mirror).toPush == std::vector<MidiMessage>{{0xB0, 85, 123}}));
}

// docs/ux/push-button-leds.md sections 1 and 2: a mapped button whose Deluge LED is put out is dim, because it still
// does something. On a white button dim is 16, the white palette's dark gray; on an RGB button 16 is dark red, so the
// white-lit RGB buttons (Automate, CC 89, LEARN (7, 0); the lower row, SYNTH (5, 0) on CC 22) dim to stock 123, light
// gray. SHIFT (8, 0) is on the white CC 49.
TEST(SurfaceButtons, AnUnlitDelugeLedIsDimNotDark) {
	Core core;
	Mirror mirror;
	core.fromPanel(led(mirror, {8, 0}, true), mirror);
	CHECK((core.fromPanel(led(mirror, {8, 0}, false), mirror).toPush == std::vector<MidiMessage>{{0xB0, 49, 16}}));
	core.fromPanel(led(mirror, {7, 0}, true), mirror);
	CHECK((core.fromPanel(led(mirror, {7, 0}, false), mirror).toPush == std::vector<MidiMessage>{{0xB0, 89, 123}}));
	core.fromPanel(led(mirror, {5, 0}, true), mirror);
	CHECK((core.fromPanel(led(mirror, {5, 0}, false), mirror).toPush == std::vector<MidiMessage>{{0xB0, 22, 123}}));
}

// docs/ux/push-button-leds.md section 5: only what changes is sent. A change the front panel reports for an LED that
// shows as it did (the firmware put out an LED that was already out) sends nothing, and nor does a pump with no
// change.
TEST(SurfaceButtons, AnLedThatShowsAsBeforeIsNotSentAgain) {
	Core core;
	Mirror mirror;
	CHECK(core.fromPanel(led(mirror, {8, 0}, false), mirror).toPush.empty());
	CHECK(core.fromPanel({}, mirror).toPush.empty());
	core.fromPanel(led(mirror, {8, 0}, true), mirror);
	CHECK(core.fromPanel(led(mirror, {8, 0}, true), mirror).toPush.empty());
}

// Push 2 doc, MIDI Mapping figure: record (CC 86), automate (CC 89) and the track buttons below the display (CC 20-27)
// have RGB LEDs; Default Color Palettes: 127 is red, 122 white. Deluge (definitions_cxx.hpp): RECORD (8, 2); LEARN
// (7, 0), on automate; SYNTH (5, 0), on track 3 below the display (CC 22).
TEST(SurfaceButtons, ALitRecordLedIsRedAndOtherRgbButtonsAreWhite) {
	Core core;
	Mirror mirror;
	CHECK((core.fromPanel(led(mirror, {8, 2}, true), mirror).toPush == std::vector<MidiMessage>{{0xB0, 86, 127}}));
	CHECK((core.fromPanel(led(mirror, {7, 0}, true), mirror).toPush == std::vector<MidiMessage>{{0xB0, 89, 122}}));
	CHECK((core.fromPanel(led(mirror, {5, 0}, true), mirror).toPush == std::vector<MidiMessage>{{0xB0, 22, 122}}));
}

// Push 2 doc, MIDI Mapping figure: shift (CC 49) has a white LED, whose value is a brightness; Default Color Palettes:
// white 127 is the brightest (128). SHIFT is (8, 0).
TEST(SurfaceButtons, ALitWhiteButtonKeepsFullBrightness) {
	Core core;
	Mirror mirror;
	CHECK((core.fromPanel(led(mirror, {8, 0}, true), mirror).toPush == std::vector<MidiMessage>{{0xB0, 49, 127}}));
}

// docs/ux/push-button-leds.md section 3.1: the six buttons whose Deluge button has no LED (lower row 1, 2, 7 and 8:
// CC 20, 21, 26, 27; Master, CC 28; Metronome, CC 9) are bright while held and dim when let go: lower row 122 / 123
// (RGB), the other two 127 / 16. Only that button is sent, and the press still reaches the Deluge.
TEST(SurfaceButtons, AButtonWithNoDelugeLedIsBrightWhileHeld) {
	Core core;
	PanelPeer panel;
	struct Want {
		uint8_t cc;
		uint8_t held, let;
	};
	constexpr Want kWant[] = {{20, 122, 123}, {21, 122, 123}, {26, 122, 123}, {27, 122, 123}, {28, 127, 16}, {9, 127, 16}};
	for (auto const& w : kWant) {
		CHECK((core.fromPush({0xB0, w.cc, 127}, panel).toPush == std::vector<MidiMessage>{{0xB0, w.cc, w.held}}));
		CHECK((core.fromPush({0xB0, w.cc, 0}, panel).toPush == std::vector<MidiMessage>{{0xB0, w.cc, w.let}}));
	}
	CHECK_EQUAL(12u, panel.verbs.size());
}

// Section 1, rule 4: a button with a Deluge LED shows only that LED, never "held": Shift (CC 49) and SYNTH (CC 22)
// pressed with their LEDs out send no LED at all.
TEST(SurfaceButtons, AButtonWithADelugeLedStaysDimWhileHeld) {
	Core core;
	PanelPeer panel;
	CHECK(core.fromPush({0xB0, 49, 127}, panel).toPush.empty());
	CHECK(core.fromPush({0xB0, 22, 127}, panel).toPush.empty());
	CHECK(core.fromPush({0xB0, 49, 0}, panel).toPush.empty());
	CHECK(core.fromPush({0xB0, 22, 0}, panel).toPush.empty());
}

// start() with Deluge LEDs lit shows them bright in each button's lit color (litValue()): PLAY green 126, RECORD red
// 127, LEARN on Automate white 122, KIT (5, 1) on lower 4 (CC 23) white 122, SHIFT white 127; their neighbors dim.
TEST(SurfaceButtons, StartShowsLitDelugeLedsBrightAndTheRestDim) {
	Core core;
	Mirror mirror;
	mirror.leds[8][3] = mirror.leds[8][2] = mirror.leds[7][0] = mirror.leds[5][1] = mirror.leds[8][0] = true;
	Shown const shown(core.start(mirror).toPush);
	CHECK_EQUAL(126, shown.ccs[85]);
	CHECK_EQUAL(127, shown.ccs[86]);
	CHECK_EQUAL(122, shown.ccs[89]);
	CHECK_EQUAL(122, shown.ccs[23]);
	CHECK_EQUAL(127, shown.ccs[49]);
	CHECK_EQUAL(123, shown.ccs[22]);
	CHECK_EQUAL(16, shown.ccs[51]);
}

TEST_GROUP(SurfaceEncoders){};

// The Deluge's encoders are not on the PIC link (hid/encoders.cpp reads their pins), so a turn comes out as detents
// for a named Deluge encoder, positive clockwise. Push 2 doc, Encoders, examples: CC 14 value 124 is "tempo encoder
// turned left by 4 steps". It is detented, a step a detent; the track encoders are smooth, 8 steps a detent (below), so 10
// steps of track encoder 8 (CC 78) are 1. The master encoder is a command (master_words_tests.cpp).
TEST(SurfaceEncoders, ATurnIsThatManyDetentsOfTheMappedEncoderInTheSameDirection) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 14, 124}, panel);
	core.fromPush({0xB0, 78, 10}, panel);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::TEMPO, -4), Verb::turn(DelugeEncoder::SCROLL_Y, 1)}));
}

// Push 2 doc, Encoders: "The total step count sent for a 360° turn is approx. 210, except for the detented tempo
// encoder, where one turn is 18 steps." A track encoder's steps are divided down, one Deluge detent per 8 steps
// (surface_mapping): track 1 (CC 71), the upper gold knob, sends 7 steps right (value 7), no detent; one more (value 1)
// is the first. 8 steps left (value 128 - 8 = 120) are one detent left.
TEST(SurfaceEncoders, EightTrackEncoderStepsAreOneDetent) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 71, 7}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::MOD_1, 1)}));

	Core left;
	PanelPeer leftPanel;
	left.fromPush({0xB0, 71, 120}, leftPanel);
	CHECK((leftPanel.verbs == Verbs{Verb::turn(DelugeEncoder::MOD_1, -1)}));
}

// Steps short of a detent carry to the next message: 5 then 5 right on track 2 (CC 72, the lower gold knob) are one
// detent. A turn the other way drops the steps carried, so a reversal starts counting from 0: 5 right, then 3 left
// (value 125) and 5 left (value 123), 8 left in all, are one detent left, where carrying the 5 would give none.
TEST(SurfaceEncoders, StepsCarryAcrossMessagesAndAReversalStartsAgain) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 72, 5}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 72, 5}, panel);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::MOD_0, 1)}));

	Core reversed;
	PanelPeer reversedPanel;
	reversed.fromPush({0xB0, 72, 5}, reversedPanel);
	reversed.fromPush({0xB0, 72, 125}, reversedPanel);
	CHECK(reversedPanel.verbs.empty());
	reversed.fromPush({0xB0, 72, 123}, reversedPanel);
	CHECK((reversedPanel.verbs == Verbs{Verb::turn(DelugeEncoder::MOD_0, -1)}));
}

// Push 2 doc, Encoders: 1-63 is right, 127-64 left, so 0 is no movement. It sends no turn on the tempo encoder (a
// step a detent) or a track encoder, and leaves the steps carried alone: 5 right, 0, 3 right on track 7 (CC 77,
// horizontal) are one detent.
TEST(SurfaceEncoders, AValueOfZeroSendsNoTurn) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 14, 0}, panel);
	core.fromPush({0xB0, 77, 5}, panel);
	core.fromPush({0xB0, 77, 0}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 77, 3}, panel);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::SCROLL_X, 1)}));
}

TEST_GROUP(SurfacePageButtons){};

// Push 2 doc, MIDI Implementation Chart: CC 63 is the "page right button", CC 62 the "page left button". A press is
// one bar later or earlier at any zoom (docs/push2-ux-spec.md 7.1), through the scroll command: how far a bar is, and
// what the view does with it, is the firmware's (HeadlessTests' ScrollCommand). Push 2 doc, Buttons: a release is
// value 0; the press was the whole scroll, so the release sends nothing.
TEST(SurfacePageButtons, APressIsOneBarAndTheReleaseSendsNothing) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 63, 127}, panel);
	core.fromPush({0xB0, 63, 0}, panel);
	core.fromPush({0xB0, 62, 127}, panel);
	core.fromPush({0xB0, 62, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::scroll(Scroll::bar, 1), Verb::scroll(Scroll::bar, -1)}));
}

// The firmware's own shift decides what Shift + Page does (it does nothing: Shift + X turn would change the clip's
// length), so the surface sends the scroll whatever it saw of Shift: CC 49 held, or the SHIFT LED (8, 0) lit by the
// firmware's sticky shift. Shift itself still reaches the panel.
TEST(SurfacePageButtons, ShiftIsLeftToTheFirmware) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 63, 127}, panel);
	core.fromPush({0xB0, 49, 0}, panel);
	panel.shown.leds[8][0] = true;
	core.fromPush({0xB0, 62, 127}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Button{8, 0}), Verb::scroll(Scroll::bar, 1), Verb::release(Button{8, 0}),
	                            Verb::scroll(Scroll::bar, -1)}));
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
	display_pin::Image oled{};
	oled[0] = 0x01;   // (0, 0)
	oled[1] = 0x01;   // (1, 0)
	oled[128] = 0x02; // (0, 9): second row of bytes, bit 1
	Bytes frame = display_pin::frameOf(display_pin::OledPicture(oled));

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

TEST_GROUP(SurfacePalette) {
	PanelPeer panel;
};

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
// The palette's sysex in what the core sends, in order: Set, Get and Reapply (IDs 0x03, 0x04, 0x05), without the touch
// strip's (SurfaceTouchStrip).
std::vector<Bytes> paletteOf(surface::Output const& out) {
	std::vector<Bytes> palette;
	std::ranges::copy_if(out.sysexToPush, std::back_inserter(palette),
	                     [](Bytes const& m) { return m.size() > 6 && m[6] >= 0x03 && m[6] <= 0x05; });
	return palette;
}
} // namespace

// The doc gives only some default palette entries ("Default Color Palettes (subset)") and says to read the rest with
// Get LED Color Palette Entry (0x04), so the core reads every entry it will change before changing it. Push 2 doc,
// General Command Format: "Before sending the next command the host should wait for the reply", so one at a time:
// start asks for entry 1, and entry 1's reply asks for entry 2.
TEST(SurfacePalette, StartupReadsEachEntryItWillChangeOneAtATime) {
	Core core;
	CHECK((paletteOf(core.start(kDark)) == std::vector<Bytes>{sysex({0x04, 1})}));
	CHECK((paletteOf(core.fromPushSysex(entryReply(1, 10, 20))) == std::vector<Bytes>{sysex({0x04, 2})}));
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
	core.start(kDark);
	for (uint8_t i = 1; i < 63; i++) {
		core.fromPushSysex(entryReply(i, 10, i));
	}
	auto out = core.fromPushSysex(entryReply(63, 10, 63));
	CHECK_EQUAL(64, paletteOf(out).size());
	CHECK((paletteOf(out)[47] == sysex({0x03, 48, 0x7F, 1, 0, 0, 0, 0, 48, 0})));
	CHECK((paletteOf(out)[20] == sysex({0x03, 21, 0x28, 0, 0x28, 0, 0x28, 0, 21, 0})));
	CHECK((paletteOf(out)[41] == sysex({0x03, 42, 0x78, 0, 0x78, 0, 0x78, 0, 42, 0})));
	CHECK((paletteOf(out)[62] == sysex({0x03, 63, 0x7F, 1, 0x7F, 1, 0x7F, 1, 63, 0})));
	CHECK((paletteOf(out)[63] == sysex({0x05})));
}

// The Set for each entry 1-63 carries the levels 0 40 120 255, entry 16 r + 4 g + b by level. As Set LED Color
// Palette Entry bytes (low 7 bits, high bit): 0 is 00 00, 40 is 28 00, 120 is 78 00, 255 is 7F 01. Entry i is read
// with w = i, kept as read.
TEST(SurfacePalette, TheSetForEachEntryCarriesTheLevels0And40And120And255) {
	Core core;
	core.start(kDark);
	for (uint8_t i = 1; i < 63; i++) {
		core.fromPushSysex(entryReply(i, 10, i));
	}
	auto out = core.fromPushSysex(entryReply(63, 10, 63));
	constexpr uint8_t kLevelBytes[4][2] = {{0x00, 0}, {0x28, 0}, {0x78, 0}, {0x7F, 1}};
	for (uint8_t i = 1; i <= 63; i++) {
		auto const* r = kLevelBytes[i / 16];
		auto const* g = kLevelBytes[i / 4 % 4];
		auto const* b = kLevelBytes[i % 4];
		CHECK((paletteOf(out)[i - 1] == sysex({0x03, i, r[0], r[1], g[0], g[1], b[0], b[1], i, 0})));
	}
}

// A pad color goes to the reprogrammed entry nearest it, each channel to the nearest of 0 40 120 255: orange
// (170, 85, 0) is levels 2 2 0, entry 16 * 2 + 4 * 2 = 40, and (100, 30, 200) levels 2 1 3, entry 39. The nearest of
// the 7 stock colors would be red 127 for the first and blue 125 for the second. Pad (0, 0) is note 36, (0, 1) note 44.
TEST(SurfacePalette, APadColorIsSentAsItsReprogrammedEntry) {
	Core core;
	Mirror mirror;
	auto out = core.fromPanel(twoColumnColors(mirror, 0, {{0, 0, 170, 85, 0}, {0, 1, 100, 30, 200}}), mirror);
	CHECK(sent(out.toPush, {0x90, 36, 40}));
	CHECK(sent(out.toPush, {0x90, 44, 39}));
}

// A dim Deluge color stays visible: each channel goes to the nearest of 0 40 120 255, so red 30 is level 1 (10 from
// 40, 30 from 0), entry 16, not black. 20, halfway between 0 and 40, goes to the brighter level, so (20, 0, 0) is
// entry 16 too. Pad (0, 0) is note 36, (0, 1) note 44.
TEST(SurfacePalette, ADimColorIsSentAsANonBlackEntry) {
	Core core;
	Mirror mirror;
	auto out = core.fromPanel(twoColumnColors(mirror, 0, {{0, 0, 30, 0, 0}, {0, 1, 20, 0, 0}}), mirror);
	CHECK(sent(out.toPush, {0x90, 36, 16}));
	CHECK(sent(out.toPush, {0x90, 44, 16}));
}

// At a clean exit each changed entry is set back to exactly what was read from it, high bits included, then the
// palette is reapplied once, so the Push 2 shows Ableton's colors again. Entry 1 is read as r 255 (7F 01), g 16,
// b 160 (20 01), w 48; entry i otherwise as r = g = b = w = i.
TEST(SurfacePalette, ShutdownSetsEachEntryBackAsReadThenReappliesOnce) {
	Core core;
	core.start(kDark);
	core.fromPushSysex(sysex({0x04, 1, 0x7F, 1, 0x10, 0, 0x20, 1, 0x30, 0}));
	for (uint8_t i = 2; i <= 63; i++) {
		core.fromPushSysex(entryReply(i, i, i));
	}
	auto out = core.stop(panel);
	CHECK_EQUAL(64, paletteOf(out).size());
	CHECK((paletteOf(out)[0] == sysex({0x03, 1, 0x7F, 1, 0x10, 0, 0x20, 1, 0x30, 0})));
	CHECK((paletteOf(out)[62] == sysex({0x03, 63, 63, 0, 63, 0, 63, 0, 63, 0})));
	CHECK((paletteOf(out)[63] == sysex({0x05})));
}

// Stopped before startup changed the palette (here only entry 1 was read), there is nothing to put back: setting the
// entries from what was never read would leave Ableton's palette black until the Push 2 is power-cycled.
TEST(SurfacePalette, ShutdownBeforeThePaletteWasSetLeavesItAlone) {
	Core core;
	core.start(kDark);
	core.fromPushSysex(entryReply(1, 10, 20));
	CHECK(paletteOf(core.stop(panel)).empty());
}

// The white value's high bit is carried both ways: entry 1 is read with w 200, 48 1 (200 - 128 = 72 = 0x48, high bit
// 1), and both its Set (color (0, 0, 40), b 28 00) and its restore keep 48 01. The 63 Sets go out for entries 1 to 63
// in order: the index is the byte after the command ID (header 6 bytes, ID at 6, index at 7).
TEST(SurfacePalette, WhitesHighBitIsKeptAndTheSetsGoOutInEntryOrder) {
	Core core;
	core.start(kDark);
	core.fromPushSysex(sysex({0x04, 1, 0x10, 0, 0x20, 0, 0x30, 0, 0x48, 1}));
	for (uint8_t i = 2; i < 63; i++) {
		core.fromPushSysex(entryReply(i, 10, i));
	}
	auto out = core.fromPushSysex(entryReply(63, 10, 63));
	CHECK((paletteOf(out)[0] == sysex({0x03, 1, 0, 0, 0, 0, 0x28, 0, 0x48, 1})));
	for (int k = 0; k < 63; k++) {
		CHECK_EQUAL(0x03, paletteOf(out)[k][6]);
		CHECK_EQUAL(k + 1, paletteOf(out)[k][7]);
	}
	CHECK((paletteOf(core.stop(panel))[0] == sysex({0x03, 1, 0x10, 0, 0x20, 0, 0x30, 0, 0x48, 1})));
}

// After start() asks for entry 1, only entry 1's reply counts. Ignored, each sending nothing: a reply for an entry not
// asked for (2), entries out of the range read (0, 64), one a byte short, one whose header isn't Ableton's (byte 3
// 1E, not 1D; Push 2 doc, General Sysex Format) and one not ending in F7. Then entry 1's own reply asks for entry 2.
TEST(SurfacePalette, AReplyIsTakenOnlyForTheEntryAskedFor) {
	Core core;
	core.start(kDark);
	CHECK(paletteOf(core.fromPushSysex(entryReply(2, 10, 20))).empty());
	CHECK(paletteOf(core.fromPushSysex(entryReply(0, 10, 20))).empty());
	CHECK(paletteOf(core.fromPushSysex(entryReply(64, 10, 20))).empty());
	CHECK(paletteOf(core.fromPushSysex(sysex({0x04, 1, 10, 0, 10, 0, 10, 0, 20}))).empty());
	Bytes otherMaker = entryReply(1, 10, 20);
	otherMaker[3] = 0x1E;
	CHECK(paletteOf(core.fromPushSysex(otherMaker)).empty());
	Bytes unterminated = entryReply(1, 10, 20);
	unterminated.back() = 0x00;
	CHECK(paletteOf(core.fromPushSysex(unterminated)).empty());
	CHECK((paletteOf(core.fromPushSysex(entryReply(1, 10, 20))) == std::vector<Bytes>{sysex({0x04, 2})}));
}

// The Push 2 plugged back in may have been switched off and on, and hold its own colors again, or not, and hold DeluQ's.
// So a later start() reads all 63 entries afresh, and sets nothing until it has. Here they are DeluQ's (the cable alone
// was out: 16 r + 4 g + b by level, 0 40 120 255); stop() still puts back the first values read (entry i read as i).
TEST(SurfacePalette, ALaterStartReadsThePaletteAfresh) {
	constexpr uint8_t kLevelBytes[4][2] = {{0x00, 0}, {0x28, 0}, {0x78, 0}, {0x7F, 1}};
	Core core;
	core.start(kDark);
	for (uint8_t i = 1; i <= 63; i++) {
		core.fromPushSysex(entryReply(i, i, i));
	}
	CHECK((paletteOf(core.start(kDark)) == std::vector<Bytes>{sysex({0x04, 1})}));
	surface::Output last;
	for (uint8_t i = 1; i <= 63; i++) {
		auto const* r = kLevelBytes[i / 16];
		auto const* g = kLevelBytes[i / 4 % 4];
		auto const* b = kLevelBytes[i % 4];
		last = core.fromPushSysex(sysex({0x04, i, r[0], r[1], g[0], g[1], b[0], b[1], i, 0}));
	}
	CHECK_EQUAL(64, paletteOf(last).size());
	auto out = core.stop(panel);
	CHECK((paletteOf(out)[0] == sysex({0x03, 1, 1, 0, 1, 0, 1, 0, 1, 0})));
	CHECK((paletteOf(out)[62] == sysex({0x03, 63, 63, 0, 63, 0, 63, 0, 63, 0})));
}

// stop() ends the palette work: a reply that arrives after it (here entry 1's, stop() having come mid-read) asks for
// nothing more.
TEST(SurfacePalette, AfterStopALateReplySendsNothing) {
	Core reading;
	reading.start(kDark);
	reading.stop(panel);
	CHECK(paletteOf(reading.fromPushSysex(entryReply(1, 10, 20))).empty());
}

// Ticket 59jyduv9: on exit the Push 2 is blank. stop() sends every pad and every button with an LED black, after the
// palette is put back (here nothing was read, so there is no palette to put back): the Push 2 shows nothing DeluQ
// drew, whatever mode it goes to next.
TEST(SurfacePalette, StopBlanksEveryPadAndButtonLed) {
	Core core;
	Mirror mirror;
	mirror.pads[0][0] = {255, 0, 0};
	mirror.leds[8][3] = true;
	core.start(mirror);
	Shown const shown(core.stop(panel).toPush);
	for (int note = 36; note <= 99; note++) {
		CHECK_EQUAL_TEXT(0, shown.notes[note], "pad note");
	}
	for (uint8_t cc : kButtonsWithLeds) {
		CHECK_EQUAL_TEXT(0, shown.ccs[cc], "button CC");
	}
}

// An earlier run that was killed left DeluQ's colors in the palette: entry i reads back as its Deluge color
// (surface_mapping: 16 r + 4 g + b by level, 0 40 120 255). With the Push 2's factory colors known (kept from an earlier
// run; here every entry 10, 20, 30 with w 200, so C8: 48 01), the stop puts those back.
TEST(SurfacePalette, ThePaletteAKilledRunLeftIsPutBackToTheFactoryColorsKept) {
	constexpr uint8_t kLevelBytes[4][2] = {{0x00, 0}, {0x28, 0}, {0x78, 0}, {0x7F, 1}};
	surface::PushPalette::Colors factory;
	factory.fill({10, 20, 30, 200});
	Core core(nullptr, factory);
	core.start(kDark);
	for (uint8_t i = 1; i <= 63; i++) {
		auto const* r = kLevelBytes[i / 16];
		auto const* g = kLevelBytes[i / 4 % 4];
		auto const* b = kLevelBytes[i % 4];
		core.fromPushSysex(sysex({0x04, i, r[0], r[1], g[0], g[1], b[0], b[1], 0x7F, 0}));
	}
	auto const out = core.stop(panel);
	CHECK_EQUAL(64, paletteOf(out).size());
	for (uint8_t i = 1; i <= 63; i++) {
		CHECK((paletteOf(out)[i - 1] == sysex({0x03, i, 10, 0, 20, 0, 30, 0, 0x48, 1})));
	}
	CHECK((paletteOf(out)[63] == sysex({0x05})));
}

// With no factory colors known, a palette with one entry that isn't its Deluge color (entry 63 read as 254, 255, 255) is
// put back at the stop as it was read: that entry is the Push 2's own.
TEST(SurfacePalette, APaletteWithOneEntryNotItsDelugeColorIsPutBack) {
	constexpr uint8_t kLevelBytes[4][2] = {{0x00, 0}, {0x28, 0}, {0x78, 0}, {0x7F, 1}};
	Core core;
	core.start(kDark);
	for (uint8_t i = 1; i < 63; i++) {
		auto const* r = kLevelBytes[i / 16];
		auto const* g = kLevelBytes[i / 4 % 4];
		auto const* b = kLevelBytes[i % 4];
		core.fromPushSysex(sysex({0x04, i, r[0], r[1], g[0], g[1], b[0], b[1], 0x7F, 0}));
	}
	core.fromPushSysex(sysex({0x04, 63, 0x7E, 1, 0x7F, 1, 0x7F, 1, 0x7F, 0}));
	CHECK_FALSE(core.palette().factory().has_value());
	auto out = core.stop(panel);
	CHECK_EQUAL(64, paletteOf(out).size());
	CHECK((paletteOf(out)[62] == sysex({0x03, 63, 0x7E, 1, 0x7F, 1, 0x7F, 1, 0x7F, 0})));
}

// A palette reply can be lost (Push 2 doc, General Command Format: "pending replies might be dropped"), and the read
// waits for each before the next. retryPaletteRead() (the runner calls it when no reply has come for a while) asks for
// the awaited entry again, at most 3 times for an entry; then the read gives up (nothing changed, nothing to put back,
// palette().gaveUp() says so). A reply after a retry goes on as usual.
TEST(SurfacePalette, AnEntryWhoseReplyIsLostIsAskedForAgainThreeTimesAtMost) {
	Core core;
	core.start(kDark);
	core.fromPushSysex(entryReply(1, 10, 20));
	for (int i = 0; i < 3; i++) {
		CHECK((paletteOf(core.retryPaletteRead()) == std::vector<Bytes>{sysex({0x04, 2})}));
	}
	CHECK_FALSE(core.palette().gaveUp());
	CHECK(paletteOf(core.retryPaletteRead()).empty());
	CHECK(core.palette().gaveUp());
	CHECK(paletteOf(core.fromPushSysex(entryReply(2, 10, 20))).empty()); // too late: the read is over
	CHECK(paletteOf(core.stop(panel)).empty());
}

TEST(SurfacePalette, AReplyAfterARetryGoesOnAndEachEntryGetsItsOwnRetries) {
	Core core;
	core.start(kDark);
	core.retryPaletteRead();
	core.retryPaletteRead();
	CHECK((paletteOf(core.fromPushSysex(entryReply(1, 10, 20))) == std::vector<Bytes>{sysex({0x04, 2})}));
	for (int i = 0; i < 3; i++) {
		CHECK((paletteOf(core.retryPaletteRead()) == std::vector<Bytes>{sysex({0x04, 2})}));
	}
}

// With no read under way (finished, or before start()), there is nothing to ask for again.
TEST(SurfacePalette, ARetryWithNoReadUnderWaySendsNothing) {
	Core core;
	CHECK(paletteOf(core.retryPaletteRead()).empty());
	core.start(kDark);
	for (uint8_t i = 1; i <= 63; i++) {
		core.fromPushSysex(entryReply(i, 10, i));
	}
	CHECK(paletteOf(core.retryPaletteRead()).empty());
	CHECK_FALSE(core.palette().gaveUp());
}

// A palette some of whose entries read back as their Deluge colors (here entries 1-30; 31-63 as entry i in r, g and b,
// not their Deluge colors) is put back as read when the factory colors aren't known, but not taken for them, and the
// core counts the ones that matched (30) for the runner to log.
TEST(SurfacePalette, TheEntriesThatReadBackAsTheirDelugeColorsAreCounted) {
	constexpr uint8_t kLevelBytes[4][2] = {{0x00, 0}, {0x28, 0}, {0x78, 0}, {0x7F, 1}};
	Core core;
	core.start(kDark);
	for (uint8_t i = 1; i <= 63; i++) {
		if (i <= 30) {
			auto const* r = kLevelBytes[i / 16];
			auto const* g = kLevelBytes[i / 4 % 4];
			auto const* b = kLevelBytes[i % 4];
			core.fromPushSysex(sysex({0x04, i, r[0], r[1], g[0], g[1], b[0], b[1], 0x7F, 0}));
		}
		else {
			core.fromPushSysex(entryReply(i, i, 0x7F));
		}
	}
	CHECK_EQUAL(30, core.palette().delugeEntriesRead());
	CHECK_FALSE(core.palette().factory().has_value());
	CHECK_EQUAL(64, paletteOf(core.stop(panel)).size());
}

// A read given up doesn't stay given up: the Push 2 plugged back in (start() again) reads afresh, with its own retries.
TEST(SurfacePalette, AStartAfterAReadWasGivenUpReadsAgainWithItsOwnRetries) {
	Core core;
	core.start(kDark);
	for (int i = 0; i < 4; i++) {
		core.retryPaletteRead();
	}
	CHECK(core.palette().gaveUp());
	CHECK((paletteOf(core.start(kDark)) == std::vector<Bytes>{sysex({0x04, 1})}));
	CHECK_FALSE(core.palette().gaveUp());
	for (int i = 0; i < 3; i++) {
		CHECK((paletteOf(core.retryPaletteRead()) == std::vector<Bytes>{sysex({0x04, 1})}));
	}
}

// docs/ux/push-button-leds.md section 4: Play's and Record's dims are cube entries, 4 (0, 40, 0) and 16 (40, 0, 0),
// right only once DeluQ's colors are in the palette. Until then they are stock 123, light gray. The last entry's
// reply sets the palette, and then those two are sent again, and only those, and only if dim: Play lit stays 126.
TEST(SurfacePalette, PlayAndRecordDimInTheirOwnHueOnceThePaletteIsSet) {
	Core core;
	Mirror mirror;
	mirror.leds[8][3] = true; // PLAY lit
	Shown const started(core.start(mirror).toPush);
	CHECK_EQUAL(126, started.ccs[85]);
	CHECK_EQUAL(123, started.ccs[86]);
	for (uint8_t i = 1; i < 63; i++) {
		CHECK(core.fromPushSysex(entryReply(i, i, i)).toPush.empty());
	}
	CHECK((core.fromPushSysex(entryReply(63, 63, 63)).toPush == std::vector<MidiMessage>{{0xB0, 86, 16}}));
	CHECK((core.fromPanel(led(mirror, {8, 3}, false), mirror).toPush == std::vector<MidiMessage>{{0xB0, 85, 4}}));
}

// A later start (the Push 2 plugged back in) reads the palette first, so Play and Record are gray, 123, until it has:
// the Push 2 may hold its own colors again. Then they are 4 and 16, as at the first start.
TEST(SurfacePalette, ALaterStartShowsPlayAndRecordInTheirOwnHueOnceItHasReadThePalette) {
	Core core;
	core.start(kDark);
	for (uint8_t i = 1; i <= 63; i++) {
		core.fromPushSysex(entryReply(i, i, i));
	}
	core.stop(panel);
	Shown const again(core.start(kDark).toPush);
	CHECK_EQUAL(123, again.ccs[85]);
	CHECK_EQUAL(123, again.ccs[86]);
	surface::Output last;
	for (uint8_t i = 1; i <= 63; i++) {
		last = core.fromPushSysex(entryReply(i, i, i));
	}
	CHECK((last.toPush == std::vector<MidiMessage>{{0xB0, 85, 4}, {0xB0, 86, 16}}));
}

// The read given up (section 4): entries 1 to 63 stay the Push 2's own, so Play and Record stay 123 and never show a
// stock hue.
TEST(SurfacePalette, AReadGivenUpLeavesPlayAndRecordGray) {
	Core core;
	core.start(kDark);
	for (int i = 0; i < 4; i++) {
		CHECK(core.retryPaletteRead().toPush.empty());
	}
	CHECK(core.palette().gaveUp());
	Mirror mirror;
	core.fromPanel(led(mirror, {8, 3}, true), mirror);
	CHECK((core.fromPanel(led(mirror, {8, 3}, false), mirror).toPush == std::vector<MidiMessage>{{0xB0, 85, 123}}));
}

using command_path::Param;
using command_path::SelectTrack;
using command_path::SwitchTrack;
using command_path::TurnParam;

TEST_GROUP(SurfaceMix){};

// push2-ux-spec section 3: Mix (CC 112) is latched, tap in, tap out, and lit while the Mix page shows; the Deluge has
// no Mix, so it presses nothing there. Any other view button leaves the page, and still goes to the Deluge: Session
// (CC 51) is SESSION_VIEW, (3, 1). docs/ux/push-button-leds.md section 3.2: Mix is bright 127 while the page shows and
// dim 16 otherwise, since it always does something.
TEST(SurfaceMix, MixTogglesThePageAndAnyViewButtonLeavesIt) {
	Core core;
	PanelPeer panel;
	CHECK_FALSE(core.mixShown());
	Shown on(core.fromPush({0xB0, 112, 127}, panel).toPush);
	core.fromPush({0xB0, 112, 0}, panel);
	CHECK_TRUE(core.mixShown());
	CHECK_EQUAL(127, on.ccs[112]);
	CHECK(panel.verbs.empty());
	Shown off(core.fromPush({0xB0, 112, 127}, panel).toPush);
	CHECK_FALSE(core.mixShown());
	CHECK_EQUAL(16, off.ccs[112]);
	core.fromPush({0xB0, 112, 127}, panel);
	Shown left(core.fromPush({0xB0, 51, 127}, panel).toPush);
	CHECK_FALSE(core.mixShown());
	CHECK_EQUAL(16, left.ccs[112]);
	CHECK((panel.verbs == Verbs{Verb::press(Button{3, 1})}));
}

// docs/ux/push-button-leds.md section 5: showing and leaving the Mix page sends Mix's LED and those of the 16 keys round
// the display, which are the page's meanwhile, and nothing else, whether by Mix or by a view button (Clip, CC 113, which
// goes on to the Deluge's CLIP and lights no LED of its own here).
TEST(SurfaceMix, MixShownAndLeftSendsOnlyMixAndItsKeys) {
	Core core;
	PanelPeer panel;
	auto const sent = [&](MidiMessage message, uint8_t mix) {
		auto const out = core.fromPush(message, panel).toPush;
		CHECK_EQUAL(17u, out.size());
		CHECK(std::ranges::all_of(out, [mix](MidiMessage const& m) {
			return m.status == 0xB0
			       && ((m.data1 == 112 && m.data2 == mix) || (m.data1 >= 20 && m.data1 < 28)
			           || (m.data1 >= 102 && m.data1 < 110));
		}));
	};
	sent({0xB0, 112, 127}, 127);
	CHECK(core.fromPush({0xB0, 112, 0}, panel).toPush.empty());
	sent({0xB0, 113, 127}, 16);
	CHECK(core.fromPush({0xB0, 113, 0}, panel).toPush.empty());
}

// The Push 2 restarted (start()) while the page shows: Mix's LED is lit again after the blanking. And the window's
// place, which the page follows.
TEST(SurfaceMix, StartRelightsMixAndTheWindowIsKnown) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 112, 127}, panel);
	CHECK_EQUAL(127, Shown(core.start(kDark).toPush).ccs[112]);
	CHECK_EQUAL(0, core.windowLeft());
	core.fromPush({0xB0, 45, 127}, panel);
	CHECK_EQUAL(8, core.windowLeft());
}

// docs/ux/push-mix-page.md section 12: on the Mix page, track encoder n (CC 71 + n - 1) sets the volume of the track in
// strip n. Its steps go to the firmware as they are (mix_command.h scales them), with the window the strips stood for, as a
// command in turn with the front panel's presses; nothing else is played on it. 3 steps right on encoder 1, 2 left (value 126) on encoder 8.
TEST(SurfaceMix, OnTheMixPageTheTrackEncodersTurnTheStripsVolumes) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 71, 3}, panel);
	core.fromPush({0xB0, 78, 126}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::command(TurnParam{.window = 0, .strip = 0, .param = Param::volume, .steps = 3}),
	                Verb::command(TurnParam{.window = 0, .strip = 7, .param = Param::volume, .steps = -2})}));
}

// A pad pressed, then a track encoder: the command is played on the front panel after the press, which keeps them in turn.
TEST(SurfaceMix, ATurnComesAfterAPadPressedBeforeIt) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0x90, 36, 100}, panel);
	core.fromPush({0xB0, 71, 3}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::press(Pad{0, 0}),
	                Verb::command(TurnParam{.window = 0, .strip = 0, .param = Param::volume, .steps = 3})}));
}

// With the Push's window on the grid's second half (Right, CC 45), the turn says so: the strips stood for columns 8-15.
TEST(SurfaceMix, AMixTurnSaysTheWindowItsStripsStoodFor) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 45, 127}, panel);
	core.fromPush({0xB0, 45, 0}, panel);
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 73, 5}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(TurnParam{.window = 8, .strip = 2, .param = Param::volume, .steps = 5})}));
}

namespace {
/// Tracks at the grid's columns 0 and 9, red and green, the first selected.
surface::TrackKeys twoTracks() {
	surface::TrackKeys keys{};
	keys[0] = {.there = true, .selected = true, .color = {255, 0, 0}};
	keys[9] = {.there = true, .selected = false, .color = {0, 255, 0}};
	return keys;
}
} // namespace

// push2-ux-spec 4.4: on the Mix page the keys above the display choose what the encoders turn: VOLUME (CC 102), white (122)
// from the start, or PAN (103), dim (123) until it is pressed. The other six do nothing yet, so they are dark. None of them
// presses the Deluge's mute column.
TEST(SurfaceMix, TheUpperKeysChooseWhatTheEncodersTurn) {
	Core core;
	PanelPeer panel;
	panel.shown.pads[16][7] = {255, 0, 0}; // the Deluge's mute column, at the first key
	Shown const mix(core.fromPush({0xB0, 112, 127}, panel).toPush);
	CHECK_EQUAL(122, mix.ccs[102]);
	CHECK_EQUAL(123, mix.ccs[103]);
	CHECK_EQUAL(123, mix.ccs[104]); // HAZE
	for (int cc = 105; cc < 110; cc++) {
		CHECK_EQUAL(0, mix.ccs[cc]);
	}
	Shown const pans(core.fromPush({0xB0, 103, 127}, panel).toPush);
	core.fromPush({0xB0, 103, 0}, panel);
	CHECK_EQUAL(123, pans.ccs[102]);
	CHECK_EQUAL(122, pans.ccs[103]);
	core.fromPush({0xB0, 72, 5}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(TurnParam{.window = 0, .strip = 1, .param = Param::pan, .steps = 5})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 105, 127}, panel); // a dark key
	core.fromPush({0xB0, 105, 0}, panel);
	CHECK(panel.verbs.empty());
	// Off the page the keys are the Deluge's mute column again, red at the first (cube entry 48); back on it, VOLUME
	Shown const off(core.fromPush({0xB0, 112, 127}, panel).toPush);
	CHECK_EQUAL(48, off.ccs[102]);
	CHECK_EQUAL(0, off.ccs[103]);
	Shown const again(core.fromPush({0xB0, 112, 127}, panel).toPush);
	CHECK_EQUAL(122, again.ccs[102]);
}

// The mute column's colors that change under the Mix page don't show on its keys; the scene buttons' do.
TEST(SurfaceMix, TheMuteColumnDoesNotShowThroughThePagesKeys) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 112, 127}, panel);
	auto const changes = twoColumnColors(panel.shown, 8, {{16, 7, 255, 0, 0}, {17, 7, 0, 255, 0}});
	auto const out = core.fromPanel(changes, panel.shown).toPush;
	CHECK(std::ranges::none_of(out, [](auto const& m) { return m.status == 0xB0 && m.data1 >= 102 && m.data1 < 110; }));
	CHECK(std::ranges::any_of(out, [](auto const& m) { return m.status == 0xB0 && m.data1 == 43 && m.data2 == 12; }));
}

// push2-ux-spec 5.2: the keys below the display select the tracks over them, lit in their colors, the selected one bright:
// red (cube entry 48), the green one of the second window dim (85 of 255: level 120, entry 8). A column without a track is
// dark, and its key does nothing. The Deluge's own buttons there (SYNTH, KIT and so on) aren't pressed.
TEST(SurfaceMix, TheLowerKeysSelectTheTracksOverThem) {
	Core core;
	PanelPeer panel;
	core.selectable(true);
	core.tracks(twoTracks());
	Shown const mix(core.fromPush({0xB0, 112, 127}, panel).toPush);
	CHECK_EQUAL(48, mix.ccs[20]);
	CHECK_EQUAL(0, mix.ccs[21]);
	core.fromPush({0xB0, 22, 127}, panel); // no track: SYNTH off the page
	core.fromPush({0xB0, 22, 0}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 20, 127}, panel);
	core.fromPush({0xB0, 20, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(SelectTrack{.window = 0, .strip = 0})}));
	panel.verbs.clear();
	Shown const second(core.fromPush({0xB0, 45, 127}, panel).toPush);
	CHECK_EQUAL(8, second.ccs[21]);
	CHECK_EQUAL(0, second.ccs[20]);
	core.fromPush({0xB0, 21, 127}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(SelectTrack{.window = 8, .strip = 1})}));
}

// While the firmware says no track can be selected (a menu is open, say) the keys are dark, and pressing one does nothing.
TEST(SurfaceMix, WhileNoTrackCanBeSelectedTheKeysAreDark) {
	Core core;
	PanelPeer panel;
	core.tracks(twoTracks());
	core.selectable(true);
	core.fromPush({0xB0, 112, 127}, panel);
	Shown const cannot(core.selectable(false).toPush);
	CHECK_EQUAL(0, cannot.ccs[20]);
	core.fromPush({0xB0, 20, 127}, panel);
	core.fromPush({0xB0, 20, 0}, panel);
	CHECK(panel.verbs.empty());
	Shown const can(core.selectable(true).toPush);
	CHECK_EQUAL(48, can.ccs[20]);
}

// push2-ux-spec 5.2: while Mute (CC 60) is held the lower keys mute their tracks, whether or not one can be selected, and
// show which sound: the red one does (cube entry 48), the green one in the second window is muted, so dim (8). Mute is gray
// (123) wherever it can be held and white (122) held, until the palette is DeluQ's. Let go, the keys select again.
TEST(SurfaceMix, WhileMuteIsHeldTheLowerKeysMuteTheirTracks) {
	using What = command_path::SwitchTrack::What;
	Core core;
	PanelPeer panel;
	auto keys = twoTracks();
	keys[0].selected = false;
	keys[9].muted = true;
	core.tracks(keys);
	core.fromPush({0xB0, 112, 127}, panel);
	Shown const held(core.fromPush({0xB0, 60, 127}, panel).toPush);
	CHECK_EQUAL(122, held.ccs[60]);
	CHECK_EQUAL(48, held.ccs[20]);
	core.fromPush({0xB0, 20, 127}, panel);
	core.fromPush({0xB0, 20, 0}, panel);
	core.fromPush({0xB0, 22, 127}, panel); // no track
	core.fromPush({0xB0, 22, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(SwitchTrack{.window = 0, .strip = 0, .what = What::mute})}));
	Shown const second(core.fromPush({0xB0, 45, 127}, panel).toPush);
	CHECK_EQUAL(8, second.ccs[21]);
	Shown const let(core.fromPush({0xB0, 60, 0}, panel).toPush);
	CHECK_EQUAL(123, let.ccs[60]);
	CHECK_EQUAL(0, let.ccs[21]); // nothing can be selected here
}

// Solo (CC 61) the same: held, blue (125), the keys solo, and the tracks soloed are the bright ones.
TEST(SurfaceMix, WhileSoloIsHeldTheLowerKeysSoloTheirTracks) {
	using What = command_path::SwitchTrack::What;
	Core core;
	PanelPeer panel;
	auto keys = twoTracks();
	keys[1] = {.there = true, .soloed = true, .color = {0, 255, 0}};
	core.tracks(keys);
	core.fromPush({0xB0, 112, 127}, panel);
	Shown const held(core.fromPush({0xB0, 61, 127}, panel).toPush);
	CHECK_EQUAL(125, held.ccs[61]);
	CHECK_EQUAL(32, held.ccs[20]); // red at a third
	CHECK_EQUAL(12, held.ccs[21]);
	core.fromPush({0xB0, 21, 127}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(SwitchTrack{.window = 0, .strip = 1, .what = What::solo})}));
}

// Shift (CC 49) and Mute latches it, until Mute is pressed again; leaving the page ends it too. Shift itself goes to the
// Deluge as ever.
TEST(SurfaceMix, ShiftAndMuteLatchesIt) {
	Core core;
	PanelPeer panel;
	core.tracks(twoTracks());
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 60, 127}, panel);
	CHECK(panel.verbs.back() == Verb::command(command_path::ShiftUsed{})); // so that sticky Shift isn't latched
	CHECK(core.fromPush({0xB0, 60, 0}, panel).toPush.empty()); // still lit
	core.fromPush({0xB0, 49, 0}, panel);
	panel.verbs.clear();
	core.fromPush({0xB0, 20, 127}, panel);
	CHECK_EQUAL(1u, panel.verbs.size());
	Shown const off(core.fromPush({0xB0, 60, 127}, panel).toPush);
	CHECK_EQUAL(123, off.ccs[60]);
	core.fromPush({0xB0, 60, 0}, panel);
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 60, 127}, panel);
	Shown const left(core.fromPush({0xB0, 112, 127}, panel).toPush);
	CHECK_EQUAL(123, left.ccs[60]);
	CHECK_FALSE(core.switchHold().what.has_value());
}

namespace {
constexpr surface::TrackKey kSelectedTrack{.there = true, .selected = true, .color = {255, 0, 0}};
Verb tapOf(command_path::SwitchTrack::What what) {
	return Verb::command(SwitchTrack{.window = 0, .strip = SwitchTrack::kSelected, .what = what});
}
/// Mute (60) or Solo (61) held from now for this long, in ticks of 5 ms, then let go.
void holdFor(Core& core, PanelPeer& panel, uint8_t cc, double seconds, double& now) {
	core.fromPush({0xB0, cc, 127}, panel);
	for (double const end = now + seconds; now < end; now += 0.005) {
		core.tick(now, panel);
	}
	core.fromPush({0xB0, cc, 0}, panel);
}
} // namespace

// docs/ux/push-everyday.md section 3: on every page and off them, Mute or Solo tapped is for the selected track, when it is
// let go. Held for longer, it is nothing.
TEST(SurfaceMix, ATapOfMuteOrSoloSwitchesTheSelectedTrackOnEveryPage) {
	using What = command_path::SwitchTrack::What;
	double now = 10;
	for (uint8_t const page : {0, 112, 110}) { // the OLED, the Mix page, the Device page
		Core core;
		PanelPeer panel;
		core.selected(kSelectedTrack);
		if (page != 0) {
			core.fromPush({0xB0, page, 127}, panel);
			core.fromPush({0xB0, page, 0}, panel);
		}
		for (auto const& [cc, what] : {std::pair{uint8_t(60), What::mute}, std::pair{uint8_t(61), What::solo}}) {
			panel.verbs.clear();
			core.fromPush({0xB0, cc, 127}, panel);
			core.tick(now, panel);
			core.tick(now += 0.39, panel);
			CHECK(core.switchHold().tap);
			CHECK(panel.verbs.empty()); // only then is it known that it was a tap
			core.fromPush({0xB0, cc, 0}, panel);
			CHECK((panel.verbs == Verbs{tapOf(what)}));
			CHECK_FALSE(core.switchHold().what.has_value());
			panel.verbs.clear();
			core.fromPush({0xB0, cc, 127}, panel);
			core.tick(now, panel);
			core.tick(now += 0.41, panel);
			CHECK(core.switchHold().what == what);
			CHECK_FALSE(core.switchHold().tap);
			core.fromPush({0xB0, cc, 0}, panel);
			CHECK(panel.verbs.empty());
		}
	}
}

TEST(SurfaceMix, NoTapWithAKeyBetweenNorBothHeldNorWithNoTrackNorAcrossPages) {
	using What = command_path::SwitchTrack::What;
	double now = 10;
	Core core;
	PanelPeer panel;
	core.tracks(twoTracks());
	holdFor(core, panel, 60, 0.1, now); // no track selected
	CHECK(panel.verbs.empty());
	core.selected(kSelectedTrack);
	core.fromPush({0xB0, 60, 127}, panel);
	core.fromPush({0xB0, 25, 127}, panel); // a dark key: nothing is under it
	core.fromPush({0xB0, 25, 0}, panel);
	core.fromPush({0xB0, 60, 0}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 60, 127}, panel);
	core.fromPush({0xB0, 61, 127}, panel);
	CHECK(core.switchHold().what == What::solo);
	core.fromPush({0xB0, 61, 0}, panel);
	core.fromPush({0xB0, 60, 0}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 60, 127}, panel);
	core.fromPush({0xB0, 112, 127}, panel); // still held on the page that comes, but no tap
	CHECK(core.switchHold().what == What::mute);
	core.fromPush({0xB0, 60, 0}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 60, 127}, panel); // unplugged
	core.releaseAll(panel);
	core.fromPush({0xB0, 60, 0}, panel);
	CHECK(panel.verbs.empty());
}

// A key's strip is a track of the grid as the player saw it: with it goes how many columns that had, so that the engine
// switches no other track once some have gone.
TEST(SurfaceMix, AKeysMuteSaysHowManyColumnsThereWere) {
	Core core;
	PanelPeer panel;
	core.tracks(twoTracks());
	core.columns(2);
	core.fromPush({0xB0, 60, 127}, panel);
	core.fromPush({0xB0, 20, 127}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::command(SwitchTrack{
	           .window = 0, .strip = 0, .what = command_path::SwitchTrack::What::mute, .seen = {.columns = 2}})}));
}

// So do a turn of a strip's encoder and its Select, and with them which of the song's outputs the strip showed: the
// grid's column 1 is the song's output 4 here, so that with as many columns and another track there nothing is done.
TEST(SurfaceMix, ATurnAndASelectSayWhichTrackTheStripShowed) {
	Core core;
	PanelPeer panel;
	core.selectable(true); // a key selects only once the engine says a track can be
	core.tracks(twoTracks());
	core.columns(2);
	uint8_t const outputs[] = {7, 4};
	core.grid(outputs, 0);
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 72, 3}, panel);
	core.fromPush({0xB0, 20, 127}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::command(TurnParam{.window = 0,
	                                        .strip = 1,
	                                        .param = Param::volume,
	                                        .steps = 3,
	                                        .seen = {.columns = 2, .track = 4}}),
	                Verb::command(SelectTrack{.window = 0, .strip = 0, .seen = {.columns = 2, .track = 7}})}));
}

// Mute or Solo pressed on one song and let go on the next, which came at the loop's end meanwhile, is no tap: it was meant
// for the song that has gone. The display says so once it is known.
TEST(SurfaceMix, NoTapAcrossSongs) {
	double now = 10;
	Core core;
	PanelPeer panel;
	core.selected(kSelectedTrack);
	for (uint8_t const cc : {60, 61}) {
		core.fromPush({0xB0, cc, 127}, panel);
		panel.playing++;
		core.fromPush({0xB0, cc, 0}, panel); // before the next tick()
		CHECK(panel.verbs.empty());
		core.fromPush({0xB0, cc, 127}, panel);
		core.tick(now, panel);
		CHECK(core.switchHold().tap);
		panel.playing++;
		core.tick(now += 0.005, panel);
		CHECK_FALSE(core.switchHold().tap);
		core.fromPush({0xB0, cc, 0}, panel);
		CHECK(panel.verbs.empty());
		holdFor(core, panel, cc, 0.1, now); // and the next is one
		LONGS_EQUAL(1, panel.verbs.size());
		panel.verbs.clear();
	}
}

// Another song that takes the playing one's place ends the latch: the next key picks its track, and doesn't mute it.
TEST(SurfaceMix, ALatchedMuteEndsWithItsSong) {
	Core core;
	PanelPeer panel;
	core.selectable(true);
	core.tracks(twoTracks());
	core.fromPush({0xB0, 112, 127}, panel);
	for (MidiMessage const press : {MidiMessage{0xB0, 49, 127}, {0xB0, 60, 127}, {0xB0, 60, 0}, {0xB0, 49, 0}}) {
		core.fromPush(press, panel);
	}
	core.tick(1, panel);
	CHECK(core.switchHold().latched);
	panel.playing++;
	Shown const after(core.tick(1.1, panel).toPush);
	CHECK_EQUAL(123, after.ccs[60]); // Mute, lit only while it is held or latched
	CHECK_FALSE(core.switchHold().what.has_value());
	panel.verbs.clear();
	core.fromPush({0xB0, 20, 127}, panel);
	core.fromPush({0xB0, 20, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(SelectTrack{.window = 0, .strip = 0})}));
}

// Shift and Mute latches it on the OLED's view too. A tap while it is latched only ends that.
TEST(SurfaceMix, ATapWhileMuteIsLatchedOnlyEndsTheLatch) {
	Core core;
	PanelPeer panel;
	core.selected(kSelectedTrack);
	core.tracks(twoTracks());
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 60, 127}, panel);
	core.fromPush({0xB0, 60, 0}, panel);
	core.fromPush({0xB0, 49, 0}, panel);
	CHECK(core.switchHold().latched);
	panel.verbs.clear();
	core.fromPush({0xB0, 20, 127}, panel);
	core.fromPush({0xB0, 20, 0}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::command(
	           SwitchTrack{.window = 0, .strip = 0, .what = command_path::SwitchTrack::What::mute})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 60, 127}, panel);
	core.fromPush({0xB0, 60, 0}, panel);
	CHECK(panel.verbs.empty());
	CHECK_FALSE(core.switchHold().what.has_value());
}

// Off the pages the keys below the display are the tracks' while Mute is held, with the Mix page's lights, and don't reach
// the Deluge; one pressed before is the Deluge's until it is let go. A pad held changes nothing.
TEST(SurfaceMix, HeldOffThePagesTheLowerKeysAreTheTracks) {
	using What = command_path::SwitchTrack::What;
	Core core;
	PanelPeer panel;
	core.tracks(twoTracks());
	core.fromPush({0x90, 36, 100}, panel);
	core.fromPush({0xB0, 22, 127}, panel); // SYNTH
	panel.verbs.clear();
	Shown const held(core.fromPush({0xB0, 60, 127}, panel).toPush);
	CHECK_EQUAL(48, held.ccs[20]);
	CHECK_EQUAL(0, held.ccs[25]);
	CHECK_EQUAL(-1, held.ccs[102]); // the upper keys stay the Deluge's
	core.fromPush({0xB0, 22, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::release(Button{5, 0})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 20, 127}, panel);
	Shown const let(core.fromPush({0xB0, 60, 0}, panel).toPush);
	CHECK_EQUAL(123, let.ccs[22]); // the Deluge's SYNTH again, dim
	core.fromPush({0xB0, 20, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(SwitchTrack{.window = 0, .strip = 0, .what = What::mute})}));
}

// On every page Mute's light is bright while a tap would take the selected track's mute back, Solo's while it is soloed.
TEST(SurfaceMix, MuteAndSoloAreLitForTheSelectedTrack) {
	Core core;
	PanelPeer panel;
	Shown const start(core.start(panel.shown).toPush);
	CHECK_EQUAL(123, start.ccs[60]);
	CHECK_EQUAL(123, start.ccs[61]);
	surface::TrackKey track = kSelectedTrack;
	track.muted = true;
	CHECK_EQUAL(122, Shown(core.selected(track).toPush).ccs[60]); // white until the palette is DeluQ's, then amber
	track.soloed = true; // it plays: a mute would end the solo
	Shown const soloed(core.selected(track).toPush);
	CHECK_EQUAL(123, soloed.ccs[60]);
	CHECK_EQUAL(125, soloed.ccs[61]);
	Shown const none(core.selected({}).toPush);
	CHECK_EQUAL(123, none.ccs[61]);
}

// A key held as the page comes or goes ends as it began: SYNTH (CC 22), pressed on the Deluge, is let go there; a key of the
// page let go once it has gone presses and lets go nothing on the Deluge.
TEST(SurfaceMix, AKeyHeldAsThePageComesOrGoesEndsAsItBegan) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 22, 127}, panel);
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 22, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Button{5, 0}), Verb::release(Button{5, 0})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 22, 127}, panel);
	core.fromPush({0xB0, 104, 127}, panel);
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 22, 0}, panel);
	core.fromPush({0xB0, 104, 0}, panel);
	CHECK(panel.verbs.empty());
}

// Off the Mix page the track encoders turn the Deluge's again, as before (encoder 1 the upper gold knob); the
// tempo and swing encoders are the same on the page. A value of 0 is no turn.
TEST(SurfaceMix, OffTheMixPageTheTrackEncodersTurnTheDelugesAgain) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 71, 0}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 14, 1}, panel); // tempo
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::TEMPO, 1)}));
	core.fromPush({0xB0, 112, 127}, panel);
	panel.verbs.clear();
	core.fromPush({0xB0, 71, 8}, panel);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::MOD_1, 1)}));
}

// Steps short of a detent don't outlive the page either way: 7 steps on encoder 1, then Mix, then 1 more on the page
// and 1 after leaving it are no detent (where carrying the 7 would make one).
TEST(SurfaceMix, StepsShortOfADetentAreDroppedWhenMixToggles) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 71, 7}, panel);
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 71, 7}, panel);
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 51, 127}, panel); // Session leaves the page
	panel.verbs.clear();
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK(panel.verbs.empty());
}

TEST_GROUP(SurfacePageLeds){};

// docs/push2-ux-spec.md 9.2: "Page Left/Right: dim when scrolling is possible", by a bar, as the firmware says
// (scroll_command.h); off when not. Page Left is CC 62, Page Right CC 63; 16 is the white palette's dark gray. Only
// what changes is sent.
TEST(SurfacePageLeds, PageLedsAreDimWhenABarThatWayIsThere) {
	Core core;
	auto out = core.scrollable({.laterBar = true});
	CHECK(sent(out.toPush, {0xB0, 63, 16}));
	CHECK_FALSE(sent(out.toPush, {0xB0, 62, 16}));
	out = core.scrollable({.earlierBar = true});
	CHECK(sent(out.toPush, {0xB0, 62, 16}));
	CHECK(sent(out.toPush, {0xB0, 63, 0}));
	CHECK(core.scrollable({.earlierBar = true}).toPush.empty());
}

// start() blanks every button, then shows the Page LEDs as the firmware last said.
TEST(SurfacePageLeds, StartShowsThePageLedsAsTheyStand) {
	Core core;
	core.scrollable({.earlierBar = true, .laterBar = true});
	Shown const shown(core.start(kDark).toPush);
	CHECK_EQUAL(16, shown.ccs[62]);
	CHECK_EQUAL(16, shown.ccs[63]);
}

int main(int argc, char** argv) {
	return CommandLineTestRunner::RunAllTests(argc, argv);
}

TEST_GROUP(SurfaceTouchStrip) {
	Core core;
	PanelPeer panel;
	/// Push 2 doc, "2.10 Touch Strip": touched is note on, note 12, velocity 127; released velocity 0. The position is
	/// pitch bend, 0xE0, the low 7 bits first: 0x00 0x40 is the center, 8192; an eighth of the strip is 2048, 0x00 0x10.
	surface::Output touch(bool on) { return core.fromPush({0x90, 12, uint8_t(on ? 127 : 0)}, panel); }
	surface::Output at(int position) {
		return core.fromPush({0xE0, uint8_t(position & 0x7F), uint8_t(position >> 7)}, panel);
	}
	static Bytes config(uint8_t flags) { return {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x17, flags, 0xF7}; }
	/// Set Touch Strip LEDs (Push 2 doc, ID 0x19), one LED lit full (7), or none for -1: byte k holds LEDs 2k and 2k + 1.
	static Bytes point(int led) {
		Bytes bytes{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x19};
		for (int k = 0; k < 16; k++) {
			bytes.push_back(uint8_t((2 * k == led ? 7 : 0) | (2 * k + 1 == led ? 7 << 3 : 0)));
		}
		bytes.push_back(0xF7);
		return bytes;
	}
	static bool has(surface::Output const& out, Bytes const& message) {
		return std::ranges::find(out.sysexToPush, message) != out.sysexToPush.end();
	}
};

// Outside Note view a swipe up the strip is the Y encoder's detents up (front_panel.h's turn, as Push 2 track encoder
// 8 gives them), one for each eighth moved from where the finger landed. The touch itself presses nothing.
TEST(SurfaceTouchStrip, OutsideNoteViewASwipeIsTheYEncodersDetents) {
	touch(true);
	at(8192);
	at(8192 + 2048);
	at(8192 + 3 * 2048);
	touch(false);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::SCROLL_Y, 1), Verb::turn(DelugeEncoder::SCROLL_Y, 2)}));
}

// Down is detents down; outside Note view the strip bends nothing.
TEST(SurfaceTouchStrip, ASwipeDownIsDetentsDownAndNoBend) {
	touch(true);
	at(16320);
	at(16320 - 2048);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::SCROLL_Y, -1)}));
}

// At start the strip is set for scrolling (Push 2 doc, Touch Strip Configuration, 0x03: the host lights the LEDs by
// sysex, pitch bend sent), its LEDs dark until the firmware says where the view is; at stop its default (0x68) is back.
TEST(SurfaceTouchStrip, StartSetsTheStripForScrollingAndStopPutsItsDefaultBack) {
	auto const started = core.start(kDark);
	CHECK(has(started, config(0x03)));
	CHECK(has(started, point(-1)));
	CHECK(has(core.stop(panel), config(0x68)));
}

// Where the firmware says the view is among its rows lights one LED: 4 rows below and 4 above is the middle, LED 15.
// Said again unchanged, nothing is sent.
TEST(SurfaceTouchStrip, TheRowPlaceLightsOneLedOnTheStrip) {
	CHECK((core.rowPlace(touch_strip_command::RowPlace{4, 4}).sysexToPush == std::vector<Bytes>{point(15)}));
	CHECK(core.rowPlace(touch_strip_command::RowPlace{4, 4}).sysexToPush.empty());
}

// With 1 row above, a swipe up three eighths turns the Y encoder 1 detent, not 3 the firmware would refuse whole.
TEST(SurfaceTouchStrip, ASwipeStaysWithinTheRowsTheFirmwareSays) {
	core.rowPlace(touch_strip_command::RowPlace{6, 1});
	touch(true);
	at(0);
	at(3 * 2048);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::SCROLL_Y, 1)}));
}

// A swipe the firmware doesn't scroll for (Shift held makes the Y encoder's turn a color shift; its push held, a
// transpose) leaves where the firmware says the view is unchanged. Once the strip is let go, the firmware's place is
// taken again even so: the LED goes back to it, and the next swipe has all the rows there are.
TEST(SurfaceTouchStrip, AfterASwipeTheFirmwareDidntScrollForItsPlaceIsTakenAgain) {
	core.rowPlace(touch_strip_command::RowPlace{0, 5});
	touch(true);
	at(0);
	at(2 * 2048);
	touch(false);
	CHECK((core.rowPlace(touch_strip_command::RowPlace{0, 5}).sysexToPush == std::vector<Bytes>{point(0)}));
	panel.verbs.clear();
	touch(true);
	at(0);
	at(5 * 2048);
	CHECK((panel.verbs == Verbs{Verb::turn(DelugeEncoder::SCROLL_Y, 5)}));
}

// Push 2 doc, General Command Format: before the next command the host should wait for the reply to the last, or
// replies may be dropped. So while the palette is read (SurfacePalette), the strip's sysex waits: its LEDs for a place
// said mid-read go out once the last entry's reply has come, after the palette's own, the latest only.
TEST(SurfaceTouchStrip, TheStripsSysexWaitsForThePaletteRead) {
	core.start(kDark);
	CHECK(core.rowPlace(touch_strip_command::RowPlace{0, 4}).sysexToPush.empty());
	CHECK(core.rowPlace(touch_strip_command::RowPlace{4, 4}).sysexToPush.empty());
	surface::Output last;
	for (uint8_t i = 1; i <= 63; i++) {
		last = core.fromPushSysex(Bytes{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, i, 0, 0, 0, 0, 0, 0, 0, 0, 0xF7});
	}
	CHECK_EQUAL(0x05, last.sysexToPush[63][6]); // The palette reapplied, then the strip
	CHECK((std::vector<Bytes>(last.sysexToPush.begin() + 64, last.sysexToPush.end()) == std::vector<Bytes>{point(15)}));
}

TEST_GROUP(SurfaceWavCombo){};

// docs/ux/master-record.md section 2: Setup (CC 30) held, then Record (CC 86) pressed, is the WAV take's combo. The
// Deluge sees neither press nor the release of Record, even when Setup is let go first.
TEST(SurfaceWavCombo, SetupHeldThenRecordIsTheComboAndTheDelugeSeesNothing) {
	Core core;
	PanelPeer panel;
	CHECK_FALSE(core.fromPush({0xB0, 30, 127}, panel).wavCombo);
	CHECK(core.fromPush({0xB0, 86, 127}, panel).wavCombo);
	CHECK_FALSE(core.fromPush({0xB0, 30, 0}, panel).wavCombo); // Setup let go first
	CHECK_FALSE(core.fromPush({0xB0, 86, 0}, panel).wavCombo); // Record's release swallowed
	CHECK(panel.verbs.empty());
	CHECK_FALSE(core.mixShown());
}

// Record without Setup is the Deluge's RECORD, (8, 2), as before.
TEST(SurfaceWavCombo, RecordAloneIsTheDelugesRecord) {
	Core core;
	PanelPeer panel;
	CHECK_FALSE(core.fromPush({0xB0, 86, 127}, panel).wavCombo);
	core.fromPush({0xB0, 86, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Button{8, 2}), Verb::release(Button{8, 2})}));
}

// Setup tapped alone leaves the Mix page, on its release now; Setup used in the combo leaves it shown.
TEST(SurfaceWavCombo, SetupTappedLeavesMixOnReleaseButNotAfterTheCombo) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 30, 127}, panel);
	CHECK(core.mixShown()); // not on the press
	Shown left(core.fromPush({0xB0, 30, 0}, panel).toPush);
	CHECK_FALSE(core.mixShown());
	CHECK_EQUAL(16, left.ccs[112]); // Mix dim (docs/ux/push-button-leds.md section 3.2)
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 30, 127}, panel);
	core.fromPush({0xB0, 86, 127}, panel);
	core.fromPush({0xB0, 86, 0}, panel);
	core.fromPush({0xB0, 30, 0}, panel);
	CHECK(core.mixShown());
	CHECK(panel.verbs.empty());
}

// Record held first, then Setup: the Deluge's RECORD, held; no take. Once Record is let go, Setup still held makes the
// next Record press the combo.
TEST(SurfaceWavCombo, RecordHeldFirstIsTheDelugesAndNoTake) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 86, 127}, panel);
	CHECK_FALSE(core.fromPush({0xB0, 30, 127}, panel).wavCombo);
	core.fromPush({0xB0, 86, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Button{8, 2}), Verb::release(Button{8, 2})}));
	CHECK(core.fromPush({0xB0, 86, 127}, panel).wavCombo);
}

// Setup's LED is the runner's (docs/ux/push-button-leds.md section 3.2), told by the core whether Setup is held: from
// its press to its release, and not after the Push 2 is gone.
TEST(SurfaceWavCombo, TheCoreSaysWhetherSetupIsHeld) {
	Core core;
	PanelPeer panel;
	CHECK_FALSE(core.setupHeld());
	core.fromPush({0xB0, 30, 127}, panel);
	CHECK_TRUE(core.setupHeld());
	core.fromPush({0xB0, 30, 0}, panel);
	CHECK_FALSE(core.setupHeld());
	core.fromPush({0xB0, 30, 127}, panel);
	core.releaseAll(panel);
	CHECK_FALSE(core.setupHeld());
}

// A Push replug forgets the presses held: no combo from a Setup held before it.
TEST(SurfaceWavCombo, AReplugForgetsSetupHeld) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 30, 127}, panel);
	core.start(kDark);
	CHECK_FALSE(core.fromPush({0xB0, 86, 127}, panel).wavCombo);
	CHECK((panel.verbs == Verbs{Verb::press(Button{8, 2})}));
}

// The Device page (docs/ux/push-device-page.md sections 5 and 6), which mapping::kDevicePage turns on.
namespace {
struct DeviceCore : Core {
	DeviceCore() { enableDevicePage(true); }
};
constexpr Button kShift{8, 0};
constexpr Button kAffectEntire{3, 0};
} // namespace

TEST_GROUP(SurfaceDevice){};

// With the page off, Device is the Deluge's AFFECT ENTIRE, as ever, and opens nothing.
TEST(SurfaceDevice, WithThePageOffDeviceIsAffectEntire) {
	Core core;
	core.enableDevicePage(false);
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	CHECK_FALSE(core.deviceShown());
	CHECK((panel.verbs == Verbs{Verb::press(kAffectEntire), Verb::release(kAffectEntire)}));
}

// M24's map of models (docs/ux/push-device-page-m24.md section 2): with the first step of MODEL, not with a touch; until the
// finger lifts or another control is turned.
TEST(SurfaceDevice, TheMapOfModelsComesWithATurnAndGoesWithTheFinger) {
	DeviceCore core;
	PanelPeer panel;
	core.device(1, 5, 0, false, 1, 0, true);
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK_FALSE(core.mapShown()); // the page isn't there
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.fromPush({0x90, 0, 127}, panel);
	CHECK_FALSE(core.mapShown());
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK(core.mapShown());
	core.tick(10, panel);
	CHECK(core.mapShown()); // as long as the finger rests there
	core.fromPush({0x90, 0, 0}, panel);
	CHECK_FALSE(core.mapShown());
	core.fromPush({0xB0, 71, 127}, panel);
	CHECK(core.mapShown());
	core.fromPush({0xB0, 73, 1}, panel);
	CHECK_FALSE(core.mapShown());
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK(core.mapShown());
	core.fromPush({0xB0, 103, 127}, panel); // SHAPE
	core.fromPush({0xB0, 103, 0}, panel);
	CHECK_FALSE(core.mapShown());
	core.fromPush({0xB0, 71, 1}, panel); // ATTACK
	CHECK_FALSE(core.mapShown());
	core.fromPush({0xB0, 102, 127}, panel);
	core.fromPush({0xB0, 102, 0}, panel);
	CHECK_FALSE(core.mapShown());
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK(core.mapShown());
	core.device(2, 5, 0, false, 1, 0, true); // another track
	CHECK_FALSE(core.mapShown());
}

TEST(SurfaceDevice, TheMapGoesAMomentAfterTheLastTurnWhereNoTouchIsFelt) {
	DeviceCore core;
	PanelPeer panel;
	core.device(1, 5, 0, false, 1, 0, true);
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.tick(10, panel);
	core.fromPush({0xB0, 71, 1}, panel);
	core.tick(11, panel);
	core.fromPush({0xB0, 71, 1}, panel);
	core.tick(12.4, panel);
	CHECK(core.mapShown());
	core.tick(12.5, panel);
	CHECK_FALSE(core.mapShown());
}

TEST(SurfaceDevice, ASynthWithoutAMapShowsNone) {
	DeviceCore core;
	PanelPeer panel;
	core.device(1, 1, 0);
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK_FALSE(core.mapShown());
}

// Device opens the page and pressed again closes it; the Deluge sees neither. Its light is 127 open and 16 closed.
// Session, Clip and Note leave it open and go to the Deluge; Mix, Automate, Browse and Setup leave it.
TEST(SurfaceDevice, DeviceTogglesThePageAndSessionClipAndNoteKeepIt) {
	DeviceCore core;
	PanelPeer panel;
	Shown const on(core.fromPush({0xB0, 110, 127}, panel).toPush);
	core.fromPush({0xB0, 110, 0}, panel);
	CHECK(core.deviceShown());
	CHECK_EQUAL(127, on.ccs[110]);
	CHECK(panel.verbs.empty());
	for (uint8_t const stays : {51, 113, 50}) {
		core.fromPush({0xB0, stays, 127}, panel);
		core.fromPush({0xB0, stays, 0}, panel);
		CHECK(core.deviceShown());
	}
	CHECK_EQUAL(6u, panel.verbs.size()); // to the Deluge, each
	Shown const off(core.fromPush({0xB0, 110, 127}, panel).toPush);
	core.fromPush({0xB0, 110, 0}, panel);
	CHECK_FALSE(core.deviceShown());
	CHECK_EQUAL(16, off.ccs[110]);
	for (uint8_t const leaves : {112, 89, 111}) {
		core.fromPush({0xB0, 110, 127}, panel);
		core.fromPush({0xB0, 110, 0}, panel);
		CHECK(core.deviceShown());
		core.fromPush({0xB0, leaves, 127}, panel);
		core.fromPush({0xB0, leaves, 0}, panel);
		CHECK_FALSE(core.deviceShown());
		if (core.mixShown()) {
			core.fromPush({0xB0, 112, 127}, panel);
			core.fromPush({0xB0, 112, 0}, panel);
		}
	}
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.fromPush({0xB0, 30, 127}, panel); // Setup, tapped
	core.fromPush({0xB0, 30, 0}, panel);
	CHECK_FALSE(core.deviceShown());
}

// Browse leaves the page for the Deluge's browser, and the page is back when that has closed (the engine's state says
// whether a UI is open over the view): with its light, and its keys round the display.
TEST(SurfaceDevice, ThePageComesBackWhenTheBrowserBrowseOpenedCloses) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.fromPush({0xB0, 111, 127}, panel);
	core.fromPush({0xB0, 111, 0}, panel);
	CHECK_FALSE(core.deviceShown());
	core.device(0, 1, false, false); // the browser isn't open yet
	CHECK_FALSE(core.deviceShown());
	core.device(0, 1, false, true);
	core.device(0, 1, false, true);
	CHECK_FALSE(core.deviceShown());
	Shown const back(core.device(0, 1, false, false).toPush);
	CHECK(core.deviceShown());
	CHECK_EQUAL(127, back.ccs[110]);
	CHECK(back.ccs[surface::mapping::sidebarCC({surface::mapping::kMuteColumn, 0})] >= 0); // the keys are the page's again
	// and once only: a menu opened and closed later brings nothing back
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	CHECK_FALSE(core.deviceShown());
	core.device(0, 1, false, true);
	core.device(0, 1, false, false);
	CHECK_FALSE(core.deviceShown());
}

// Not when another page was asked for while the browser was open, nor when Browse opened no browser: a menu closing
// some time later must not put the page up.
TEST(SurfaceDevice, ThePageStaysAwayAfterAnotherPageOrWithNoBrowser) {
	for (uint8_t const other : {112, 110, 89}) {
		DeviceCore core;
		PanelPeer panel;
		core.fromPush({0xB0, 110, 127}, panel);
		core.fromPush({0xB0, 110, 0}, panel);
		core.fromPush({0xB0, 111, 127}, panel);
		core.fromPush({0xB0, 111, 0}, panel);
		core.device(0, 1, false, true);
		core.fromPush({0xB0, other, 127}, panel);
		core.fromPush({0xB0, other, 0}, panel);
		bool const shown = core.deviceShown(); // Device itself opens it, as ever
		core.device(0, 1, false, false);
		CHECK_EQUAL(shown, core.deviceShown());
		CHECK_EQUAL(other == 110, core.deviceShown());
	}
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.fromPush({0xB0, 111, 127}, panel);
	core.fromPush({0xB0, 111, 0}, panel);
	for (int i = 0; i < 20; i++) {
		core.device(0, 1, false, false);
	}
	core.device(0, 1, false, true);
	core.device(0, 1, false, false);
	CHECK_FALSE(core.deviceShown());
	// Browse pressed with the page closed brings nothing either
	core.fromPush({0xB0, 111, 127}, panel);
	core.fromPush({0xB0, 111, 0}, panel);
	core.device(0, 1, false, true);
	core.device(0, 1, false, false);
	CHECK_FALSE(core.deviceShown());
}

// Mix and Device are never both shown.
TEST(SurfaceDevice, DeviceLeavesTheMixPageAndMixTheDevicePage) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0xB0, 110, 127}, panel);
	CHECK(core.deviceShown());
	CHECK_FALSE(core.mixShown());
	core.fromPush({0xB0, 112, 127}, panel);
	CHECK(core.mixShown());
	CHECK_FALSE(core.deviceShown());
}

// Shift + Device is AFFECT ENTIRE and opens nothing. The Deluge doesn't see Shift with it: Shift is let go there first,
// after the command that keeps it from latching; AFFECT ENTIRE's release follows Device's, and Shift, still held, is the
// Deluge's again.
TEST(SurfaceDevice, ShiftAndDeviceIsAffectEntireWithoutShift) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 110, 127}, panel);
	CHECK_FALSE(core.deviceShown());
	CHECK((panel.verbs
	       == Verbs{Verb::press(kShift), Verb::command(command_path::ShiftUsed{}), Verb::release(kShift),
	                Verb::press(kAffectEntire)}));
	panel.verbs.clear();
	core.fromPush({0xB0, 110, 0}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::release(kAffectEntire), Verb::press(kShift), Verb::command(command_path::ShiftUsed{})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 49, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::release(kShift)}));
}

// Shift let go while Device is still held: AFFECT ENTIRE stays held until Device's release, and Shift isn't let go on the
// Deluge a second time, nor pressed again.
TEST(SurfaceDevice, DevicesReleaseAfterShiftWasLetGoStillLetsAffectEntireGo) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 110, 127}, panel);
	panel.verbs.clear();
	core.fromPush({0xB0, 49, 0}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0xB0, 110, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::release(kAffectEntire)}));
	CHECK_FALSE(core.deviceShown());
}

// AFFECT ENTIRE held by Device counts as held for FrontPanel::nothingHeld(), with Shift let go before it too. What only the
// page holds, Delete and touched encoders, doesn't keep the firmware from being told.
TEST(SurfaceDevice, TheFirmwareIsToldNothingIsHeldOnlyAfterAffectEntire) {
	DeviceCore core;
	PanelPeer panel;
	double now = 100;
	auto const told = [&] { return std::ranges::count(panel.verbs, Verb::nothingHeld()); };
	auto const wait = [&](double seconds) {
		for (double const until = now + seconds; now < until; now += 0.01) {
			core.tick(now, panel);
		}
	};
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 49, 0}, panel);
	wait(1);
	CHECK_EQUAL(0, told());
	core.fromPush({0xB0, 110, 0}, panel);
	wait(1);
	CHECK_EQUAL(1, told());

	core.fromPush({0xB0, 110, 127}, panel); // the page, and Device stays held
	CHECK(core.deviceShown());
	core.fromPush({0xB0, 118, 127}, panel); // Delete
	CHECK(core.deleteHeld());
	core.fromPush({0x90, 0, 127}, panel); // a finger on the first encoder
	wait(1);
	CHECK_EQUAL(1, told()); // nothing the firmware knows of was held
	core.fromPush({0x90, 55, 100}, panel);
	core.fromPush({0x80, 55, 0}, panel);
	wait(1);
	CHECK_EQUAL(2, told());
}

// The Push 2 gone with AFFECT ENTIRE held: the Deluge lets it go, and Shift, which it let go already, not again. Nor does
// the page still hold anything.
TEST(SurfaceDevice, APush2GoneLetsAffectEntireGo) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 49, 127}, panel);
	core.fromPush({0xB0, 110, 127}, panel);
	panel.verbs.clear();
	core.releaseAll(panel);
	CHECK((panel.verbs == Verbs{Verb::release(kAffectEntire)}));

	core.fromPush({0xB0, 110, 127}, panel);
	CHECK(core.deviceShown());
	core.fromPush({0xB0, 118, 127}, panel);
	core.fromPush({0x90, 0, 127}, panel);
	core.releaseAll(panel);
	CHECK_FALSE(core.deleteHeld());
	CHECK_EQUAL(0, core.touched());
}

// On the page, on a track with a hosted engine, track encoder n turns control n, with the track and engine the engine
// last told; without a hosted engine the encoders are the Deluge's.
TEST(SurfaceDevice, TheEncodersTurnTheHostedEnginesControls) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.device(2, 1, false);
	core.fromPush({0xB0, 71, 3}, panel);
	core.fromPush({0xB0, 78, 126}, panel);
	using command_path::TurnHosted;
	CHECK((panel.verbs
	       == Verbs{Verb::command(TurnHosted{.track = 2, .engine = 1, .control = 0, .steps = 3}),
	                Verb::command(TurnHosted{.track = 2, .engine = 1, .control = 7, .steps = -2})}));
	panel.verbs.clear();
	core.device(1, 0, false);
	core.fromPush({0xB0, 71, 3}, panel);
	for (Verb const& verb : panel.verbs) {
		CHECK(verb.kind != Verb::Kind::command);
	}
}

// The keys below the display select tracks as on the Mix page; the keys above do nothing and are dark.
TEST(SurfaceDevice, TheLowerKeysSelectTracksAndTheUpperKeysDoNothing) {
	DeviceCore core;
	PanelPeer panel;
	core.tracks(twoTracks());
	core.selectable(true);
	Shown const opened(core.fromPush({0xB0, 110, 127}, panel).toPush);
	core.fromPush({0xB0, 20, 127}, panel);
	core.fromPush({0xB0, 20, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(command_path::SelectTrack{.window = 0, .strip = 0})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 102, 127}, panel);
	core.fromPush({0xB0, 102, 0}, panel);
	CHECK(panel.verbs.empty());
	for (int cc = 102; cc < 110; cc++) {
		CHECK_EQUAL(0, opened.ccs[cc]);
	}
}

// A touch of an encoder (notes 0 to 7) on the page is told, and starts an undo step of its own; on the Mix page too.
TEST(SurfaceDevice, ATouchIsToldAndStartsANewEdit) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0x90, 3, 127}, panel);
	CHECK(panel.verbs.empty()); // no page: nothing to turn
	core.fromPush({0x90, 3, 0}, panel);
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0x90, 3, 127}, panel);
	CHECK_EQUAL(1 << 3, int(core.touched()));
	CHECK((panel.verbs == Verbs{Verb::command(command_path::NewEdit{})}));
	core.fromPush({0x80, 3, 0}, panel);
	CHECK_EQUAL(0, int(core.touched()));
	panel.verbs.clear();
	core.fromPush({0xB0, 112, 127}, panel);
	core.fromPush({0x90, 0, 127}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(command_path::NewEdit{})}));
}

// Delete held and an encoder touched puts its control back, on the touch's press only; that encoder turns nothing until
// the finger lifts, and no encoder turns while Delete is held. Delete is dark with nothing to put back, 16 with
// something, 127 held.
TEST(SurfaceDevice, DeleteAndATouchPutsTheControlBack) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	CHECK(core.device(2, 1, false).toPush.empty()); // dark, as it was
	CHECK_EQUAL(16, Shown(core.device(2, 1, true).toPush).ccs[118]);
	CHECK_EQUAL(127, Shown(core.fromPush({0xB0, 118, 127}, panel).toPush).ccs[118]);
	core.fromPush({0xB0, 72, 5}, panel);
	CHECK(panel.verbs.empty()); // Delete held: nothing turns
	core.fromPush({0x90, 1, 127}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::command(command_path::NewEdit{}),
	                Verb::command(command_path::ResetHosted{.track = 2, .engine = 1, .control = 1})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 118, 0}, panel);
	core.fromPush({0xB0, 72, 5}, panel);
	CHECK(panel.verbs.empty()); // the finger still rests
	core.fromPush({0x90, 1, 0}, panel);
	core.fromPush({0xB0, 72, 5}, panel);
	CHECK_EQUAL(1u, panel.verbs.size());
}

// A finger resting on an encoder through a track change puts nothing back there, with Delete pressed after, and its
// turns do nothing until it lifts.
TEST(SurfaceDevice, AFingerRestingThroughATrackChangeResetsNothing) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.device(2, 1, true);
	core.fromPush({0x90, 4, 127}, panel);
	panel.verbs.clear();
	core.device(3, 1, true);
	core.fromPush({0xB0, 118, 127}, panel);
	core.fromPush({0xB0, 118, 0}, panel);
	core.fromPush({0xB0, 75, 5}, panel);
	CHECK(panel.verbs.empty());
}

// The page's input from the engine's status: a hosted synth's controls with their positions from the param values (a
// bipolar one from its center), and an automated control that is overridden told as that.
TEST(SurfaceDevice, ThePagesInputIsMadeFromTheEnginesStatus) {
	engine_status::Status status{};
	status.song = true;
	status.currentTrack = 3;
	status.device.engine = 1;
	snprintf(status.device.engineName, sizeof status.device.engineName, "FM1-8P");
	snprintf(status.device.soundName, sizeof status.device.soundName, "SOUNDTRACK");
	status.device.heldStep = true;
	engine_status::DeviceControl& cutoff = status.device.controls[0];
	snprintf(cutoff.name, sizeof cutoff.name, "CUTOFF");
	snprintf(cutoff.text, sizeof cutoff.text, "442 Hz");
	cutoff.value = 0;
	cutoff.presetValue = INT32_MIN;
	cutoff.state = engine_status::DeviceControl::State::automated;
	cutoff.overridden = true;
	engine_status::DeviceControl& amount = status.device.controls[2];
	snprintf(amount.name, sizeof amount.name, "ENV AMT");
	amount.bipolar = true;
	amount.value = -1073741824;
	amount.idle = true;
	surface::device::Input const input = surface::device::inputOf(status);
	CHECK_EQUAL(3, input.track);
	CHECK(input.shows == surface::device::Shows::controls);
	CHECK(input.step);
	STRCMP_EQUAL("FM1-8P", input.engine);
	STRCMP_EQUAL("SOUNDTRACK", input.preset);
	STRCMP_EQUAL("CUTOFF", input.controls[0].name);
	STRCMP_EQUAL("442 Hz", input.controls[0].text);
	DOUBLES_EQUAL(0.5, input.controls[0].position, 1e-6);
	DOUBLES_EQUAL(0.0, input.controls[0].preset, 1e-6);
	CHECK(input.controls[0].state == surface::device::State::overridden);
	DOUBLES_EQUAL(-0.5, input.controls[2].position, 1e-6);
	CHECK(input.controls[2].idle);
	CHECK_EQUAL(0, int(input.controls[1].name[0]));
	CHECK_FALSE(input.drum);
	// the same engine on a kit's drum: the page says how to get to the kit
	status.device.kit = true;
	CHECK(surface::device::inputOf(status).drum);
	CHECK(surface::device::inputOf(status).shows == surface::device::Shows::controls);
	// no hosted engine: the gold knobs, as the engine names them, and whose they are
	status.device = {};
	status.device.kit = true;
	status.device.whose = engine_status::Device::Whose::drum;
	engine_status::GoldKnob& upper = status.device.gold[0];
	snprintf(upper.name, sizeof upper.name, "LPF frequency");
	upper.number = 50;
	upper.position = 128;
	engine_status::GoldKnob& lower = status.device.gold[1];
	snprintf(lower.name, sizeof lower.name, "Pan");
	lower.number = -13;
	lower.position = 31;
	lower.bipolar = lower.pan = true;
	surface::device::Input const kit = surface::device::inputOf(status);
	CHECK(kit.shows == surface::device::Shows::goldKnobs);
	CHECK(kit.whose == surface::device::Whose::drum);
	CHECK_FALSE(kit.drum);
	STRCMP_EQUAL("LPF frequency", kit.gold[0].name);
	CHECK_EQUAL(50, kit.gold[0].number);
	CHECK_EQUAL(128, kit.gold[0].position);
	STRCMP_EQUAL("Pan", kit.gold[1].name);
	CHECK_EQUAL(-13, kit.gold[1].number);
	CHECK(kit.gold[1].pan && kit.gold[1].bipolar);
	status.device.whose = engine_status::Device::Whose::song;
	CHECK(surface::device::inputOf(status).whose == surface::device::Whose::song);
}

// The page's Hand from the core: the encoder touched and Delete held.
TEST(SurfaceDevice, ThePagesHandIsMadeFromTheCore) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	CHECK_FALSE(surface::device::handOf(core).touched.has_value());
	core.fromPush({0x90, 5, 127}, panel);
	core.fromPush({0xB0, 118, 127}, panel);
	surface::device::Hand const hand = surface::device::handOf(core);
	CHECK_EQUAL(5, hand.touched.value_or(-1));
	CHECK(hand.remove);
	CHECK_FALSE(hand.mute);
}

// A synth with settings (docs/ux/push-device-page-2.md section 2): the first upper keys are its pages, MAIN and the
// engine's own, the one shown bright and the others dim; the rest are dark and do nothing. The encoders turn, and Delete
// and a touch puts back, what the page shown has.
TEST(SurfaceDevice, ASynthWithSettingsHasItsPagesOnTheUpperKeys) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	Shown const keys(core.device(2, 4, 0, false, 2, 7).toPush);
	CHECK_EQUAL(122, keys.ccs[102]);
	CHECK_EQUAL(123, keys.ccs[103]);
	CHECK_EQUAL(123, keys.ccs[104]);
	for (int cc = 105; cc < 110; cc++) {
		CHECK_EQUAL(0, keys.ccs[cc]);
	}
	CHECK_EQUAL(0, core.devicePage());
	Shown const shape(core.fromPush({0xB0, 103, 127}, panel).toPush);
	core.fromPush({0xB0, 103, 0}, panel);
	CHECK_EQUAL(1, core.devicePage());
	CHECK_EQUAL(123, shape.ccs[102]);
	CHECK_EQUAL(122, shape.ccs[103]);
	CHECK_EQUAL(123, shape.ccs[104]);
	core.fromPush({0xB0, 105, 127}, panel); // no page of this synth's
	core.fromPush({0xB0, 105, 0}, panel);
	CHECK_EQUAL(1, core.devicePage());
	CHECK(panel.verbs.empty()); // the keys are the host's: the firmware hears of none
	core.fromPush({0xB0, 71, 3}, panel);
	using command_path::ResetHosted;
	using command_path::TurnHosted;
	CHECK((panel.verbs == Verbs{Verb::command(TurnHosted{.track = 2, .engine = 4, .control = 0, .steps = 3, .page = 1})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 104, 127}, panel);
	core.fromPush({0xB0, 104, 0}, panel);
	core.fromPush({0xB0, 118, 127}, panel);
	core.fromPush({0x90, 7, 127}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::command(command_path::NewEdit{}),
	                Verb::command(ResetHosted{.track = 2, .engine = 4, .control = 7, .page = 2})}));
	// a synth without settings: no keys, and the encoders turn its controls
	Shown const none(core.device(3, 1, 0).toPush);
	for (int cc = 102; cc < 110; cc++) {
		CHECK_EQUAL(0, none.ccs[cc]);
	}
}

// The page chosen stays from drum to drum and track to track; a synth without that page shows MAIN, and the choice comes
// back with the next that has it. Device opens the page on MAIN.
TEST(SurfaceDevice, ThePageChosenStaysAndDeviceOpensOnMain) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.device(0, 4, 0, false, 2, 7);
	core.fromPush({0xB0, 104, 127}, panel);
	core.fromPush({0xB0, 104, 0}, panel);
	CHECK_EQUAL(2, core.devicePage());
	CHECK(core.device(0, 4, 0, false, 2, 8).toPush.empty()); // the kit's next drum: the same page, the same lights
	CHECK_EQUAL(2, core.devicePage());
	Shown const fm(core.device(1, 1, 0, false, 0, 9).toPush); // FM1-8P has none
	CHECK_EQUAL(0, core.devicePage());
	CHECK_EQUAL(0, fm.ccs[102]);
	CHECK_EQUAL(0, fm.ccs[104]);
	panel.verbs.clear();
	core.fromPush({0xB0, 71, 3}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::command(command_path::TurnHosted{.track = 1, .engine = 1, .control = 0, .steps = 3})}));
	Shown const onePage(core.device(2, 5, 0, false, 1, 3).toPush); // a synth with one page: MAIN again, two keys
	CHECK_EQUAL(0, core.devicePage());
	CHECK_EQUAL(122, onePage.ccs[102]);
	CHECK_EQUAL(123, onePage.ccs[103]);
	CHECK_EQUAL(0, onePage.ccs[104]);
	core.device(0, 4, 0, false, 2, 7);
	core.fromPush({0xB0, 102, 127}, panel); // MAIN, by its key: the choice is MAIN now
	core.fromPush({0xB0, 102, 0}, panel);
	Shown const fewer(core.device(2, 5, 0, false, 1, 3).toPush); // from three keys to two, the page the same
	CHECK_EQUAL(122, fewer.ccs[102]);
	CHECK_EQUAL(0, fewer.ccs[104]);
	core.fromPush({0xB0, 103, 127}, panel);
	core.fromPush({0xB0, 103, 0}, panel);
	core.device(0, 4, 0, false, 2, 7);
	core.fromPush({0xB0, 104, 127}, panel); // TRIM again
	core.fromPush({0xB0, 104, 0}, panel);
	core.device(1, 1, 0, false, 0, 9);
	Shown const back(core.device(0, 4, 0, false, 2, 7).toPush);
	CHECK_EQUAL(2, core.devicePage());
	CHECK_EQUAL(123, back.ccs[102]);
	CHECK_EQUAL(122, back.ccs[104]);
	core.fromPush({0xB0, 110, 127}, panel); // closed
	core.fromPush({0xB0, 110, 0}, panel);
	Shown const opened(core.fromPush({0xB0, 110, 127}, panel).toPush);
	CHECK_EQUAL(0, core.devicePage());
	CHECK_EQUAL(122, opened.ccs[102]);
	CHECK_EQUAL(123, opened.ccs[104]);
}

// Delete's light is for what the page shown has to put back: a finger can't reset what isn't shown.
TEST(SurfaceDevice, DeleteIsLitForWhatThePageShownHasChanged) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	Shown const main(core.device(0, 4, 0b010, false, 2, 7).toPush); // something on SHAPE
	CHECK(main.ccs[118] <= 0);
	Shown const shape(core.fromPush({0xB0, 103, 127}, panel).toPush);
	CHECK_EQUAL(16, shape.ccs[118]);
	Shown const trim(core.fromPush({0xB0, 104, 127}, panel).toPush);
	CHECK_EQUAL(0, trim.ccs[118]);
}

// Whose a turn is, this clip's or every clip's, is said when a page is chosen and at the first turn after the page was
// opened or the sound changed (Core::deviceSaid() counts the times), not at every turn.
TEST(SurfaceDevice, WhoseATurnIsIsSaidAtThePagesKeyAndTheFirstTurn) {
	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.device(0, 4, 0, false, 2, 7);
	uint32_t said = core.deviceSaid();
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK_EQUAL(said + 1, core.deviceSaid()); // the first turn on the page
	core.fromPush({0xB0, 71, 1}, panel);
	core.fromPush({0xB0, 72, 1}, panel);
	CHECK_EQUAL(said + 1, core.deviceSaid());
	core.fromPush({0xB0, 103, 127}, panel);
	CHECK_EQUAL(said + 2, core.deviceSaid()); // the page chosen
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK_EQUAL(said + 2, core.deviceSaid()); // it has just said so
	core.device(0, 4, 0, false, 2, 8);         // another drum
	core.fromPush({0xB0, 71, 1}, panel);
	core.fromPush({0xB0, 71, 1}, panel);
	CHECK_EQUAL(said + 3, core.deviceSaid());
	core.fromPush({0xB0, 103, 127}, panel); // the same page asked for again: said again
	CHECK_EQUAL(said + 4, core.deviceSaid());
}

// The page's input for a synth with settings: its pages by name, each setting as a control with why it is idle, how
// many clips the track has and whether Record is on. The hand has the page shown and Shift.
TEST(SurfaceDevice, ThePagesInputHasTheSettingsAndTheHandThePage) {
	engine_status::Status status{};
	status.song = true;
	status.currentTrack = 0;
	status.device.engine = 4;
	status.device.kit = true;
	status.device.settingPages = 2;
	status.device.clips = 3;
	status.device.recordOn = true;
	snprintf(status.device.pageNames[0], sizeof status.device.pageNames[0], "SHAPE");
	snprintf(status.device.pageNames[1], sizeof status.device.pageNames[1], "TRIM");
	engine_status::DeviceControl& fine = status.device.settings[1][0];
	snprintf(fine.name, sizeof fine.name, "FINE");
	snprintf(fine.text, sizeof fine.text, "+12 ct");
	snprintf(fine.why, sizeof fine.why, "MIX NOISE");
	fine.bipolar = fine.idle = true;
	fine.value = 1073741824;
	fine.state = engine_status::DeviceControl::State::set;
	snprintf(status.device.controls[2].name, sizeof status.device.controls[2].name, "DROPTIME");
	snprintf(status.device.controls[2].why, sizeof status.device.controls[2].why, "NO DROP");
	surface::device::Input const input = surface::device::inputOf(status);
	CHECK_EQUAL(2, int(input.pages));
	CHECK_EQUAL(3, int(input.clips));
	CHECK(input.recordOn);
	STRCMP_EQUAL("SHAPE", input.pageNames[0]);
	STRCMP_EQUAL("TRIM", input.pageNames[1]);
	STRCMP_EQUAL("FINE", input.settings[1][0].name);
	STRCMP_EQUAL("+12 ct", input.settings[1][0].text);
	STRCMP_EQUAL("MIX NOISE", input.settings[1][0].why);
	DOUBLES_EQUAL(0.5, input.settings[1][0].position, 1e-9);
	CHECK(input.settings[1][0].state == surface::device::State::set);
	CHECK(input.settings[1][0].idle);
	STRCMP_EQUAL("", input.settings[0][0].name);
	STRCMP_EQUAL("NO DROP", input.controls[2].why);
	status.device.settingPages = 9; // more than the page has keys for
	CHECK_EQUAL(surface::device::kSettingPages, int(surface::device::inputOf(status).pages));

	DeviceCore core;
	PanelPeer panel;
	core.fromPush({0xB0, 110, 127}, panel);
	core.fromPush({0xB0, 110, 0}, panel);
	core.device(0, 4, 0, false, 2, 7);
	core.fromPush({0xB0, 104, 127}, panel);
	CHECK_EQUAL(2, surface::device::handOf(core).page);
	CHECK_FALSE(surface::device::handOf(core).shift);
	core.fromPush({0xB0, 49, 127}, panel);
	CHECK(surface::device::handOf(core).shift);
}

// push2-ux-spec section 8: Quantize (CC 116) held, the tempo encoder (CC 14) quantizes; tapped, it says so. It is no
// Deluge button any more (it was SYNC SCALING), and is dim where there is a clip to quantize.
TEST_GROUP(SurfaceQuantize){};

TEST(SurfaceQuantize, HeldTheTempoEncoderQuantizes) {
	using command_path::Quantize;
	using What = Quantize::What;
	Core core;
	PanelPeer panel;
	Shown const inClip(core.rowPlace(touch_strip_command::RowPlace{0, 0}).toPush);
	CHECK_EQUAL(16, inClip.ccs[116]);
	Shown const held(core.fromPush({0xB0, 116, 127}, panel).toPush);
	CHECK_EQUAL(127, held.ccs[116]);
	core.fromPush({0xB0, 14, 1}, panel);
	core.fromPush({0xB0, 14, 126}, panel);
	Shown const let(core.fromPush({0xB0, 116, 0}, panel).toPush);
	CHECK_EQUAL(16, let.ccs[116]);
	CHECK((panel.verbs == Verbs{Verb::command(Quantize{What::turn, 1}), Verb::command(Quantize{What::turn, -2}),
	                            Verb::command(Quantize{What::letGo})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 14, 1}, panel); // the song's tempo again
	CHECK((panel.verbs == Verbs{Verb::turn(front_panel::Encoder::TEMPO, 1)}));
	panel.verbs.clear();
	core.fromPush({0xB0, 116, 127}, panel);
	core.fromPush({0xB0, 116, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(Quantize{What::tapped})}));
}

// With Shift held a press is one of the Deluge's tempo encoder, which then clears the tempo's automation.
TEST(SurfaceQuantize, WithShiftItPressesTheTempoEncoder) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 49, 127}, panel);
	panel.verbs.clear();
	core.fromPush({0xB0, 116, 127}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Button{4, 1}), Verb::release(Button{4, 1})}));
}

// The Push unplugged with it held: what was begun is over.
TEST(SurfaceQuantize, UnpluggedWhileHeldItEnds) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 116, 127}, panel);
	core.releaseAll(panel);
	CHECK((panel.verbs == Verbs{Verb::command(command_path::Quantize{command_path::Quantize::What::letGo})}));
}

// push2-ux-spec section 8: Delete (CC 118) or Duplicate (CC 88) held, a pad's press is theirs, for the clip in its row, and
// so is its release. They are dim in song view (the Deluge's SONG lit, {3, 1}).
TEST(SurfaceQuantize, DeleteAndDuplicateHeldTakeThePadsPresses) {
	using command_path::DeleteClip;
	using command_path::DuplicateClip;
	using command_path::kNoRow;
	Core core;
	PanelPeer panel;
	auto const pad = [](int x, int y) { return uint8_t(36 + 8 * y + x); };
	core.fromPush({0xB0, 118, 127}, panel);
	core.fromPush({0x90, pad(2, 3), 100}, panel);
	core.fromPush({0xB0, 118, 0}, panel);
	core.fromPush({0x80, pad(2, 3), 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(DeleteClip{3})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 88, 127}, panel);
	core.fromPush({0x90, pad(0, 1), 100}, panel);
	core.fromPush({0x90, pad(1, 1), 100}, panel); // its own row again: the engine knows whether its clip is still there
	core.fromPush({0x90, pad(0, 4), 100}, panel);
	core.fromPush({0xB0, 88, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(DuplicateClip{1, 1}), Verb::command(DuplicateClip{1, 1}),
	                            Verb::command(DuplicateClip{4, 1})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 88, 127}, panel); // held again, it starts again
	core.fromPush({0x90, pad(2, 6), 100}, panel);
	core.fromPush({0xB0, 88, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(DuplicateClip{6, 2})}));
	panel.verbs.clear();
	core.fromPush({0x80, pad(0, 1), 0}, panel);
	CHECK(panel.verbs.empty());
	core.fromPush({0x90, pad(0, 1), 100}, panel); // the Deluge's again
	CHECK((panel.verbs == Verbs{Verb::press(Pad{0, 1})}));
	panel.verbs.clear();
	core.fromPush({0xB0, 118, 127}, panel);
	core.fromPush({0xB0, 118, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::command(DeleteClip{kNoRow})}));
}

// Delete held as the Device page (CC 110) comes or goes is neither the page's nor for a clip any more: a pad is the
// Deluge's, and its release is no tap.
TEST(SurfaceQuantize, DeleteHeldAcrossTheDevicePageDeletesNoClip) {
	Core core;
	PanelPeer panel;
	for (int i = 0; i < 2; i++) { // coming, then going
		core.fromPush({0xB0, 118, 127}, panel);
		core.fromPush({0xB0, 110, 127}, panel);
		core.fromPush({0xB0, 110, 0}, panel);
		CHECK_EQUAL(i == 0, core.deviceShown());
		CHECK_FALSE(core.deleteHeld());
		core.fromPush({0x90, 36, 100}, panel);
		core.fromPush({0x80, 36, 0}, panel);
		core.fromPush({0xB0, 118, 0}, panel);
		CHECK((panel.verbs == Verbs{Verb::press(Pad{0, 0}), Verb::release(Pad{0, 0})}));
		panel.verbs.clear();
	}
	core.fromPush({0xB0, 110, 127}, panel); // held on the page, a pad is the Deluge's
	core.fromPush({0xB0, 118, 127}, panel);
	core.fromPush({0x90, 36, 100}, panel);
	core.fromPush({0x80, 36, 0}, panel);
	core.fromPush({0xB0, 118, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Pad{0, 0}), Verb::release(Pad{0, 0})}));
}

// A pad's press and its release go the same way, whatever is pressed, let go or opened in between: each that the Deluge got
// pressed it gets let go, once, and nothing is let go that it never got. Delete and Duplicate, the Device and Mix pages, the
// window and the view buttons, in any order.
TEST(SurfaceQuantize, EveryPadPressedOnTheDelugeIsLetGoThere) {
	std::mt19937 random(1);
	for (int run = 0; run < 200; run++) {
		Core core;
		PanelPeer panel;
		std::array<bool, 64> padDown{};
		std::array<bool, 128> buttonDown{};
		constexpr uint8_t kPressed[] = {118, 88, 118, 88, 110, 112, 45, 44, 51, 113, 50, 60};
		auto const pad = [&](int which) {
			bool const on = padDown[size_t(which)] = !padDown[size_t(which)];
			core.fromPush({uint8_t(on ? 0x90 : 0x80), uint8_t(36 + which), uint8_t(on ? 100 : 0)}, panel);
		};
		auto const button = [&](uint8_t cc) {
			bool const on = buttonDown[cc] = !buttonDown[cc];
			core.fromPush({0xB0, cc, uint8_t(on ? 127 : 0)}, panel);
		};
		for (int i = 0; i < 300; i++) {
			random() % 2 != 0 ? pad(int(random() % 6)) : button(kPressed[random() % std::size(kPressed)]);
		}
		for (int which = 0; which < 6; which++) {
			if (padDown[size_t(which)]) {
				pad(which);
			}
		}
		for (int x = 0; x < 16; x++) {
			int down = 0;
			for (auto const& verb : panel.verbs) {
				if (verb == Verb::press(Pad{x, 0})) {
					down++;
				}
				else if (verb == Verb::release(Pad{x, 0})) {
					down--;
				}
				CHECK(down == 0 || down == 1);
			}
			CHECK_EQUAL(0, down);
		}
	}
}

// Even with a release lost on the way from the Push: the next press starts afresh, so the Deluge is left with no pad held.
TEST(SurfaceQuantize, AfterALostReleaseNoPadStaysHeld) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 118, 127}, panel);
	core.fromPush({0x90, 36, 100}, panel); // Delete's; its release never comes
	core.fromPush({0xB0, 118, 0}, panel);
	panel.verbs.clear();
	core.fromPush({0x90, 36, 100}, panel);
	core.fromPush({0x80, 36, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(Pad{0, 0}), Verb::release(Pad{0, 0})}));
	panel.verbs.clear();
	core.fromPush({0x90, 36, 100}, panel); // the Deluge's; its release never comes
	core.fromPush({0xB0, 118, 127}, panel);
	core.fromPush({0x90, 36, 100}, panel);
	core.fromPush({0x80, 36, 0}, panel);
	CHECK(panel.verbs.back() == Verb::release(Pad{0, 0}));
}

namespace {
/// The Device page over a kit of drums on track 0, red, a DRUM sound on the selected one.
struct KitCore : DeviceCore {
	PanelPeer panel;
	explicit KitCore(int drums, int selected = 0) {
		selectable(true);
		surface::TrackKeys keys{};
		keys[0] = {.there = true, .selected = true, .color = {255, 0, 0}};
		keys[1] = {.there = true, .color = {0, 255, 0}};
		tracks(keys);
		this->selected(keys[0]);
		device(0, 4, 0, false, 2, 7);
		this->drums(drums, selected);
		press(110);
		letGo(110);
	}
	surface::Output press(int cc) { return fromPush({0xB0, uint8_t(cc), 127}, panel); }
	surface::Output letGo(int cc) { return fromPush({0xB0, uint8_t(cc), 0}, panel); }
	Verbs taken() { return std::exchange(panel.verbs, {}); }
};
Verb pressed(int drum, int key) {
	return Verb::command(command_path::SelectDrum{.track = 0, .drum = drum, .key = key});
}
Verb letGo(int key) {
	return Verb::command(command_path::LetGoDrum{key});
}
} // namespace

TEST_GROUP(SurfaceDrumKeys){};

// Section 6: on the Device page the lower keys are the kit's drums, in the kit's color, the selected one bright, the rest a
// third of it and none where there is no drum. A key selects its drum, and its release ends its sound.
TEST(SurfaceDrumKeys, TheLowerKeysAreTheKitsDrums) {
	KitCore core(6, 1);
	uint8_t const bright = surface::mapping::paletteIndex(255, 0, 0), dim = surface::mapping::paletteIndex(85, 0, 0);
	core.taken();
	CHECK(core.drumKeys());
	Shown const all(core.start(core.panel.mirror()).toPush); // every light as it is now
	CHECK_EQUAL(dim, all.ccs[20]);
	CHECK_EQUAL(bright, all.ccs[21]);
	CHECK_EQUAL(dim, all.ccs[25]);
	CHECK_EQUAL(0, all.ccs[26]);
	core.press(24);
	core.letGo(24);
	CHECK((core.taken() == Verbs{pressed(4, 4), letGo(4)}));
	Shown const chosen(core.drums(6, 4).toPush);
	CHECK_EQUAL(dim, chosen.ccs[21]);
	CHECK_EQUAL(bright, chosen.ccs[24]);
	core.press(27); // no drum there
	core.letGo(27);
	core.press(109); // nor any more of them
	core.letGo(109);
	CHECK(core.taken().empty());
	CHECK_EQUAL(0, core.firstDrum());
	// a menu open or a pad held: all dark, and they do nothing
	Shown const cannot(core.selectable(false).toPush);
	CHECK_EQUAL(0, cannot.ccs[24]);
	core.press(20);
	core.letGo(20);
	CHECK(core.taken().empty());
	core.selectable(true);
	// Affect Entire on, or another track: the tracks again
	core.drums(0, -1);
	CHECK_FALSE(core.drumKeys());
	core.press(21);
	CHECK((core.taken() == Verbs{Verb::command(command_path::SelectTrack{.window = 0, .strip = 1})}));
}

// Upper key 8 goes to the next eight and after the last to the first; the drum stays, and a drum struck elsewhere takes the
// keys to its eight.
TEST(SurfaceDrumKeys, UpperEightGoesToTheNextEight) {
	KitCore core(20);
	core.press(110); // closed
	core.letGo(110);
	Shown const opened(core.press(110).toPush);
	core.letGo(110);
	CHECK_EQUAL(123, opened.ccs[109]);
	core.taken();
	Shown const second(core.press(109).toPush);
	core.letGo(109);
	CHECK_EQUAL(8, core.firstDrum());
	CHECK_EQUAL(surface::mapping::paletteIndex(85, 0, 0), second.ccs[20]); // the selected one is on the other eight
	core.press(22);
	core.letGo(22);
	CHECK((core.taken() == Verbs{pressed(10, 2), letGo(2)}));
	core.drums(20, 10);
	CHECK_EQUAL(8, core.firstDrum());
	Shown const third(core.press(109).toPush);
	CHECK_EQUAL(16, core.firstDrum());
	CHECK_EQUAL(0, third.ccs[24]); // four in the last
	core.press(109);
	CHECK_EQUAL(0, core.firstDrum());
	core.drums(20, 17);
	CHECK_EQUAL(16, core.firstDrum());
	CHECK_EQUAL(0, core.devicePage()); // no page of the sound's
	Shown const fewer(core.drums(8, 0).toPush);
	CHECK_EQUAL(0, core.firstDrum());
	CHECK_EQUAL(0, fewer.ccs[109]);
}

// Shift, Mute and Solo held bring the tracks, and let go the drums. A key goes by what it was when pressed: a drum's release
// is the drum's under any of them, and a track's is nobody's. Shift, used, doesn't latch.
TEST(SurfaceDrumKeys, ShiftMuteAndSoloHeldBringTheTracks) {
	KitCore core(16);
	auto const shift = Verb::press(*surface::mapping::delugeButtonFor(49)), shiftUp = Verb::release(*surface::mapping::delugeButtonFor(49));
	core.taken();
	Shown const held(core.press(49).toPush);
	CHECK_FALSE(core.drumKeys());
	CHECK_EQUAL(surface::mapping::paletteIndex(0, 85, 0), held.ccs[21]);
	CHECK_EQUAL(0, held.ccs[109]);
	core.press(21);
	Shown const back(core.letGo(49).toPush);
	CHECK(core.drumKeys());
	CHECK_EQUAL(surface::mapping::paletteIndex(85, 0, 0), back.ccs[21]);
	CHECK_EQUAL(123, back.ccs[109]);
	core.letGo(21); // pressed as a track: no drum is let go
	CHECK((core.taken()
	       == Verbs{shift, Verb::command(command_path::ShiftUsed{}),
	                Verb::command(command_path::SelectTrack{.window = 0, .strip = 1}), shiftUp}));
	core.press(22);
	core.press(49);
	core.letGo(22); // pressed as a drum
	core.letGo(49);
	CHECK((core.taken() == Verbs{pressed(2, 2), shift, letGo(2), shiftUp}));
	for (int const cc : {60, 61}) {
		core.press(cc);
		CHECK_FALSE(core.drumKeys());
		core.press(21);
		core.letGo(cc);
		CHECK(core.drumKeys());
		core.letGo(21);
		using What = command_path::SwitchTrack::What;
		CHECK((core.taken()
		       == Verbs{Verb::command(command_path::SwitchTrack{
		           .window = 0, .strip = 1, .what = cc == 60 ? What::mute : What::solo})}));
	}
}

// Delete and the lit key put the whole drum back, if anything on any page is set, whichever page shows, and Delete's light
// says so; the other keys do nothing then.
TEST(SurfaceDrumKeys, DeleteAndTheLitKeyPutTheWholeDrumBack) {
	KitCore core(8, 3);
	core.taken();
	core.press(118);
	core.press(23); // nothing is set
	core.letGo(23);
	core.letGo(118);
	CHECK(core.taken().empty());
	Shown const set(core.device(0, 4, 0b010, false, 2, 7).toPush); // on SHAPE, while MAIN shows
	CHECK_EQUAL(16, set.ccs[118]);
	core.press(118);
	core.press(20);
	core.letGo(20);
	CHECK(core.taken().empty());
	core.press(23);
	core.letGo(23);
	core.letGo(118);
	CHECK((core.taken() == Verbs{Verb::command(command_path::ResetDrum{.track = 0, .engine = 4})}));
	// an engine of three pages of settings, something set on the last alone: its keys, the drums' and Delete's light
	Shown const three(core.device(0, 5, 0b1000, false, 3, 9).toPush);
	CHECK_EQUAL(123, three.ccs[105]);
	core.drums(16, 3);
	CHECK(core.drumKeys());
	core.press(118);
	core.press(23);
	core.letGo(23);
	Shown const gone(core.letGo(118).toPush);
	CHECK_EQUAL(16, gone.ccs[118]); // still something to put back, as the engine last said
	CHECK((core.taken() == Verbs{Verb::command(command_path::ResetDrum{.track = 0, .engine = 5})}));
	Shown const back(core.device(0, 5, 0, false, 3, 9).toPush);
	CHECK_EQUAL(0, back.ccs[118]);
}

// The Push unplugged, or the page closed, with a drum's key held: the drum is let go.
TEST(SurfaceDrumKeys, AHeldKeysDrumIsLetGoWhateverHappens) {
	KitCore core(8);
	core.taken();
	core.press(20);
	core.press(110);
	CHECK_FALSE(core.drumKeys());
	core.letGo(20);
	Verbs const closed = core.taken();
	CHECK(std::ranges::find(closed, letGo(0)) != closed.end());
	core.letGo(110);
	core.press(110);
	core.letGo(110);
	core.press(25);
	core.taken();
	core.releaseAll(core.panel);
	Verbs const gone = core.taken();
	CHECK(std::ranges::find(gone, letGo(5)) != gone.end());
	core.letGo(25);
	Verbs const after = core.taken();
	CHECK(std::ranges::find(after, letGo(5)) == after.end()); // once
}

// --- The song on the Device page (docs/ux/push-song-compressor.md section 2) ---
namespace {
/// Tracks 0 and 1 under the first keys, the first selected; the Device page open over what device() and song() say.
struct SongCore : DeviceCore {
	PanelPeer panel;
	SongCore(uint8_t engine, bool clipView) {
		selectable(true);
		surface::TrackKeys keys{};
		keys[0] = {.there = true, .selected = true, .color = {255, 0, 0}};
		keys[1] = {.there = true, .color = {0, 255, 0}};
		tracks(keys);
		selected(keys[0]);
		device(0, engine, 0, false, engine != 0 ? 2 : 0, 7);
		song(true, clipView, false);
		tap(110);
		panel.verbs.clear();
	}
	surface::Output press(int cc) { return fromPush({0xB0, uint8_t(cc), 127}, panel); }
	surface::Output letGo(int cc) { return fromPush({0xB0, uint8_t(cc), 0}, panel); }
	/// Its lights as the press leaves them.
	Shown tap(int cc) {
		Shown const shown(press(cc).toPush);
		letGo(cc);
		return shown;
	}
	void turn(int encoder, int steps) { fromPush({0xB0, uint8_t(71 + encoder), uint8_t(steps & 0x7F)}, panel); }
	void touch(int encoder) { fromPush({0x90, uint8_t(encoder), 127}, panel); }
	void lift(int encoder) { fromPush({0x80, uint8_t(encoder), 0}, panel); }
	Verbs taken() { return std::exchange(panel.verbs, {}); }
};
using command_path::SongControl;
Verb turned(SongControl control, int steps) {
	return Verb::command(command_path::TurnSong{.control = control, .steps = steps});
}
constexpr int kSongKey = 108;
} // namespace

TEST_GROUP(SurfaceSong){};

// From a sound, SONG goes to the song and back, in a clip's view and in song view: its key bright and dim, its pages on the
// first keys, and the page of the sound one came from again after it.
TEST(SurfaceSong, TheKeyGoesToTheSongAndBack) {
	for (bool const clipView : {false, true}) {
		SongCore core(4, clipView);
		CHECK_FALSE(core.songShown());
		core.tap(103); // SHAPE
		Shown const song = core.tap(kSongKey);
		CHECK(core.songShown());
		CHECK_EQUAL(122, song.ccs[kSongKey]);
		CHECK_EQUAL(122, song.ccs[102]);
		CHECK_EQUAL(clipView ? 0 : 123, song.ccs[103]); // KNOBS isn't there in a clip's view
		CHECK_EQUAL(123, song.ccs[104]);                // HAZE is
		CHECK_EQUAL(0, song.ccs[105]);
		Shown const sound = core.tap(kSongKey);
		CHECK_FALSE(core.songShown());
		CHECK_EQUAL(1, core.devicePage());
		CHECK_EQUAL(123, sound.ccs[kSongKey]);
		CHECK_EQUAL(122, sound.ccs[103]);
		CHECK_EQUAL(123, sound.ccs[104]);
		CHECK(core.taken().empty()); // the keys are the host's
	}
}

// In song view with no hosted engine on the selected track the song comes up by itself, and SONG does nothing there. A
// clip opened shows its sound; a song that was asked for stays, whatever the view, the track or the drum.
TEST(SurfaceSong, TheSongComesByItselfWhereThereIsNoSoundAndStaysWhereAskedFor) {
	SongCore core(0, false);
	CHECK(core.songShown());
	core.tap(kSongKey);
	CHECK(core.songShown());
	Shown const clip(core.song(true, true, false).toPush);
	CHECK_FALSE(core.songShown());
	CHECK_EQUAL(123, clip.ccs[kSongKey]);
	CHECK_EQUAL(0, clip.ccs[102]);
	core.tap(kSongKey);
	CHECK(core.songShown());
	core.song(true, false, false); // out to song view
	core.device(1, 4, 0, false, 2, 9);
	core.song(true, true, false); // and into another clip
	CHECK(core.songShown());
	core.tap(110); // closed: opened again it is as at first
	core.tap(110);
	CHECK_FALSE(core.songShown());
	// no song: the key is dark and does nothing
	Shown const none(core.song(false, true, false).toPush);
	CHECK_EQUAL(0, none.ccs[kSongKey]);
	core.tap(kSongKey);
	CHECK_FALSE(core.songShown());
}

// A key below the display selects its track and goes back to its sound, the selected one's too. In a kit the keys are the
// tracks while the song shows, and its drums again after. With Mute held a key only mutes.
TEST(SurfaceSong, ATracksKeyGoesBackToItsSound) {
	SongCore core(4, true);
	core.drums(16, 0);
	CHECK(core.drumKeys());
	core.tap(kSongKey);
	CHECK_FALSE(core.drumKeys());
	core.press(60);
	core.tap(21);
	core.letGo(60);
	CHECK(core.songShown());
	core.taken();
	core.tap(20);
	CHECK_FALSE(core.songShown());
	CHECK(core.drumKeys());
	CHECK((core.taken() == Verbs{Verb::command(command_path::SelectTrack{.window = 0, .strip = 0})}));
	core.tap(20); // a drum's now
	CHECK((core.taken()
	       == Verbs{Verb::command(command_path::SelectDrum{.track = 0, .drum = 0, .key = 0}),
	                Verb::command(command_path::LetGoDrum{0})}));
}

// On COMP the first six encoders turn the compressor and the last two nothing; on KNOBS they are the Deluge's gold knobs and
// its X and Y, also over a hosted synth. The page chosen stays until Device closes it.
TEST(SurfaceSong, TheEncodersTurnTheCompressorOrTheDelugesKnobs) {
	SongCore core(4, false);
	core.tap(kSongKey);
	core.turn(0, 3);
	core.turn(5, -2);
	core.turn(6, 5);
	core.turn(7, 5);
	CHECK((core.taken() == Verbs{turned(SongControl::threshold, 3), turned(SongControl::blend, -2)}));
	Shown const knobs = core.tap(103);
	CHECK_EQUAL(1, core.songPage());
	CHECK_EQUAL(123, knobs.ccs[102]);
	CHECK_EQUAL(122, knobs.ccs[103]);
	core.turn(0, 40);
	Verbs const gold = core.taken();
	CHECK_EQUAL(1u, gold.size());
	CHECK(gold.at(0).kind == Verb::Kind::turn);
	core.tap(kSongKey);
	core.tap(kSongKey);
	CHECK_EQUAL(1, core.songPage());
	core.song(true, true, false); // a clip's view has no KNOBS
	CHECK_EQUAL(0, core.songPage());
	core.song(true, false, false);
	core.tap(110);
	core.tap(110);
	core.tap(kSongKey);
	CHECK_EQUAL(0, core.songPage());
}

// Delete held and a touch puts a knob of the song back, and its turns then do nothing until it is let go; Delete is lit for
// the song only on COMP. A finger that rests as the page goes from the sound to the song turns nothing there either.
TEST(SurfaceSong, DeleteAndATouchPutsAKnobBack) {
	SongCore core(4, false);
	core.touch(1);
	core.tap(kSongKey);
	core.taken();
	core.turn(1, 5); // it was on the sound's control
	CHECK(core.taken().empty());
	core.lift(1);
	Shown const lit(core.song(true, false, true).toPush);
	CHECK_EQUAL(16, lit.ccs[118]);
	core.press(118);
	core.touch(3);
	core.touch(7);
	core.turn(3, 5);
	core.letGo(118);
	core.turn(3, 5);
	CHECK((core.taken()
	       == Verbs{Verb::command(command_path::NewEdit{}),
	                Verb::command(command_path::ResetSong{SongControl::release}),
	                Verb::command(command_path::NewEdit{})}));
	core.lift(3);
	Shown const knobs = core.tap(103);
	CHECK_EQUAL(0, knobs.ccs[118]);
	core.press(118);
	core.touch(0);
	CHECK((core.taken() == Verbs{Verb::command(command_path::NewEdit{})}));
}

// The page's input and hand from the engine's status and the core.
TEST(SurfaceSong, ThePagesInputHasTheSong) {
	engine_status::Status status{};
	status.song = true;
	status.currentTrack = -1; // no track selected
	status.device.recordOn = true;
	engine_status::SongPage& page = status.songPage;
	snprintf(page.controls[1].name, sizeof page.controls[1].name, "RATIO");
	snprintf(page.controls[1].text, sizeof page.controls[1].text, "4.0:1");
	snprintf(page.controls[1].why, sizeof page.controls[1].why, "NO BLEND");
	page.controls[1].idle = true;
	page.controls[1].state = engine_status::DeviceControl::State::set;
	page.whose = engine_status::Device::Whose::songOff;
	page.clipView = page.stepHeld = page.masterGlue = true;
	page.reduction = 34;
	snprintf(page.off, sizeof page.off, "NO BLEND");
	snprintf(page.gold[1].name, sizeof page.gold[1].name, "Pan");
	surface::device::Input const input = surface::device::inputOf(status);
	CHECK(input.recordOn);
	STRCMP_EQUAL("RATIO", input.song.controls[1].name);
	STRCMP_EQUAL("4.0:1", input.song.controls[1].text);
	STRCMP_EQUAL("NO BLEND", input.song.controls[1].why);
	CHECK(input.song.controls[1].idle);
	CHECK(input.song.controls[1].state == surface::device::State::set);
	DOUBLES_EQUAL(0.5, input.song.controls[1].position, 1e-9);
	CHECK(input.song.whose == surface::device::Whose::songOff);
	CHECK(input.song.clipView && input.song.step && input.song.masterGlue);
	CHECK_EQUAL(34, input.song.reduction);
	STRCMP_EQUAL("NO BLEND", input.song.off);
	STRCMP_EQUAL("Pan", input.song.gold[1].name);
	SongCore core(4, false);
	CHECK_FALSE(surface::device::handOf(core).song);
	core.tap(kSongKey);
	core.tap(103);
	CHECK(surface::device::handOf(core).song);
	CHECK_EQUAL(1, surface::device::handOf(core).songPage);
}
