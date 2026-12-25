// The Command path's queue (../firmware/command_path.h) with no firmware: what the surface posts, and what the firmware's
// thread is given, when. Two threads at once: ../../threads/command_path_threads_tests.cpp. What the commands do:
// ../headless/command_path_tests.cpp and mix_command_tests.cpp.
#include "CppUTest/TestHarness.h"
#include "command_path.h"
#include <optional>

using command_path::Bend;
using command_path::Command;
using command_path::Param;
using command_path::Queue;
using command_path::SelectTrack;
using command_path::TurnParam;

namespace {
TurnParam turn(int strip, int steps, int window = 0) {
	return {.window = window, .strip = strip, .param = Param::volume, .steps = steps};
}
} // namespace

TEST_GROUP(CommandQueue) {
	Queue queue;
	void setup() override { queue.open(); }
	bool post(Command const& command, uint32_t afterPicBytes = 0) {
		return queue.post(command, queue.song(), afterPicBytes);
	}
	void checkTaken(Command const& expected, uint32_t picBytesRead = 0) {
		auto const taken = queue.take(picBytesRead);
		CHECK(taken.has_value());
		CHECK(expected == taken->command);
		CHECK_FALSE(taken->songIsGone);
	}
	void checkNothing(uint32_t picBytesRead = 0) { CHECK_FALSE(queue.take(picBytesRead).has_value()); }
};

TEST(CommandQueue, CommandsAreTakenOnceInTheOrderAskedFor) {
	checkNothing();
	post(turn(0, 3));
	post(turn(5, -1));
	checkTaken(turn(0, 3));
	checkTaken(turn(5, -1));
	checkNothing();
}

// Two bytes queued before it: a command waits until the firmware has read both.
TEST(CommandQueue, ACommandWaitsForThePicBytesBeforeIt) {
	post(turn(0, 3), 2);
	checkNothing(0);
	checkNothing(1);
	checkTaken(turn(0, 3), 2);
}

// The byte counts are 32 bits wide and wrap: 2 is 4 after 4294967294.
TEST(CommandQueue, TheBytesCountMayWrap) {
	post(turn(0, 3), 2);
	checkNothing(0xFFFFFFFE);
	checkTaken(turn(0, 3), 3);
}

// Turns of one knob with nothing pressed between them are one command, their net; another strip's or window's are their
// own, and don't keep them apart.
TEST(CommandQueue, TurnsOfAKnobThatWaitAddUp) {
	post(turn(1, 30));
	post(turn(2, 5));
	post(turn(1, 4, 8));
	post(turn(1, -1));
	checkTaken(turn(1, 29));
	checkTaken(turn(2, 5));
	checkTaken(turn(1, 4, 8));
	checkNothing();
}

// Turn, press, turn: the second turn is after the press, so it is a command of its own.
TEST(CommandQueue, TurnsWithAPressBetweenDontAddUp) {
	post(turn(1, 3), 0);
	post(turn(1, 4), 1);
	checkTaken(turn(1, 3), 0);
	checkNothing(0);
	checkTaken(turn(1, 4), 1);
}

// A turn asked for after the firmware took the last one is a command of its own.
TEST(CommandQueue, ATurnAfterTheLastWasTakenIsTakenToo) {
	post(turn(1, 3));
	checkTaken(turn(1, 3));
	post(turn(1, 4));
	checkTaken(turn(1, 4));
	checkNothing();
}

// Turned on and on while nothing is taken: the sum stops at its most, and doesn't overflow.
TEST(CommandQueue, ASumHasAMost) {
	for (int i = 0; i < 5000; i++) {
		post(turn(1, 1'000'000));
	}
	checkTaken(turn(1, Queue::kMostAmount));
}

// Full: with a press between each two, 64 wait. The next is refused, and taken again once one has gone.
TEST(CommandQueue, WhenFullACommandIsRefusedUntilThereIsRoom) {
	for (uint32_t i = 0; i < Queue::kCapacity; i++) {
		CHECK(post(turn(1, 1), i));
	}
	CHECK_FALSE(post(turn(1, 9), 1000));
	checkTaken(turn(1, 1), 0);
	CHECK(post(turn(1, 9), 1000));
	for (uint32_t i = 1; i < Queue::kCapacity; i++) {
		checkTaken(turn(1, 1), i);
	}
	checkTaken(turn(1, 9), 1000);
}

// Another song: what was asked for on the last one is dropped, whether or not the bytes before it were read, and so is
// what was asked for then and posted only now (its place in the front panel's queue came late).
TEST(CommandQueue, ANewSongDropsWhatWasAskedForOnTheLast) {
	uint32_t const last = queue.song();
	post(turn(0, 3), 7);
	queue.newSong();
	CHECK(queue.post(turn(1, 3), last, 7));
	CHECK(queue.post(turn(1, 4), queue.song(), 7));
	checkTaken(turn(1, 4), 7);
	checkNothing(7);
}

// With nobody to take it a command is forgotten, not refused: nothing waits behind it, and nothing is done when someone
// does take commands later.
TEST(CommandQueue, WithNobodyTakingCommandsTheyAreForgotten) {
	post(turn(0, 3));
	queue.close();
	uint32_t const then = queue.song();
	CHECK(queue.post(turn(1, 3), then, 0));
	queue.open();
	checkNothing();
	CHECK(queue.post(turn(1, 3), then, 0));
	checkNothing();
	post(turn(2, 3));
	checkTaken(turn(2, 3));
}

// Of the bends that wait, only the latest counts: the center a release asks for is never lost behind an older value, nor
// a turn between them.
TEST(CommandQueue, OfTheBendsThatWaitTheLatestIsTaken) {
	post(Bend{9000});
	post(turn(1, 3));
	post(Bend{16320});
	post(Bend{Bend::kCenter});
	checkTaken(Bend{Bend::kCenter});
	checkTaken(turn(1, 3));
	checkNothing();
}

// A bend asked for on a song that has gone is given all the same, marked so, and at once: whether the strip is still held
// matters to the next song. A volume isn't.
TEST(CommandQueue, ABendIsGivenEvenOnceItsSongHasGone) {
	post(Bend{16320}, 7);
	post(turn(1, 3), 7);
	queue.newSong();
	auto const taken = queue.take(0);
	CHECK(taken.has_value());
	CHECK(Command{Bend{16320}} == taken->command);
	CHECK(taken->songIsGone);
	checkNothing(7);
}

// What the firmware's thread says is read whole: rows below and above, or none; more than 15 bits' worth is the most.
TEST(CommandQueue, WhatTheFirmwareSaysIsReadBack) {
	using command_path::Says;
	command_path::say({.rows = touch_strip_command::RowPlace{3, 200}});
	CHECK((command_path::says() == Says{.rows = touch_strip_command::RowPlace{3, 200}}));
	command_path::say({.rows = touch_strip_command::RowPlace{0, 0}});
	CHECK((command_path::says() == Says{.rows = touch_strip_command::RowPlace{0, 0}}));
	command_path::say({.rows = touch_strip_command::RowPlace{-1, 100'000}});
	CHECK((command_path::says() == Says{.rows = touch_strip_command::RowPlace{0, 0x7FFF}}));
	command_path::say({});
	CHECK((command_path::says() == Says{}));
}

// A track's volume and its pan are two knobs: their turns don't add up to one.
TEST(CommandQueue, AVolumeAndAPanAreTwoKnobs) {
	TurnParam const pan{.window = 0, .strip = 1, .param = Param::pan, .steps = 5};
	post(turn(1, 3));
	post(pan);
	checkTaken(turn(1, 3));
	checkTaken(pan);
}

// A hosted engine's control: its steps add up for one control of one track's engine, and not across controls, tracks or
// engines.
TEST(CommandQueue, AHostedControlsTurnsAddUpForTheSameControlTrackAndEngine) {
	using command_path::TurnHosted;
	post(TurnHosted{.track = 2, .engine = 1, .control = 3, .steps = 4});
	post(TurnHosted{.track = 2, .engine = 1, .control = 3, .steps = -1});
	post(TurnHosted{.track = 2, .engine = 1, .control = 4, .steps = 2});
	post(TurnHosted{.track = 1, .engine = 1, .control = 4, .steps = 2});
	post(TurnHosted{.track = 1, .engine = 2, .control = 4, .steps = 2});
	checkTaken(TurnHosted{.track = 2, .engine = 1, .control = 3, .steps = 3});
	checkTaken(TurnHosted{.track = 2, .engine = 1, .control = 4, .steps = 2});
	checkTaken(TurnHosted{.track = 1, .engine = 1, .control = 4, .steps = 2});
	checkTaken(TurnHosted{.track = 1, .engine = 2, .control = 4, .steps = 2});
	checkNothing();
}

// Selecting a track holds back what is played after it until it is taken; a knob's turn doesn't. Twice is two commands.
TEST(CommandQueue, SelectingATrackHoldsWhatFollowsUntilItIsTaken) {
	post(turn(1, 3));
	CHECK_FALSE(queue.holding(0));
	post(SelectTrack{.window = 0, .strip = 1});
	CHECK(queue.holding(0));
	post(SelectTrack{.window = 0, .strip = 1});
	checkTaken(turn(1, 3));
	checkTaken(SelectTrack{.window = 0, .strip = 1});
	CHECK(queue.holding(0));
	checkTaken(SelectTrack{.window = 0, .strip = 1});
	CHECK_FALSE(queue.holding(0));
}

// One dropped, its song gone or nobody there to do it any more, holds nothing back either.
TEST(CommandQueue, ADroppedSelectionHoldsNothing) {
	post(SelectTrack{.window = 0, .strip = 1});
	queue.newSong();
	checkNothing();
	CHECK_FALSE(queue.holding(0));
	post(SelectTrack{.window = 0, .strip = 1});
	queue.close();
	CHECK_FALSE(queue.holding(0));
	post(SelectTrack{.window = 0, .strip = 1});
	CHECK_FALSE(queue.holding(0));
}

// The firmware may take no commands for long: one that holds is given up on after half a second, and what follows goes on.
// It is never done, but one that is to hear of it does; one the firmware has begun holds until it is done.
TEST(CommandQueue, ACommandHoldsForHalfASecondAtMost) {
	using command_path::ScrollBy;
	using command_path::Scroll;
	post(SelectTrack{.window = 0, .strip = 1});
	CHECK(queue.holding(10));
	CHECK(queue.holding(10.4));
	CHECK_FALSE(queue.holding(10.6));
	checkNothing();
	post(ScrollBy{Scroll::screen, 1});
	CHECK(queue.holding(20)); // timed from its own
	CHECK_FALSE(queue.holding(20.6));
	auto const given = queue.take(0);
	CHECK(given.has_value());
	CHECK_TRUE(given->songIsGone);
	post(ScrollBy{Scroll::screen, 1});
	CHECK(queue.holding(30));
	CHECK_FALSE(queue.next(0)->songIsGone);
	CHECK(queue.holding(31));
	queue.done();
	CHECK_FALSE(queue.holding(31));
}

// One that can't be done just now is the next again, and holds meanwhile.
TEST(CommandQueue, ACommandNotDoneNowIsTheNextAgain) {
	using command_path::ScrollBy;
	using command_path::Scroll;
	post(ScrollBy{Scroll::bar, 1});
	CHECK(queue.next(0).has_value());
	queue.notNow();
	CHECK(queue.holding(1));
	checkTaken(ScrollBy{Scroll::bar, 1});
	CHECK_FALSE(queue.holding(1));
}

// Whether a track can be selected goes with the rows, and without any.
TEST(CommandQueue, TheFirmwareSaysWhetherATrackCanBeSelected) {
	using command_path::Says;
	Says const both{.rows = touch_strip_command::RowPlace{3, 0x7FFF}, .selects = true};
	command_path::say(both);
	CHECK(command_path::says() == both);
	command_path::say({.selects = true});
	CHECK((command_path::says() == Says{.selects = true}));
	command_path::say({});
}
