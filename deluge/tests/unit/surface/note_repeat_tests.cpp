// Note repeat (../firmware/note_repeat.h): held pads played again on the song's tick grid, the firmware played by a
// port that records what it is told. The grid in these tests is the Deluge's at its usual resolution, 96 ticks a
// quarter note, so (docs/push2-ux-spec.md 7.4's rates) 1/4 is 96 ticks, 1/4t 64, 1/8 48, 1/8t 32, 1/16 24, 1/16t 16,
// 1/32 12 and 1/32t 8.
#include "note_repeat.h"
#include "CppUTest/TestHarness.h"
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace {
using front_panel::Pad;
using note_repeat::Moment;
using note_repeat::Repeater;

struct Played {
	int64_t tick;
	int x, y;
	int velocity; ///< 0: released
	bool operator==(Played const&) const = default;
};

/// The firmware as the tests play it.
struct TestFirmware : note_repeat::Port {
	Moment moment{.noteView = true, .mayRepeat = true, .playing = true, .tick = 0, .ticksPerQuarter = 96, .recording = true};
	bool takesPads = true;
	std::vector<Played> played;
	std::set<std::pair<int, int>> down;
	Moment now() override { return moment; }
	bool isPressed(Pad pad) override { return down.contains({pad.x, pad.y}); }
	bool play(Pad pad, int velocity) override {
		if (!takesPads) {
			return false;
		}
		velocity != 0 ? (void)down.insert({pad.x, pad.y}) : (void)down.erase({pad.x, pad.y});
		played.push_back({moment.tick, pad.x, pad.y, velocity});
		return true;
	}
	int notesEnded = 0;
	void endNotes() override { notesEnded++; }
	bool picBytes = false; ///< Whether PIC bytes wait for the firmware to read
	bool picPending() override { return picBytes; }
};
} // namespace

TEST_GROUP(NoteRepeat) {
	Repeater repeater;
	TestFirmware firmware;

	void runTo(int64_t lastTick) {
		for (; firmware.moment.tick < lastTick; firmware.moment.tick++) {
			repeater.run(firmware);
		}
		repeater.run(firmware);
	}
	void jumpTo(int64_t tick) {
		firmware.moment.tick = tick;
		repeater.run(firmware);
	}
	/// The ticks this pad was pressed at.
	std::vector<int64_t> presses(int x, int y) {
		std::vector<int64_t> ticks;
		for (auto const& p : firmware.played) {
			if (p.x == x && p.y == y && p.velocity != 0) {
				ticks.push_back(p.tick);
			}
		}
		return ticks;
	}
	using Ticks = std::vector<int64_t>;
};

TEST(NoteRepeat, AHeldPadPlaysAtOnceThenOnEverySixteenthUntilItIsReleased) {
	repeater.setOn(true);
	firmware.moment.tick = 5;
	repeater.press({2, 3}, 100);
	runTo(50);
	repeater.release({2, 3});
	runTo(200);
	// Each repeat ends the note a tick before its step, so a note recorded at the step in the loop's last pass isn't
	// the one ended, and starts it again on the step.
	CHECK((firmware.played
	       == std::vector<Played>{{5, 2, 3, 100}, {23, 2, 3, 0}, {24, 2, 3, 100}, {47, 2, 3, 0}, {48, 2, 3, 100}, {50, 2, 3, 0}}));
}

// With nothing recorded the pad is down all the time but at the step itself: let go before it, a note the clip has at
// the step would play in the pad's place.
TEST(NoteRepeat, NotRecordingARepeatReleasesAndPressesOnTheStep) {
	firmware.moment.recording = false;
	repeater.setOn(true);
	repeater.press({2, 3}, 100);
	runTo(30);
	CHECK((firmware.played == std::vector<Played>{{0, 2, 3, 100}, {24, 2, 3, 0}, {24, 2, 3, 100}}));
}

// Recording, a run so late that it missed the tick before the step plays no repeat there: released on the step, the pad
// would cut the note an earlier pass recorded at it. The next step is played as ever.
TEST(NoteRepeat, RecordingARepeatWhoseReleaseCameTooLateIsSkipped) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(22);
	jumpTo(25);
	CHECK((firmware.played == std::vector<Played>{{0, 0, 0, 100}}));
	runTo(50);
	CHECK((presses(0, 0) == Ticks{0, 48}));
}

// At a finer resolution a tick is shorter than the time between two runs (384 a quarter note: 1.6 ms at 100 BPM), and
// recording still plays every step: 1/16 is 96 ticks here, the runs 3 ticks apart and none a tick before a step.
TEST(NoteRepeat, RecordingAtAFineResolutionPlaysEveryStep) {
	firmware.moment.ticksPerQuarter = 384;
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	for (int64_t tick = 1; tick < 300; tick += 3) {
		jumpTo(tick);
	}
	CHECK((presses(0, 0) == Ticks{1, 97, 193, 289}));
}

// A pad released for its repeat as the count-in ends, the next run a tick into the song: it plays then, not a whole
// step later.
TEST(NoteRepeat, TheFirstStepAfterTheCountInIsPlayedWhenItsRunIsLate) {
	repeater.setRate(0);
	repeater.setOn(true);
	firmware.moment.tick = 300;
	repeater.press({0, 0}, 100);
	runTo(383);
	jumpTo(1);
	CHECK((presses(0, 0) == Ticks{300, 1}));
}

// An adopted pad let go just before its repeat, its release here held up behind another pad's waiting press: pressed
// again now, nothing would ever release it.
TEST(NoteRepeat, AnAdoptedPadIsNotPressedAgainWhileACommandWaits) {
	firmware.down = {{0, 0}, {1, 0}};
	repeater.setOn(true);
	repeater.adopt({0, 0}, 70);
	runTo(23); // Released for its repeat at 24
	repeater.press({1, 0}, 90); // Waits: the front panel hasn't released it yet
	repeater.release({0, 0});
	runTo(24);
	firmware.down.erase({1, 0});
	runTo(30);
	CHECK_FALSE(firmware.down.contains({0, 0}));
	CHECK(presses(0, 0).empty());
	CHECK_EQUAL(1u, presses(1, 0).size());
}

TEST(NoteRepeat, WithRepeatOffAPadPlaysOnce) {
	repeater.press({2, 3}, 100);
	runTo(100);
	repeater.release({2, 3});
	runTo(200);
	CHECK((firmware.played == std::vector<Played>{{0, 2, 3, 100}, {100, 2, 3, 0}}));
}

// The steps of each rate over half a bar from tick 1 (so the press, on no step, is the first).
TEST(NoteRepeat, EachRateHasItsOwnGridTripletsIncluded) {
	Ticks const expected[note_repeat::kRates] = {
	    {1, 96, 192},
	    {1, 64, 128, 192},
	    {1, 48, 96, 144, 192},
	    {1, 32, 64, 96, 128, 160, 192},
	    {1, 24, 48, 72, 96, 120, 144, 168, 192},
	    {1, 16, 32, 48, 64, 80, 96, 112, 128, 144, 160, 176, 192},
	    {1, 12, 24, 36, 48, 60, 72, 84, 96, 108, 120, 132, 144, 156, 168, 180, 192},
	    {1,   8,   16,  24,  32,  40,  48,  56,  64,  72,  80,  88, 96,
	     104, 112, 120, 128, 136, 144, 152, 160, 168, 176, 184, 192},
	};
	repeater.setOn(true);
	for (int rate = 0; rate < note_repeat::kRates; rate++) {
		firmware.played.clear();
		firmware.moment.playing = false;
		jumpTo(0);
		firmware.moment.playing = true;
		firmware.moment.tick = 1;
		repeater.setRate(rate);
		repeater.press({0, 0}, 100);
		runTo(192);
		repeater.release({0, 0});
		repeater.run(firmware);
		CHECK(expected[rate] == presses(0, 0));
	}
}

// At 10 ticks a quarter 1/16 is 2.5 ticks, its steps at 2.5, 5, 7.5, 10...: played at the first tick not before each.
TEST(NoteRepeat, AStepThatIsNoWholeNumberOfTicksNeverDrifts) {
	firmware.moment.ticksPerQuarter = 10;
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(20);
	CHECK((Ticks{0, 3, 5, 8, 10, 13, 15, 18, 20} == presses(0, 0)));
}

TEST(NoteRepeat, AfterADayOfPlayingRepeatsAreStillOnTheGrid) {
	int64_t const day = int64_t(96) * 120 * 60 * 24; // ticks at 120 BPM
	firmware.moment.tick = day + 1;
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(day + 50);
	CHECK((Ticks{day + 1, day + 24, day + 48} == presses(0, 0)));
}

// The poll can come late (a long render, the card): the late steps are one repeat, and the next is on the grid again.
TEST(NoteRepeat, ALateRunPlaysOneRepeatNotABurstAndTheNextIsOnTheGrid) {
	firmware.moment.recording = false;
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	jumpTo(0);
	jumpTo(77); // 24, 48 and 72 went by
	runTo(96);
	CHECK((Ticks{0, 77, 96} == presses(0, 0)));
}

// Between a repeat's release, a tick before its step, and its press on the step.
TEST(NoteRepeat, APadLetGoJustBeforeItsRepeatIsNotPressedAgain) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(23);
	repeater.release({0, 0});
	runTo(50);
	CHECK((firmware.played == std::vector<Played>{{0, 0, 0, 100}, {23, 0, 0, 0}}));
}

TEST(NoteRepeat, RepeatTurnedOffJustBeforeARepeatHoldsTheNoteAgainAtOnce) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(23);
	repeater.setOn(false);
	runTo(100);
	CHECK((firmware.played == std::vector<Played>{{0, 0, 0, 100}, {23, 0, 0, 0}, {23, 0, 0, 100}}));
	repeater.release({0, 0});
	runTo(101);
	CHECK(firmware.down.empty());
}

TEST(NoteRepeat, NoteViewLeftJustBeforeARepeatNeverPressesThePadAgain) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(23);
	firmware.moment.noteView = false;
	repeater.setOn(false);
	runTo(30);
	firmware.moment.noteView = true;
	repeater.setOn(true);
	runTo(60);
	repeater.release({0, 0});
	runTo(61);
	CHECK((firmware.played == std::vector<Played>{{0, 0, 0, 100}, {23, 0, 0, 0}}));
}

TEST(NoteRepeat, ShiftHeldJustBeforeARepeatPlaysItOnceLetGo) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(23);
	firmware.moment.mayRepeat = false;
	runTo(30);
	firmware.moment.mayRepeat = true;
	runTo(50);
	CHECK((Ticks{0, 30, 48} == presses(0, 0)));
}

TEST(NoteRepeat, ARepeatsPressTheFirmwareCantTakeYetIsPlayedOnceItCan) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(23);
	firmware.takesPads = false;
	runTo(26);
	firmware.takesPads = true;
	runTo(50);
	CHECK((Ticks{0, 26, 48} == presses(0, 0)));
}

TEST(NoteRepeat, ANewRateJustBeforeARepeatLeavesNoLongGap) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(23);
	repeater.setRate(2); // 1/8: no step at 24
	runTo(50);
	CHECK((Ticks{0, 23, 48} == presses(0, 0)));
}

// Pressed a little ahead of a step (a 64th at most: 6 ticks), the press is that step's: the step doesn't play again
// right after it.
TEST(NoteRepeat, APressJustAheadOfAStepIsThatStepsOwnHitPlayedEarly) {
	firmware.moment.tick = 18;
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(50);
	CHECK((Ticks{18, 48} == presses(0, 0)));
}

TEST(NoteRepeat, APressFurtherAheadOfAStepIsFollowedByThatStep) {
	firmware.moment.tick = 17;
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(50);
	CHECK((Ticks{17, 24, 48} == presses(0, 0)));
}

// At 1/4 half a step is an eighth note: far too long for a press to stand for the next step.
TEST(NoteRepeat, AtASlowRateAPressIsStillOnlyASixtyFourthEarly) {
	repeater.setRate(0);
	repeater.setOn(true);
	firmware.moment.tick = 60;
	repeater.press({0, 0}, 100);
	runTo(91);
	repeater.press({1, 0}, 100);
	runTo(200);
	CHECK((Ticks{60, 96, 192} == presses(0, 0)));
	CHECK((Ticks{91, 192} == presses(1, 0)));
}

// At 1/32t (8 ticks) half a step is less than a 64th.
TEST(NoteRepeat, AtAFastRateAPressIsAtMostHalfAStepEarly) {
	repeater.setRate(7);
	repeater.setOn(true);
	firmware.moment.tick = 3;
	repeater.press({0, 0}, 100);
	runTo(4);
	repeater.press({1, 0}, 100);
	runTo(16);
	CHECK((Ticks{3, 8, 16} == presses(0, 0)));
	CHECK((Ticks{4, 16} == presses(1, 0)));
}

TEST(NoteRepeat, RepeatTurnedOnWellAheadOfAStepPlaysThatStep) {
	repeater.press({0, 0}, 100);
	runTo(14);
	repeater.setOn(true);
	runTo(50);
	CHECK((Ticks{0, 24, 48} == presses(0, 0)));
}

TEST(NoteRepeat, EachHeldPadRepeatsAtItsOwnVelocityInStepWithTheOthers) {
	repeater.setOn(true);
	repeater.press({0, 0}, 30);
	runTo(4);
	repeater.press({1, 0}, 110);
	runTo(24);
	repeater.release({0, 0});
	runTo(48);
	CHECK((firmware.played
	       == std::vector<Played>{{0, 0, 0, 30},
	                              {4, 1, 0, 110},
	                              {23, 0, 0, 0},
	                              {23, 1, 0, 0},
	                              {24, 0, 0, 30},
	                              {24, 1, 0, 110},
	                              {24, 0, 0, 0},
	                              {47, 1, 0, 0},
	                              {48, 1, 0, 110}}));
}

TEST(NoteRepeat, PressureChangesTheVelocityOfThatPadsNextRepeats) {
	repeater.setOn(true);
	repeater.press({0, 0}, 30);
	repeater.press({1, 0}, 40);
	runTo(1);
	repeater.setVelocity({0, 0}, 90);
	firmware.played.clear();
	runTo(24);
	CHECK((firmware.played == std::vector<Played>{{23, 0, 0, 0}, {23, 1, 0, 0}, {24, 0, 0, 90}, {24, 1, 0, 40}}));
}

TEST(NoteRepeat, ANewRateTakesOverFromItsNextStep) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(30);
	repeater.setRate(2); // 1/8: the steps are 48, 96...
	runTo(50);
	repeater.setRate(6); // 1/32: 60, 72
	runTo(75);
	CHECK((Ticks{0, 24, 48, 60, 72} == presses(0, 0)));
}

TEST(NoteRepeat, TurningRepeatOffLeavesTheNoteHeldUntilThePadIsReleased) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(30);
	repeater.setOn(false);
	runTo(100);
	CHECK(firmware.down.contains({0, 0}));
	repeater.release({0, 0});
	runTo(101);
	CHECK(firmware.down.empty());
	CHECK((Ticks{0, 24} == presses(0, 0)));
}

TEST(NoteRepeat, TurningRepeatOnAgainRepeatsAPadStillHeld) {
	repeater.press({0, 0}, 100);
	runTo(30);
	repeater.setOn(true);
	runTo(50);
	CHECK((Ticks{0, 48} == presses(0, 0)));
}

// A pad pressed on the front panel before repeat was on: its own press and release go over the PIC link.
TEST(NoteRepeat, AnAdoptedPadRepeatsOnceTheFirmwareHasItDownAndItsReleaseIsNotPlayedHere) {
	repeater.setOn(true);
	repeater.adopt({0, 0}, 70);
	runTo(30); // Its press is still on its way: nothing to repeat
	CHECK(firmware.played.empty());
	firmware.down.insert({0, 0});
	runTo(50);
	CHECK((firmware.played == std::vector<Played>{{47, 0, 0, 0}, {48, 0, 0, 70}}));
	repeater.release({0, 0});
	runTo(100);
	CHECK_EQUAL(2u, firmware.played.size());
}

// The front panel's release can reach the firmware before the command does: a repeat then would never be released.
TEST(NoteRepeat, APadTheFirmwareHasSeenReleasedIsNotPressedAgain) {
	repeater.setOn(true);
	repeater.adopt({0, 0}, 70);
	firmware.down.insert({0, 0});
	runTo(30);
	firmware.played.clear();
	firmware.down.clear();
	runTo(100);
	CHECK(firmware.played.empty());
}

// Let go and pressed again at once, with the front panel's release of its first press still on its way: the new press
// waits for it, or it would end the new note.
TEST(NoteRepeat, APressWaitsForTheFrontPanelsReleaseOfThatPad) {
	firmware.down.insert({0, 0});
	repeater.press({0, 0}, 100);
	runTo(3);
	CHECK(firmware.played.empty());
	firmware.down.clear();
	runTo(4);
	CHECK((Ticks{3} == presses(0, 0)));
}

TEST(NoteRepeat, APressDoesNotWaitForeverForAReleaseThatNeverComes) {
	firmware.down.insert({0, 0});
	repeater.press({0, 0}, 100);
	runTo(100);
	CHECK_EQUAL(1u, presses(0, 0).size());
}

TEST(NoteRepeat, LeavingNoteViewEndsTheRepeatsButNotTheReleases) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(30);
	CHECK(repeater.inNoteView());
	firmware.moment.noteView = false;
	runTo(60);
	CHECK_FALSE(repeater.inNoteView());
	CHECK_EQUAL(1, firmware.notesEnded);
	firmware.moment.noteView = true; // Back, with the pad still held: it needs a new press
	runTo(100);
	CHECK((Ticks{0, 24} == presses(0, 0)));
	repeater.release({0, 0});
	runTo(101);
	CHECK(firmware.down.empty());
}

TEST(NoteRepeat, LeavingNoteViewAndLettingThePadGoBeforeTheNextRunStillEndsTheNote) {
	repeater.press({0, 0}, 100);
	runTo(30);
	firmware.moment.noteView = false;
	repeater.release({0, 0});
	runTo(31);
	CHECK_EQUAL(1, firmware.notesEnded);
	CHECK(firmware.down.empty());
}

TEST(NoteRepeat, LeavingNoteViewWithNothingHeldEndsNoNotes) {
	runTo(1);
	firmware.moment.noteView = false;
	runTo(2);
	CHECK_EQUAL(0, firmware.notesEnded);
}

// Shift held, say: a pad pressed now is a shortcut.
TEST(NoteRepeat, WhileAPadWouldBeAShortcutTheRepeatsPauseAndGoOnOnTheGrid) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(10);
	firmware.moment.mayRepeat = false;
	runTo(55);
	firmware.moment.mayRepeat = true;
	runTo(75);
	CHECK((Ticks{0, 72} == presses(0, 0)));
}

TEST(NoteRepeat, APadPressedAsAShortcutDoesNotRepeat) {
	repeater.setOn(true);
	firmware.moment.mayRepeat = false;
	repeater.press({0, 0}, 100);
	runTo(10);
	firmware.moment.mayRepeat = true;
	runTo(100);
	CHECK((Ticks{0} == presses(0, 0)));
}

// Stopped, the first pad held starts the grid, at the song's tempo; another joins it.
TEST(NoteRepeat, WithTheSongStoppedTheFirstPadHeldStartsTheGrid) {
	firmware.moment.playing = false;
	firmware.moment.tick = 1007;
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(1010);
	repeater.press({1, 0}, 100);
	runTo(1060);
	CHECK((Ticks{1007, 1031, 1055} == presses(0, 0)));
	CHECK((Ticks{1010, 1031, 1055} == presses(1, 0)));
	repeater.release({0, 0});
	repeater.release({1, 0});
	runTo(1070);
	repeater.press({0, 0}, 100); // Nothing held: a grid of its own
	runTo(1095);
	CHECK((Ticks{1007, 1031, 1055, 1070, 1094} == presses(0, 0)));
}

TEST(NoteRepeat, StartingTheSongPlaysItsFirstStepAndStoppingItRepeatsAStepLater) {
	firmware.moment.playing = false;
	firmware.moment.tick = 1000;
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(1010);
	firmware.moment.playing = true;
	firmware.moment.tick = 0;
	runTo(30);
	firmware.moment.playing = false;
	firmware.moment.tick = 2000;
	runTo(2030);
	CHECK((Ticks{1000, 0, 24, 2024} == presses(0, 0)));
}

// The count-in over, or the song started again: the tick goes back to 0.
TEST(NoteRepeat, WhenTheSongJumpsBackTheGridGoesOnFromThere) {
	repeater.setOn(true);
	firmware.moment.tick = 340;
	repeater.press({0, 0}, 100);
	runTo(380);
	firmware.moment.tick = 0;
	runTo(30);
	CHECK((Ticks{340, 360, 0, 24} == presses(0, 0)));
}

// Pressed just before the count-in ends, the press is the song's first step played early.
TEST(NoteRepeat, APressJustBeforeTheSongJumpsBackIsItsFirstStep) {
	repeater.setOn(true);
	firmware.moment.tick = 379;
	repeater.press({0, 0}, 100);
	runTo(383);
	firmware.moment.tick = 0;
	runTo(50);
	CHECK((Ticks{379, 24, 48} == presses(0, 0)));
}

TEST(NoteRepeat, ATickCountATickLowerThanItJustWasRepeatsNothingTwice) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(24);
	jumpTo(23);
	runTo(48);
	CHECK((Ticks{0, 24, 48} == presses(0, 0)));
}

// The card routine has the firmware: it takes no pads. What was asked for comes after, in order.
TEST(NoteRepeat, WhatTheFirmwareCantTakeNowIsPlayedLaterInOrder) {
	firmware.takesPads = false;
	repeater.press({0, 0}, 100);
	repeater.release({0, 0});
	repeater.press({1, 0}, 90);
	runTo(3);
	CHECK(firmware.played.empty());
	firmware.takesPads = true;
	runTo(4);
	CHECK((firmware.played == std::vector<Played>{{3, 0, 0, 100}, {3, 0, 0, 0}, {3, 1, 0, 90}}));
}

TEST(NoteRepeat, NoCommandIsLostWhenTheRingIsFull) {
	for (int i = 0; i < 500; i++) {
		repeater.press({0, 0}, 100);
		repeater.release({0, 0});
	}
	repeater.press({1, 1}, 100);
	for (int i = 0; i < 10; i++) {
		repeater.run(firmware);
		repeater.flush();
	}
	CHECK_EQUAL(1001u, firmware.played.size());
	CHECK((firmware.down == std::set<std::pair<int, int>>{{1, 1}}));
}

TEST(NoteRepeat, ReleaseAllReleasesEveryPadAndTurnsRepeatOff) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	repeater.press({1, 0}, 100);
	runTo(1);
	repeater.releaseAll();
	runTo(2);
	CHECK(firmware.down.empty());
	repeater.press({2, 0}, 100);
	runTo(50);
	CHECK_EQUAL(1u, presses(2, 0).size());
}

TEST(NoteRepeat, StoppingReleasesThePadsAndDropsWhatWaits) {
	repeater.setOn(true);
	repeater.press({0, 0}, 100);
	runTo(30);
	repeater.press({1, 0}, 100);
	repeater.stop(firmware);
	CHECK(firmware.down.empty());
	CHECK_FALSE(repeater.inNoteView());
	CHECK(presses(1, 0).empty());
}

// The surface's thread against the firmware's: every pad pressed is released in the end.
TEST(NoteRepeat, PressesFromAnotherThreadAllArriveAndAllAreReleased) {
	repeater.setOn(true);
	std::atomic<bool> done{false};
	std::thread surface([this, &done] {
		for (int i = 0; i < 5000; i++) {
			repeater.press({i % 16, i % 8}, 100);
			repeater.release({i % 16, i % 8});
		}
		while (repeater.flush(), !done) {
		}
	});
	for (size_t releases = 0; releases < 5000;) {
		jumpTo(firmware.moment.tick + 1);
		releases = 0;
		for (auto const& p : firmware.played) {
			releases += p.velocity == 0;
		}
	}
	done = true;
	surface.join();
	for (int i = 0; i < 100; i++) { // A repeat's release counts above too, so some commands may still wait
		repeater.flush();
		jumpTo(firmware.moment.tick + 1);
	}
	CHECK(firmware.down.empty());
}

// A press or release waits while PIC bytes wait for the firmware to read (a Shift pressed or let go just before it may be
// among them), and goes once they're read.
TEST(NoteRepeat, APressAndAReleaseWaitForThePicBytesBeforeThem) {
	firmware.picBytes = true;
	repeater.press({2, 3}, 100);
	jumpTo(1);
	jumpTo(2);
	CHECK(firmware.played.empty());
	firmware.picBytes = false;
	jumpTo(3);
	CHECK((firmware.played == std::vector<Played>{{3, 2, 3, 100}}));
	firmware.picBytes = true;
	repeater.release({2, 3});
	jumpTo(4);
	CHECK_EQUAL(1u, firmware.played.size());
	firmware.picBytes = false;
	jumpTo(5);
	CHECK((firmware.played.back() == Played{5, 2, 3, 0}));
}

// PIC bytes that keep coming (the firmware not reading them: a song loading) hold a press up only about 50 runs.
TEST(NoteRepeat, PicBytesHoldAPressUpOnlySoLong) {
	firmware.picBytes = true;
	repeater.press({2, 3}, 100);
	for (int tick = 1; tick <= 60; tick++) {
		jumpTo(tick);
	}
	CHECK_EQUAL(1u, firmware.played.size());
}

// A pad pressed as a shortcut (Shift held, Repeat off) and kept held, Shift then let go and Repeat turned on: it was no
// note, so it isn't pressed again (in the sound editor that would be the shortcut again).
TEST(NoteRepeat, RepeatTurnedOnDoesNotRepeatAPadPressedAsAShortcut) {
	firmware.moment.mayRepeat = false;
	repeater.press({6, 0}, 100);
	jumpTo(1);
	firmware.moment.mayRepeat = true;
	repeater.setOn(true);
	runTo(60);
	CHECK((presses(6, 0) == Ticks{1}));
}
