// The Push 2's touch strip, pure (touch_strip.h): the strip's touch and position in, with the firmware's view and row
// place; rows to scroll, a bend and the strip's sysex out.
//
// Sources for the expected values: Ableton's "Push 2 MIDI and Display Interface Manual" ("the Push 2 doc"), "2.10 Touch
// Strip": the position is 14-bit pitch bend, 0 at the bottom, 8192 the center, 16320 the top (only 8 bits are used:
// the low 6 are always zero). An eighth of the strip is 16384 / 8 = 2048.
#include "CppUTest/TestHarness.h"
#include "touch_strip.h"

using surface::TouchStrip;
using RowPlace = touch_strip_command::RowPlace;

namespace {
using Bytes = std::vector<uint8_t>;
constexpr int kBottom = 0;
constexpr int kCenter = 8192;
constexpr int kTop = 16320;
} // namespace

TEST_GROUP(TouchStripSwipe) {
	TouchStrip strip;
	void setup() override { strip.start(false); }
	/// The rows a finger put down at from and moved to each of to asks for, in all.
	int swipe(int from, std::initializer_list<int> to) {
		int rows = strip.touched(true).rows + strip.moved(from).rows;
		for (int p : to) {
			rows += strip.moved(p).rows;
		}
		return rows;
	}
};

// Outside Note view, one eighth of the strip moved up is one row up; less than an eighth is none.
TEST(TouchStripSwipe, AnEighthUpIsOneRowUpAndLessIsNone) {
	strip.touched(true);
	CHECK_EQUAL(0, strip.moved(kCenter).rows);
	CHECK_EQUAL(0, strip.moved(kCenter + 2047).rows);
	CHECK_EQUAL(1, strip.moved(kCenter + 2048).rows);
}

// Down is rows down. From the top to the bottom is 16320, seven whole eighths and part of one: 7 rows.
TEST(TouchStripSwipe, ASwipeDownTheWholeStripIsSevenRowsDown) {
	CHECK_EQUAL(-7, swipe(kTop, {12000, 8000, 4000, kBottom}));
}

// A swipe back the way it came scrolls back: the part of an eighth carried counts, so up an eighth and a half, then
// down one eighth, is 1 up and then nothing (the half was carried), then down another half is 1 down.
TEST(TouchStripSwipe, AReversalCountsFromWhereTheLastRowWas) {
	strip.touched(true);
	strip.moved(4096);
	CHECK_EQUAL(1, strip.moved(4096 + 3072).rows);
	CHECK_EQUAL(0, strip.moved(4096 + 1024).rows);
	CHECK_EQUAL(-1, strip.moved(4096 - 1024).rows);
}

// Lifting the finger and putting it down elsewhere never jumps: the new touch's first position is where its swipe
// starts. Down at the bottom, up an eighth (1 row), lifted, down again at the top: nothing; then down an eighth: 1 down.
TEST(TouchStripSwipe, LiftingAndTouchingAgainElsewhereDoesNotJump) {
	CHECK_EQUAL(1, swipe(kBottom, {2048}));
	strip.touched(false);
	CHECK_EQUAL(0, swipe(kTop, {}));
	CHECK_EQUAL(-1, strip.moved(kTop - 2048).rows);
}

// With the default mode's return to the center, the Push 2 sends positions after the finger lifts (Push 2 doc, "Do
// Autoreturn"); and a position may come before a touch. Neither scrolls.
TEST(TouchStripSwipe, PositionsWhileTheStripIsNotTouchedScrollNothing) {
	CHECK_EQUAL(0, strip.moved(kBottom).rows);
	CHECK_EQUAL(0, strip.moved(kTop).rows);
	strip.touched(true);
	strip.moved(kBottom);
	strip.touched(false);
	CHECK_EQUAL(0, strip.moved(kTop).rows);
}

// The strip's own limits are the swipe's: the clip's row limits are the firmware's, which says where the view is
// (place()). A swipe asks for no more rows than the view has that way, so the Y encoder's turn is never refused whole
// at the edge (InstrumentClipView::scrollVertical_limit() refuses a turn that goes past it). With 2 rows above, three
// eighths up are 2 rows; once at the top, a swipe back down scrolls at the first eighth.
TEST(TouchStripSwipe, ASwipeStopsAtTheLastRowAndComesBackAtOnce) {
	strip.place(RowPlace{5, 2});
	CHECK_EQUAL(2, swipe(kBottom, {6144}));
	CHECK_EQUAL(-1, strip.moved(6144 - 2048).rows);
}

// Down the same: with 1 row below, a swipe down the whole strip is 1 row.
TEST(TouchStripSwipe, ASwipeDownStopsAtTheFirstRow) {
	strip.place(RowPlace{1, 9});
	CHECK_EQUAL(-1, swipe(kTop, {kBottom}));
}

// Where the firmware hasn't said (a view with no rows to place), the swipe asks for every row, as the knob would.
TEST(TouchStripSwipe, WithNoPlaceKnownEveryRowIsAskedFor) {
	strip.place(std::nullopt);
	CHECK_EQUAL(7, swipe(kBottom, {kTop}));
}

TEST_GROUP(TouchStripBend) {
	TouchStrip strip;
	void setup() override { strip.start(true); }
};

// In Note view the strip is a pitch bend: where the finger is, as the Push 2 sends it, and no rows.
TEST(TouchStripBend, InNoteViewThePositionIsTheBend) {
	strip.touched(true);
	auto const top = strip.moved(kTop);
	CHECK_EQUAL(0, top.rows);
	CHECK(top.bend == kTop);
	CHECK(strip.moved(4096).bend == 4096);
}

// Lifting the finger springs the bend back to the center, whatever the Push 2 sends after.
TEST(TouchStripBend, ReleasingTheStripCentersTheBend) {
	strip.touched(true);
	strip.moved(kTop);
	CHECK(strip.touched(false).bend == kCenter);
	CHECK_FALSE(strip.moved(12000).bend.has_value());
}

// A touch with no move bends nothing yet, and its release still centers (the Push 2 may have sent a position first).
TEST(TouchStripBend, ATouchAloneBendsNothing) {
	CHECK_FALSE(strip.touched(true).bend.has_value());
}

TEST_GROUP(TouchStripViewChange) {
	TouchStrip strip;
};

// Leaving Note view with the bend held centers it (else the sound stays bent), and the finger still down then scrolls
// nothing: it counts again once lifted and put down.
TEST(TouchStripViewChange, LeavingNoteViewMidBendCentersItAndTheHeldFingerScrollsNothing) {
	strip.start(true);
	strip.touched(true);
	strip.moved(kTop);
	CHECK(strip.view(false).bend == kCenter);
	CHECK_EQUAL(0, strip.moved(kBottom).rows);
	CHECK_EQUAL(0, strip.moved(kTop).rows);
	strip.touched(false);
	strip.touched(true);
	strip.moved(kBottom);
	CHECK_EQUAL(1, strip.moved(2048).rows);
}

// Entering Note view mid-swipe carries nothing over: the held finger bends nothing, and its release asks for no bend
// (none was given).
TEST(TouchStripViewChange, EnteringNoteViewMidSwipeCarriesNothingOver) {
	strip.start(false);
	strip.touched(true);
	strip.moved(kBottom);
	CHECK_FALSE(strip.view(true).bend.has_value());
	CHECK_FALSE(strip.moved(kTop).bend.has_value());
	CHECK_FALSE(strip.touched(false).bend.has_value());
	strip.touched(true);
	CHECK(strip.moved(kTop).bend == kTop);
}

TEST_GROUP(TouchStripLeds) {
	TouchStrip strip;
	/// Set Touch Strip LEDs with one LED lit full (color index 7) and the rest off, as the Push 2 doc packs them: byte k
	/// holds LED 2k in bits 0-2 and LED 2k + 1 in bits 3-5.
	static Bytes point(int led) {
		Bytes bytes{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x19};
		for (int k = 0; k < 16; k++) {
			bytes.push_back(uint8_t((2 * k == led ? 7 : 0) | (2 * k + 1 == led ? 7 << 3 : 0)));
		}
		bytes.push_back(0xF7);
		return bytes;
	}
	static Bytes config(uint8_t flags) { return {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x17, flags, 0xF7}; }
};

// The Push 2 doc's own example of Set Touch Strip LEDs: "F0 00 21 1D 01 01 19 27 24 27 24 27 24 27 24 27 24 27 24 27 24
// 27 4 F7" sets each fourth LED to full brightness (7), the others half lit (4).
TEST(TouchStripLeds, TheLedsArePackedAsInThePush2DocsExample) {
	std::array<uint8_t, TouchStrip::kLeds> leds{};
	for (int i = 0; i < TouchStrip::kLeds; i++) {
		leds[i] = i % 4 == 0 ? 7 : 4;
	}
	CHECK((TouchStrip::ledsSysex(leds) == Bytes{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x19, 0x27, 0x24, 0x27, 0x24, 0x27,
	                                           0x24, 0x27, 0x24, 0x27, 0x24, 0x27, 0x24, 0x27, 0x24, 0x27, 0x04, 0xF7}));
}

// Note view: the strip's default mode (Push 2 doc, Touch Strip Configuration, 0x68: the Push 2 lights a point, returns
// to the center, sends pitch bend), its own bend display. Elsewhere: the host lights the LEDs by sysex, pitch bend sent
// (the doc's example 0x03), and the LEDs dark until the firmware says where the view is.
TEST(TouchStripLeds, StartSetsTheStripsModeForTheView) {
	CHECK((strip.start(true).sysex == std::vector<Bytes>{config(0x68)}));
	CHECK((strip.start(false).sysex == std::vector<Bytes>{config(0x03), point(-1)}));
}

// Outside Note view one lit LED shows where the view is among its rows, bottom to top: none below is LED 0, none above
// LED 30, as many below as above LED 15. Sent only when it changes.
TEST(TouchStripLeds, OneLitLedShowsWhereTheViewIsAmongItsRows) {
	strip.start(false);
	CHECK((strip.place(RowPlace{0, 20}).sysex == std::vector<Bytes>{point(0)}));
	CHECK((strip.place(RowPlace{20, 0}).sysex == std::vector<Bytes>{point(30)}));
	CHECK((strip.place(RowPlace{10, 10}).sysex == std::vector<Bytes>{point(15)}));
	CHECK(strip.place(RowPlace{10, 10}).sysex.empty());
	CHECK((strip.place(std::nullopt).sysex == std::vector<Bytes>{point(-1)}));
}

// The point follows a swipe at once, before the firmware says where the view went: 30 rows, 15 below, up 1 is 16 of
// 30 below, LED 16.
TEST(TouchStripLeds, ThePointFollowsASwipe) {
	strip.start(false);
	strip.place(RowPlace{15, 15});
	strip.touched(true);
	strip.moved(kBottom);
	CHECK((strip.moved(2048).sysex == std::vector<Bytes>{point(16)}));
}

// In Note view the Push 2 lights the strip itself: a place sends nothing.
TEST(TouchStripLeds, InNoteViewThePlaceSendsNothing) {
	strip.start(true);
	CHECK(strip.place(RowPlace{3, 4}).sysex.empty());
}

// Into and out of Note view, the strip's mode follows, and out of it the point where the view is.
TEST(TouchStripLeds, AViewChangeSetsTheModeAndOutOfNoteViewThePoint) {
	strip.start(true);
	strip.place(RowPlace{0, 8});
	CHECK((strip.view(false).sysex == std::vector<Bytes>{config(0x03), point(0)}));
	CHECK((strip.view(true).sysex == std::vector<Bytes>{config(0x68)}));
}

// At a clean exit, the strip's default mode back, for whatever uses the Push 2 next, and a held bend centered.
TEST(TouchStripLeds, StopPutsTheDefaultModeBackAndCentersAHeldBend) {
	strip.start(true);
	strip.touched(true);
	strip.moved(kTop);
	auto const out = strip.stop();
	CHECK((out.sysex == std::vector<Bytes>{config(0x68)}));
	CHECK(out.bend == kCenter);
}
