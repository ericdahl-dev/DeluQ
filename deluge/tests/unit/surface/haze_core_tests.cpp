// HAZE on the Push 2's controls (docs/ux/push-haze.md): Convert, which is FREEZE and with Shift its page, and what the
// page's keys and encoders do, played on the surface's core against the front panel's test peer.
#include "CppUTest/TestHarness.h"
#include "panel_peer.h"
#include "surface_core.h"
#include <utility>
#include <vector>

using namespace command_path;
using front_panel::PanelPeer;
using front_panel::Verb;
using surface::Core;
using Verbs = std::vector<Verb>;

namespace {
constexpr int kConvert = 35, kShift = 49, kMix = 112, kDevice = 110, kDelete = 118, kMute = 60, kSession = 51, kBrowse = 111;
constexpr int kSeven = 108, kEight = 109;

/// The lights as last sent, over all that is sent.
struct Push : Core {
	PanelPeer panel;
	int lights[128]{};
	double now = 10;
	engine_status::Haze said{};
	explicit Push(uint8_t engine = 4, bool clipView = true) {
		selectable(true);
		surface::TrackKeys keys{};
		keys[0] = {.there = true, .selected = true, .color = {255, 0, 0}};
		keys[1] = {.there = true, .color = {0, 255, 0}};
		tracks(keys);
		selected(keys[0]);
		device(0, engine, 0, false, engine != 0 ? 2 : 0, 7);
		song(true, clipView, false);
		said.sends = true;
		said.values[0][7] = said.values[1][7] = 49;
		said.loaded[0][7] = said.loaded[1][7] = 49;
		seen(start(panel.mirror()));
		says();
		after(0);
		panel.verbs.clear();
	}
	void seen(surface::Output const& out) {
		for (auto const& m : out.toPush) {
			if (m.status == 0xB0) {
				lights[m.data1] = m.data2;
			}
		}
	}
	void says() { seen(haze(said)); }
	void saysFrozen(bool on) {
		said.frozen = on;
		says();
	}
	void after(double seconds) {
		now += seconds;
		at(now);
		seen(tick(now, panel));
	}
	void press(int cc) { seen(fromPush({0xB0, uint8_t(cc), 127}, panel)); }
	void letGo(int cc) { seen(fromPush({0xB0, uint8_t(cc), 0}, panel)); }
	void tap(int cc) {
		press(cc);
		letGo(cc);
	}
	void shiftConvert() {
		press(kShift);
		tap(kConvert);
		letGo(kShift);
	}
	void turn(int encoder, int steps) { seen(fromPush({0xB0, uint8_t(71 + encoder), uint8_t(steps & 0x7F)}, panel)); }
	void touch(int encoder) { seen(fromPush({0x90, uint8_t(encoder), 127}, panel)); }
	void lift(int encoder) { seen(fromPush({0x80, uint8_t(encoder), 0}, panel)); }
	/// What was asked of the engine since the last time; presses of the Deluge's own buttons aside.
	std::vector<Command> asked() {
		std::vector<Command> commands;
		for (Verb const& verb : std::exchange(panel.verbs, {})) {
			if (verb.kind == Verb::Kind::command) {
				commands.push_back(std::get<Command>(verb.what));
			}
		}
		return commands;
	}
	/// A kit of so many drums on the current track, each with a share but the third, which is a MIDI one.
	void kit(int count, bool affectEntire = false) {
		for (int i = 0; i < count; i++) {
			said.shares[i] = said.loadedShares[i] = i == 2 ? 255 : 100;
			said.drums[i] = uint8_t(count - 1 - i); // The kit has them the other way round
		}
		seen(drums(affectEntire ? 0 : count, 0, count));
		says();
	}
};
using Asked = std::vector<Command>;
} // namespace

TEST_GROUP(HazeFreeze){};

// Section 5: at once, on the press; let go soon it stays, and the next press ends it, whose release does nothing.
TEST(HazeFreeze, ATapFreezesOnThePressAndTheNextPressEndsIt) {
	Push push;
	push.press(kConvert);
	CHECK((push.asked() == Asked{FreezeHaze{true}}));
	CHECK(push.frozen());
	push.after(0.3);
	push.letGo(kConvert);
	CHECK(push.asked().empty());
	push.saysFrozen(true);
	push.after(5);
	CHECK(push.frozen());
	push.press(kConvert);
	CHECK((push.asked() == Asked{FreezeHaze{false}}));
	CHECK_FALSE(push.frozen());
	push.after(1);
	push.letGo(kConvert);
	CHECK(push.asked().empty());
}

// Held for longer than Mute's tap it ends as it is let go, and says so from then on; a tapped one never does.
TEST(HazeFreeze, AHoldEndsWithTheFinger) {
	Push push;
	push.press(kConvert);
	push.saysFrozen(true);
	push.after(0.39);
	CHECK_FALSE(push.freezeEnds());
	push.after(0.02);
	CHECK(push.freezeEnds());
	push.after(0.09);
	push.asked();
	push.letGo(kConvert);
	CHECK((push.asked() == Asked{FreezeHaze{false}}));
	CHECK_FALSE(push.frozen());
	CHECK_FALSE(push.freezeEnds());
	push.saysFrozen(false);
	push.tap(kConvert);
	push.saysFrozen(true);
	push.after(3);
	CHECK_FALSE(push.freezeEnds());
}

// A hold is let go whatever has changed under it: the page, the view, a menu, another song.
TEST(HazeFreeze, AHoldEndsWhateverHasChangedMeanwhile) {
	for (int what = 0; what < 5; what++) {
		Push push;
		push.press(kConvert);
		push.saysFrozen(true);
		push.after(0.2);
		switch (what) {
		case 0: push.tap(kMix); break;
		case 1: push.tap(kDevice); break;
		case 2: push.tap(kSession); break;
		case 3: push.seen(push.device(0, 4, 0, true, 2, 7)); break; // a menu
		case 4:
			push.said.songNumber++;
			push.saysFrozen(false);
			CHECK_FALSE(push.frozen());
			CHECK_FALSE(push.freezeEnds());
			break;
		}
		push.after(1);
		push.asked();
		push.letGo(kConvert);
		CHECK((push.asked() == Asked{FreezeHaze{false}}));
	}
}

// It works with a menu open and a pad held, and the Deluge is told of no button.
TEST(HazeFreeze, ItWorksWithAMenuOpenAndAPadHeld) {
	Push push;
	push.seen(push.device(0, 4, 0, true, 2, 7));
	push.seen(push.selectable(false));
	push.seen(push.fromPush({0x90, 40, 100}, push.panel));
	push.panel.verbs.clear();
	push.press(kConvert);
	CHECK((push.panel.verbs == Verbs{Verb::command(FreezeHaze{true})}));
}

// The Push unplugged ends a held freeze and leaves a tapped one.
TEST(HazeFreeze, ThePushGoneEndsAHeldOneAndLeavesATappedOne) {
	Push push;
	push.press(kConvert);
	push.saysFrozen(true);
	push.asked();
	push.releaseAll(push.panel);
	CHECK((push.asked() == Asked{FreezeHaze{false}}));
	push.saysFrozen(false);
	push.letGo(kConvert);
	CHECK(push.asked().empty());
	push.tap(kConvert);
	push.saysFrozen(true);
	push.asked();
	push.releaseAll(push.panel);
	CHECK(push.asked().empty());
	CHECK(push.frozen());
}

// The load question takes a press and its release; a hold from before it ends when it is let go, however soon.
TEST(HazeFreeze, TheLoadQuestionTakesAPressAndNotAReleaseFromBefore) {
	Push push;
	push.seen(push.loadQuestion(true, 0, false));
	push.asked();
	push.press(kConvert);
	push.after(1);
	push.letGo(kConvert);
	CHECK(push.asked().empty());
	CHECK_FALSE(push.frozen());
	push.press(kShift);
	push.tap(kConvert);
	push.letGo(kShift);
	CHECK_FALSE(push.hazeShown());
	push.seen(push.loadQuestion(false, 0, false));
	push.press(kConvert);
	push.after(0.1);
	push.seen(push.loadQuestion(true, 0, false));
	push.asked();
	push.letGo(kConvert);
	CHECK((push.asked() == Asked{FreezeHaze{false}}));
}

// With nothing to hold the engine is asked all the same, as it says why; nothing is taken for frozen.
TEST(HazeFreeze, WithNothingToHoldTheEngineSaysWhy) {
	for (bool const sends : {false, true}) {
		Push push;
		push.said.sends = sends;
		push.said.values[0][7] = sends ? 0 : 49;
		push.says();
		push.press(kConvert);
		CHECK((push.asked() == Asked{FreezeHaze{true}}));
		CHECK_FALSE(push.frozen());
		CHECK_EQUAL(0, push.lights[kConvert]);
		push.letGo(kConvert);
		CHECK(push.asked().empty());
	}
	Push none;
	none.seen(none.song(false, false, false));
	none.press(kConvert);
	CHECK(none.asked().empty());
	CHECK_EQUAL(0, none.lights[kConvert]);
}

// What the engine said before it had done the press doesn't count; once it has had the time, it does.
TEST(HazeFreeze, TheEnginesWordCountsOnceItHasHadTheTime) {
	Push push;
	push.tap(kConvert);
	push.after(0.1);
	push.says(); // from before the press
	CHECK(push.frozen());
	push.tap(kConvert);
	CHECK((push.asked() == Asked{FreezeHaze{true}, FreezeHaze{false}}));
	push.tap(kConvert);
	push.after(0.6);
	push.says();
	CHECK_FALSE(push.frozen()); // it wasn't done
}

// The light, by the table of section 5: the first that holds.
TEST(HazeFreeze, TheLightIsTheFirstThatHolds) {
	Push push;
	CHECK_EQUAL(16, push.lights[kConvert]); // ready
	push.press(kShift);
	CHECK_EQUAL(16, push.lights[kConvert]);
	push.letGo(kShift);
	push.said.sends = false;
	push.says();
	CHECK_EQUAL(0, push.lights[kConvert]);
	push.press(kShift);
	CHECK_EQUAL(16, push.lights[kConvert]); // the page opens with nothing sent too
	push.tap(kConvert);
	CHECK_EQUAL(127, push.lights[kConvert]); // it is up
	push.letGo(kShift);
	CHECK_EQUAL(0, push.lights[kConvert]);
	push.said.sends = true;
	push.says();
	push.press(kConvert);
	push.saysFrozen(true);
	for (int i = 0; i < 8; i++) {
		CHECK_EQUAL(127, push.lights[kConvert]); // held: steady
		push.after(0.3);
	}
	push.letGo(kConvert);
	push.saysFrozen(false);
	CHECK_EQUAL(16, push.lights[kConvert]);
	// Frozen and staying so: half a second each, beginning bright, Shift or no
	push.tap(kConvert);
	push.saysFrozen(true);
	push.after(0);
	push.press(kShift);
	push.after(0.1);
	for (int i = 0; i < 6; i++) {
		CHECK_EQUAL(i % 2 == 0 ? 127 : 16, push.lights[kConvert]);
		push.after(0.5);
	}
	push.letGo(kShift);
	// Another song: unfrozen, and the light says so
	push.said.songNumber++;
	push.saysFrozen(false);
	CHECK_EQUAL(16, push.lights[kConvert]);
	push.seen(push.song(false, false, false));
	CHECK_EQUAL(0, push.lights[kConvert]);
}

TEST_GROUP(HazePage){};

// Shift and Convert opens the page from anywhere and closes it, freezes nothing, and Shift, used, doesn't latch.
TEST(HazePage, ShiftAndConvertOpensAndClosesIt) {
	Push push;
	push.shiftConvert();
	CHECK((push.asked() == Asked{ShiftUsed{}}));
	CHECK(push.hazeShown());
	CHECK_FALSE(push.songShown());
	CHECK_EQUAL(122, push.lights[102]); // GRANULAR plays
	CHECK_EQUAL(123, push.lights[103]);
	for (int cc = 104; cc < 108; cc++) {
		CHECK_EQUAL(0, push.lights[cc]);
	}
	CHECK_EQUAL(123, push.lights[kSeven]);
	CHECK_EQUAL(0, push.lights[kEight]);
	push.shiftConvert();
	CHECK_FALSE(push.deviceShown());
	CHECK_FALSE(push.frozen());
	push.shiftConvert();
	push.tap(kDevice); // closes it too
	CHECK_FALSE(push.deviceShown());
	push.tap(kDevice);
	CHECK_FALSE(push.hazeShown());
}

// Its encoders are the eight controls, a touch an undo step; its first keys the modes; the rest does nothing.
TEST(HazePage, ItsEncodersAndKeys) {
	Push push;
	push.shiftConvert();
	push.asked();
	push.turn(0, 3);
	push.turn(7, -2);
	push.tap(103);
	push.tap(105);
	CHECK((push.asked() == Asked{TurnHaze{0, 3}, TurnHaze{7, -2}, ChooseHaze{1}}));
	push.said.mode = 1;
	push.says();
	CHECK_EQUAL(123, push.lights[102]);
	CHECK_EQUAL(122, push.lights[103]);
	push.touch(2);
	CHECK((push.asked() == Asked{NewEdit{}}));
	push.lift(2);
	// Delete: lit for what the mode that plays has changed, and a touch puts it back
	push.said.values[0][3] = 9;
	push.says();
	CHECK_EQUAL(0, push.lights[kDelete]);
	push.said.values[1][3] = 9;
	push.says();
	CHECK_EQUAL(16, push.lights[kDelete]);
	push.press(kDelete);
	CHECK_EQUAL(127, push.lights[kDelete]);
	push.touch(3);
	push.turn(3, 4);
	push.letGo(kDelete);
	push.turn(3, 4); // until the finger lifts
	CHECK((push.asked() == Asked{NewEdit{}, ResetHaze{3}}));
	push.lift(3);
	push.turn(3, 4);
	CHECK((push.asked() == Asked{TurnHaze{3, 4}}));
}

// SONG goes to the song's own page last shown, a key below the display to that track's sound; Session keeps the page open.
TEST(HazePage, TheOtherWaysOut) {
	Push push(4, false);
	push.tap(kDevice);
	push.tap(kSeven); // SONG
	CHECK_EQUAL(123, push.lights[104]);
	push.tap(103); // KNOBS
	push.tap(104);
	CHECK(push.hazeShown());
	push.tap(kSession);
	CHECK(push.hazeShown());
	push.tap(kSeven);
	CHECK(push.songShown());
	CHECK_EQUAL(1, push.songPage());
	push.tap(104);
	push.press(kMute);
	push.tap(21); // mutes, and stays
	push.letGo(kMute);
	CHECK(push.hazeShown());
	push.asked();
	push.tap(21);
	CHECK((push.asked() == Asked{SelectTrack{.window = 0, .strip = 1}}));
	CHECK(push.deviceShown());
	CHECK_FALSE(push.hazeShown());
	CHECK_FALSE(push.songShown());
	push.shiftConvert();
	push.tap(kMix);
	CHECK(push.mixShown());
	CHECK(push.mixParam() == Param::volume);
	push.shiftConvert();
	push.tap(kBrowse);
	CHECK_FALSE(push.deviceShown());
	// In a clip's view KNOBS is dark, and HAZE stays on the third
	Push clip(4, true);
	clip.tap(kDevice);
	clip.tap(kSeven);
	CHECK_EQUAL(0, clip.lights[103]);
	CHECK_EQUAL(123, clip.lights[104]);
}

// Upper 7 opens the page wherever it says FROZEN, and says BACK there; otherwise it is what it was.
TEST(HazePage, TheFrozenKeyOpensItAndGoesBack) {
	Push push;
	push.tap(kMix);
	CHECK_EQUAL(0, push.lights[kSeven]);
	push.tap(kSeven);
	CHECK(push.mixShown());
	push.saysFrozen(true);
	CHECK_EQUAL(122, push.lights[kSeven]);
	push.tap(kSeven);
	CHECK(push.hazeShown());
	CHECK(push.hazeByKey());
	CHECK_EQUAL(123, push.lights[kSeven]);
	push.saysFrozen(false); // BACK stays when the freeze ends
	push.tap(kSeven);
	CHECK(push.mixShown());
	CHECK_FALSE(push.hazeByKey());
	CHECK_EQUAL(0, push.lights[kSeven]);
	push.tap(kDevice);
	push.saysFrozen(true);
	CHECK_EQUAL(122, push.lights[kSeven]);
	push.saysFrozen(false);
	CHECK_EQUAL(123, push.lights[kSeven]);
	push.tap(kSeven);
	CHECK(push.songShown());
}

namespace {
/// Opens HAZE's page from where the Push is, one way or the other, and goes back the same way.
void thereAndBack(Push& push, bool byKey) {
	if (byKey) {
		push.saysFrozen(true);
		push.tap(kSeven);
		CHECK(push.hazeShown());
		push.turn(3, 1);
		push.tap(kSeven);
		push.saysFrozen(false);
	}
	else {
		push.shiftConvert();
		CHECK(push.hazeShown());
		push.turn(3, 1);
		push.shiftConvert();
	}
	CHECK_FALSE(push.hazeShown());
	push.asked();
}
} // namespace

// Going back restores where one was, as it was left: after it an encoder turns what it turned before.
TEST(HazePage, GoingBackRestoresWhereOneWas) {
	for (bool const byKey : {false, true}) {
		for (Param const param : {Param::volume, Param::pan, Param::haze}) {
			Push push;
			push.tap(kMix);
			push.tap(102 + int(param));
			thereAndBack(push, byKey);
			CHECK(push.mixShown());
			push.turn(1, 5);
			CHECK((push.asked() == Asked{TurnParam{.window = 0, .strip = 1, .param = param, .steps = 5}}));
			CHECK_EQUAL(122, push.lights[102 + int(param)]);
			push.tap(kMix); // Mix by its own button still opens on VOLUME
			push.tap(kMix);
			CHECK(push.mixParam() == Param::volume);
		}
		{ // a sound's second page
			Push push;
			push.tap(kDevice);
			push.tap(103);
			thereAndBack(push, byKey);
			push.turn(1, 5);
			CHECK((push.asked() == Asked{TurnHosted{.track = 0, .engine = 4, .control = 1, .steps = 5, .page = 1}}));
		}
		{ // a kit's second eight drums
			Push push;
			push.kit(16);
			push.tap(kDevice);
			push.tap(kEight);
			CHECK_EQUAL(8, push.firstDrum());
			thereAndBack(push, byKey);
			CHECK(push.drumKeys());
			CHECK_EQUAL(8, push.firstDrum());
		}
		for (int const page : {0, 1}) { // COMP and KNOBS
			Push push(4, false);
			push.tap(kDevice);
			push.tap(kSeven);
			push.tap(102 + page);
			thereAndBack(push, byKey);
			CHECK(push.songShown());
			CHECK_EQUAL(page, push.songPage());
		}
	}
	Push push; // the OLED's view, where the keys above the display are the Deluge's
	thereAndBack(push, false);
	CHECK_FALSE(push.deviceShown() || push.mixShown());
}

// From the song's page Shift and Convert goes back there. What was noted is forgotten with another song, or once the page is
// left in any other way: going back then shows the OLED's view.
TEST(HazePage, WhatWasNotedIsForgotten) {
	Push push;
	push.tap(kDevice);
	push.tap(kSeven);
	push.tap(104);
	push.shiftConvert();
	CHECK(push.songShown());
	push.shiftConvert();
	push.said.songNumber++;
	push.says();
	CHECK(push.hazeShown());
	push.shiftConvert();
	CHECK_FALSE(push.deviceShown() || push.mixShown());
	push.tap(kMix);
	push.shiftConvert();
	push.tap(kSeven); // SONG
	push.tap(104);
	push.shiftConvert();
	CHECK(push.songShown());
}

TEST_GROUP(HazeDrums){};

// Section 4: with a kit, upper 8 goes through its drums' shares, eight at a time, and back to HAZE's eight controls; with
// Affect Entire on too. The keys below are the drums.
TEST(HazeDrums, UpperEightGoesThroughTheShares) {
	for (bool const entire : {false, true}) {
		Push push;
		push.kit(12, entire);
		push.shiftConvert();
		push.asked();
		CHECK_EQUAL(123, push.lights[kEight]);
		CHECK_FALSE(push.drumKeys());
		push.tap(kEight);
		CHECK(push.hazeDrums());
		CHECK(push.drumKeys());
		CHECK_EQUAL(122, push.lights[kEight]);
		CHECK_EQUAL(0, push.lights[102]);
		CHECK_EQUAL(0, push.lights[103]);
		push.tap(103); // dark
		push.turn(1, -5);
		push.turn(2, -5); // a MIDI drum has no share
		push.tap(21);
		CHECK((push.asked()
		       == Asked{TurnShare{.track = 0, .drum = 10, .steps = -5}, SelectDrum{.track = 0, .drum = 1, .key = 1}, LetGoDrum{1}}));
		push.tap(kEight);
		CHECK_EQUAL(8, push.firstDrum());
		push.turn(0, 1);
		push.turn(4, 1); // there are twelve
		CHECK((push.asked() == Asked{TurnShare{.track = 0, .drum = 3, .steps = 1}}));
		push.tap(kEight);
		CHECK_FALSE(push.hazeDrums());
		CHECK(push.hazeShown());
		push.turn(0, 1);
		CHECK((push.asked() == Asked{TurnHaze{0, 1}}));
	}
}

// Delete and a touch puts a share back; Delete and a drum's key does nothing here, where on the Device page it resets the drum.
TEST(HazeDrums, DeletePutsAShareBackAndNoDrum) {
	Push push;
	push.seen(push.device(0, 4, 1, false, 2, 7)); // something of the drum is set
	push.kit(8);
	push.shiftConvert();
	push.tap(kEight);
	CHECK_EQUAL(0, push.lights[kDelete]);
	push.said.shares[1] = 40;
	push.says();
	CHECK_EQUAL(16, push.lights[kDelete]);
	push.asked();
	push.press(kDelete);
	push.tap(20);
	push.touch(1);
	push.touch(2);
	push.letGo(kDelete);
	CHECK((push.asked() == Asked{NewEdit{}, ResetShare{.track = 0, .drum = 6}, NewEdit{}}));
	// Another track, no kit: HAZE's own eight
	push.seen(push.device(1, 0, 0));
	push.seen(push.drums(0, -1, 0));
	CHECK_FALSE(push.hazeDrums());
	CHECK_EQUAL(0, push.lights[kEight]);
	CHECK_EQUAL(122, push.lights[102]);
}

// The Mix page's third key: the encoders are the tracks' sends.
TEST(HazePage, TheMixPagesThirdKeyIsTheSends) {
	Push push;
	push.tap(kMix);
	CHECK_EQUAL(123, push.lights[104]);
	push.tap(104);
	CHECK_EQUAL(122, push.lights[104]);
	CHECK_EQUAL(123, push.lights[102]);
	push.turn(4, 6);
	CHECK((push.asked() == Asked{TurnParam{.window = 0, .strip = 4, .param = Param::haze, .steps = 6}}));
}
