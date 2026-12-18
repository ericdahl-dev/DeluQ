// Note repeat on the Push 2 (note_repeat_page.h), through the surface core: Push 2 MIDI in (Push 2 doc, MIDI Mapping:
// pads notes 36-99, Repeat CC 56, the scene buttons CC 43, the top one, down to 36), and out of it either the front
// panel's verbs or the repeater's presses, which a firmware the test plays takes. 96 ticks a quarter note, so the 1/16
// it starts at is 24 ticks.
#include "CppUTest/TestHarness.h"
#include "note_repeat.h"
#include "panel_peer.h"
#include "surface_core.h"
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace {
using front_panel::Pad;
using front_panel::Verb;
using surface::MidiMessage;

struct Firmware : note_repeat::Port {
	note_repeat::Moment moment{.noteView = true, .mayRepeat = true, .playing = true, .tick = 1, .ticksPerQuarter = 96};
	std::vector<std::pair<Pad, int>> played;
	std::set<std::pair<int, int>> down;
	note_repeat::Moment now() override { return moment; }
	bool isPressed(Pad pad) override { return down.contains({pad.x, pad.y}); }
	bool play(Pad pad, int velocity) override {
		velocity != 0 ? (void)down.insert({pad.x, pad.y}) : (void)down.erase({pad.x, pad.y});
		played.push_back({pad, velocity});
		return true;
	}
	void endNotes() override {}
};
using Played = std::vector<std::pair<Pad, int>>;
} // namespace

TEST_GROUP(NoteRepeatOnThePush2) {
	note_repeat::Repeater repeater;
	Firmware firmware;
	front_panel::PanelPeer panel;
	surface::Core core{&repeater};
	std::map<int, int> leds; ///< Each button's last LED value, by CC

	void setup() override { pump(); }
	void take(surface::Output const& out) {
		for (auto const& m : out.toPush) {
			if (m.status == 0xB0) {
				leds[m.data1] = m.data2;
			}
		}
	}
	/// The firmware polls, then the surface pumps.
	void pump(front_panel::Changes const& changes = {}) {
		repeater.run(firmware);
		take(core.fromPanel(changes, panel.shown));
	}
	void push(MidiMessage message) {
		take(core.fromPush(message, panel));
		repeater.run(firmware);
	}
	void tap(uint8_t cc) {
		push({0xB0, cc, 127});
		push({0xB0, cc, 0});
	}
	void at(int64_t tick) {
		firmware.moment.tick = tick;
		repeater.run(firmware);
	}
};

TEST(NoteRepeatOnThePush2, RepeatTurnsItOnAndAPadIsPlayedAtItsVelocityAndRepeated) {
	tap(56);
	push({0x90, 36 + 8 + 2, 93}); // Pad (2, 1)
	at(24);
	push({0x80, 36 + 8 + 2, 0});
	CHECK((firmware.played == Played{{{2, 1}, 93}, {{2, 1}, 0}, {{2, 1}, 93}, {{2, 1}, 0}}));
	CHECK(panel.verbs.empty());
}

TEST(NoteRepeatOnThePush2, WithRepeatOffPadsGoToTheFrontPanelAsEver) {
	push({0x90, 36, 93});
	push({0x80, 36, 0});
	CHECK((panel.verbs == std::vector<Verb>{Verb::press(Pad{0, 0}), Verb::release(Pad{0, 0})}));
	CHECK(firmware.played.empty());
}

TEST(NoteRepeatOnThePush2, OutsideNoteViewRepeatAndTheSceneButtonsStayTheDeluges) {
	firmware.moment.noteView = false;
	pump();
	tap(56);
	tap(43);
	push({0x90, 36, 93});
	CHECK((panel.verbs
	       == std::vector<Verb>{Verb::press(front_panel::Button{8, 1}), Verb::release(front_panel::Button{8, 1}),
	                            Verb::press(Pad{17, 7}), Verb::release(Pad{17, 7}), Verb::press(Pad{0, 0})}));
	CHECK(firmware.played.empty());
}

TEST(NoteRepeatOnThePush2, ShiftIsStillTheDelugesWithRepeatOn) {
	tap(56);
	push({0xB0, 49, 127});
	push({0xB0, 49, 0});
	CHECK((panel.verbs
	       == std::vector<Verb>{Verb::press(front_panel::Button{8, 0}), Verb::release(front_panel::Button{8, 0})}));
}

// Page Right (CC 63) with Shift held goes to the firmware as it is, Shift first, with Repeat on too: the firmware's
// shift makes it nothing (scroll_command_engine.h).
TEST(NoteRepeatOnThePush2, PageRightWithShiftHeldStillGoesToTheFirmwareWithRepeatOn) {
	tap(56);
	push({0xB0, 49, 127});
	push({0xB0, 63, 127});
	push({0xB0, 63, 0});
	CHECK((panel.verbs == std::vector<Verb>{Verb::press(front_panel::Button{8, 0}),
	                                        Verb::scroll(front_panel::Scroll::bar, 1)}));
}

// Without a repeater (as every test of the core by itself has it) nothing changes.
TEST(NoteRepeatOnThePush2, ACoreWithNoRepeaterHasNoNoteRepeat) {
	surface::Core alone;
	alone.fromPanel({}, panel.shown);
	alone.fromPush({0xB0, 56, 127}, panel);
	alone.fromPush({0x90, 36, 93}, panel);
	CHECK((panel.verbs == std::vector<Verb>{Verb::press(front_panel::Button{8, 1}), Verb::press(Pad{0, 0})}));
}

// The scene buttons from the top: 1/4, 1/4t, 1/8, 1/8t, 1/16, 1/16t, 1/32, 1/32t (docs/push2-ux-spec.md 7).
TEST(NoteRepeatOnThePush2, TheSceneButtonsChooseTheRateWhileRepeatIsOn) {
	tap(56);
	tap(37); // 1/32: 12 ticks
	push({0x90, 36, 100});
	at(10);
	CHECK_EQUAL(1u, firmware.played.size());
	at(12);
	CHECK_EQUAL(3u, firmware.played.size());
	tap(43); // 1/4: 96 ticks
	at(94);
	CHECK_EQUAL(3u, firmware.played.size());
	at(96);
	CHECK_EQUAL(5u, firmware.played.size());
	CHECK(panel.verbs.empty());
}

TEST(NoteRepeatOnThePush2, WithRepeatOffTheSceneButtonsAreTheDeluges) {
	tap(43);
	CHECK((panel.verbs == std::vector<Verb>{Verb::press(Pad{17, 7}), Verb::release(Pad{17, 7})}));
}

// A button's release goes where its press went, whatever changed between.
TEST(NoteRepeatOnThePush2, ASceneButtonPressedBeforeRepeatIsReleasedOnTheFrontPanel) {
	push({0xB0, 43, 127});
	tap(56);
	push({0xB0, 43, 0});
	CHECK((panel.verbs == std::vector<Verb>{Verb::press(Pad{17, 7}), Verb::release(Pad{17, 7})}));
}

TEST(NoteRepeatOnThePush2, ASceneButtonPressedForARateIsNotReleasedOnTheFrontPanel) {
	tap(56);
	push({0xB0, 43, 127});
	tap(56);
	push({0xB0, 43, 0});
	CHECK(panel.verbs.empty());
}

TEST(NoteRepeatOnThePush2, APadPressedWithRepeatOnIsReleasedByTheRepeaterAfterRepeatGoesOff) {
	tap(56);
	push({0x90, 36, 100});
	tap(56);
	at(24);
	push({0x80, 36, 0});
	CHECK((firmware.played == Played{{{0, 0}, 100}, {{0, 0}, 0}}));
	CHECK(panel.verbs.empty());
}

TEST(NoteRepeatOnThePush2, APadHeldWhenRepeatGoesOnRepeatsAndIsReleasedOnTheFrontPanel) {
	push({0x90, 36, 80});
	firmware.down.insert({0, 0}); // The front panel's press has reached the firmware
	tap(56);
	at(24);
	CHECK((firmware.played == Played{{{0, 0}, 0}, {{0, 0}, 80}}));
	push({0x80, 36, 0});
	at(48);
	CHECK_EQUAL(2u, firmware.played.size());
	CHECK((panel.verbs == std::vector<Verb>{Verb::press(Pad{0, 0}), Verb::release(Pad{0, 0})}));
}

// The window moved to columns 8-15 while a pad was held: the pad pressed is the one released.
TEST(NoteRepeatOnThePush2, APadHeldWhileTheWindowMovesIsTheOneReleased) {
	tap(56);
	push({0x90, 36, 100});
	push({0xB0, 45, 127});
	push({0x80, 36, 0});
	CHECK((firmware.played == Played{{{0, 0}, 100}, {{0, 0}, 0}}));
}

// Push 2 doc, Pads: polyphonic pressure is A0, the pad's note, the pressure.
TEST(NoteRepeatOnThePush2, APadsPressureIsTheVelocityOfItsRepeats) {
	tap(56);
	push({0x90, 36, 100});
	push({0x90, 37, 50});
	push({0xA0, 36, 20});
	push({0xA0, 36, 0}); // The finger lifting: no velocity
	firmware.played.clear();
	at(24);
	CHECK((firmware.played == Played{{{0, 0}, 0}, {{0, 0}, 20}, {{1, 0}, 0}, {{1, 0}, 50}}));
}

// Channel pressure (D0, the pressure; midi_in.h gives its one data byte first) is the greatest of all the pads'.
TEST(NoteRepeatOnThePush2, ChannelPressureCountsOnlyWhileOnePadIsHeld) {
	tap(56);
	push({0x90, 36, 100});
	push({0xD0, 70, 0});
	at(24);
	CHECK_EQUAL(70, firmware.played.back().second);
	push({0x90, 37, 50});
	push({0xD0, 120, 0});
	firmware.played.clear();
	at(48);
	CHECK((firmware.played == Played{{{0, 0}, 0}, {{0, 0}, 70}, {{1, 0}, 0}, {{1, 0}, 50}}));
}

// White is the palette's 63 (r, g and b at their highest level of four), the dim ones 21 (each at level 1).
TEST(NoteRepeatOnThePush2, TheLedsShowRepeatAndTheRates) {
	tap(56);
	CHECK_EQUAL(127, leds[56]);
	for (int cc = 36; cc <= 43; cc++) {
		CHECK_EQUAL(cc == 39 ? 63 : 21, leds[cc]); // 1/16, the fifth from the top
	}
	tap(41); // 1/8
	CHECK_EQUAL(63, leds[41]);
	CHECK_EQUAL(21, leds[39]);
	panel.shown.pads[17][7] = {255, 0, 0}; // What the Deluge has on the scene buttons: red on the top one
	tap(56);
	CHECK_EQUAL(0, leds[56]);
	CHECK_EQUAL(48, leds[43]); // 16 * 3: red
	CHECK_EQUAL(0, leds[41]);
}

TEST(NoteRepeatOnThePush2, WhatTheDelugeShowsThereMeanwhileWaitsUntilNoteViewIsLeft) {
	tap(56);
	panel.shown.pads[17][7] = {255, 0, 0};
	panel.shown.leds[8][1] = true;
	front_panel::Changes changes;
	changes.pads = {{17, 7}};
	changes.leds = {{8, 1}};
	tap(56);
	pump(changes);
	CHECK_EQUAL(0, leds[56]); // Off, whatever TRIPLETS does
	tap(56);
	pump(changes);
	CHECK_EQUAL(21, leds[43]);
	firmware.moment.noteView = false;
	pump();
	CHECK_EQUAL(127, leds[56]);
	CHECK_EQUAL(48, leds[43]);
	firmware.moment.noteView = true; // Back: repeat is still on
	pump();
	CHECK_EQUAL(127, leds[56]);
	CHECK_EQUAL(21, leds[43]);
}

// The Push 2 plugged back in: the core's start shows everything again.
TEST(NoteRepeatOnThePush2, AStartShowsTheRatesAgain) {
	tap(56);
	leds.clear();
	take(core.start(panel.shown));
	CHECK_EQUAL(127, leds[56]);
	CHECK_EQUAL(63, leds[39]);
	CHECK_EQUAL(21, leds[43]);
}

TEST(NoteRepeatOnThePush2, TheSurfaceStoppingReleasesThePadsAndBlanksTheLeds) {
	tap(56);
	push({0x90, 36, 100});
	push({0x90, 37, 100});
	take(core.stop());
	repeater.run(firmware);
	at(24);
	CHECK(firmware.down.empty());
	CHECK_EQUAL(4u, firmware.played.size());
	CHECK_EQUAL(0, leds[56]);
	CHECK_EQUAL(0, leds[39]);
}
