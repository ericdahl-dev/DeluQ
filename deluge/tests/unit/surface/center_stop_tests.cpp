// A pan knob's stop at the center (../firmware/mix_command.h, CenterStop): the Push 2's steps to knob positions, two every
// three steps, with 12 steps' rest where the knob reaches the center (Eric, 2026-12-24).
#include "CppUTest/TestHarness.h"
#include "mix_command.h"
#include <algorithm>
#include <cstdint>

using mix_command::CenterStop;
using Turn = CenterStop::Turn;

namespace {
/// Where a pan at this position is after the turn, as the parameter holds it: -64 to 64.
int32_t after(CenterStop& knob, int32_t at, int32_t steps) {
	Turn const turned = knob.turn(steps, at);
	return std::clamp<int32_t>(at + turned.first + turned.then, -64, 64);
}
} // namespace

TEST_GROUP(CenterStop){};

// From 4 left: 6 steps are 4 positions, the center. The next 12 do nothing; then 3 are 2 positions right.
TEST(CenterStop, AKnobTurnedOntoTheCenterRestsThereThenGoesOn) {
	CenterStop knob;
	CHECK_EQUAL(0, after(knob, -4, 6));
	CHECK_EQUAL(0, after(knob, 0, 11));
	CHECK_EQUAL(0, after(knob, 0, 1));
	CHECK_EQUAL(2, after(knob, 0, 3));
}

// The same from the other side.
TEST(CenterStop, ItRestsComingFromTheRightToo) {
	CenterStop knob;
	CHECK_EQUAL(0, after(knob, 4, -6));
	CHECK_EQUAL(0, after(knob, 0, -12));
	CHECK_EQUAL(-2, after(knob, 0, -3));
}

// Turned back from the center it leaves at once: only going on past it waits.
TEST(CenterStop, TurnedBackItLeavesAtOnce) {
	CenterStop knob;
	CHECK_EQUAL(0, after(knob, -4, 6));
	CHECK_EQUAL(-2, after(knob, 0, -3));
}

// A pan that is at the center to begin with moves at the first position's steps, either way.
TEST(CenterStop, FromTheCenterAKnobMovesAtOnce) {
	CenterStop right;
	CHECK_EQUAL(2, after(right, 0, 3));
	CenterStop left;
	CHECK_EQUAL(-2, after(left, 0, -3));
}

// A whole turn at once (the card was busy) crosses the center in two turns: up to it, and what is left after the rest. 30
// steps from 4 left: 6 to the center, 12 at rest, 12 more are 8 positions.
TEST(CenterStop, ATurnAcrossTheCenterIsTwo) {
	CenterStop knob;
	CHECK((Turn{4, 8} == knob.turn(30, -4)));
}

// However the steps are taken the knob ends in the same place: one by one, in fives, or all at once.
TEST(CenterStop, HoweverTheStepsAreTakenTheKnobEndsInTheSamePlace) {
	for (int32_t start : {-64, -20, -1, 0, 1, 33}) {
		for (int32_t steps : {-120, -30, 7, 45, 200}) {
			CenterStop whole;
			int32_t const expected = after(whole, start, steps);
			for (int32_t part : {1, 5}) {
				CenterStop knob;
				int32_t at = start;
				for (int32_t left = steps; left != 0;) {
					int32_t const now = std::clamp(left, -part, part);
					at = after(knob, at, now);
					left -= now;
				}
				CHECK_EQUAL(expected, at);
			}
		}
	}
}

// Moved by something else while it rests (a gold knob, undo), it isn't at the center any more, and has no rest left.
TEST(CenterStop, MovedBySomethingElseItRestsNoMore) {
	CenterStop knob;
	CHECK_EQUAL(0, after(knob, -4, 6));
	CHECK_EQUAL(12, after(knob, 10, 3));
}

// The ends hold, and no count of steps is too many.
TEST(CenterStop, TheEndsHold) {
	CenterStop knob;
	CHECK_EQUAL(64, after(knob, 60, 1 << 20));
	CHECK_EQUAL(-64, after(knob, 64, INT32_MIN));
	CHECK_EQUAL(64, after(knob, -64, INT32_MAX));
}
