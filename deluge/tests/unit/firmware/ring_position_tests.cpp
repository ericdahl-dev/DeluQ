// The codec's place in the TX ring as the engine sees it (ring_position.h), on times written out here. Built into
// InstrumentTests with the other host layer tests.
#include "CppUTest/TestHarness.h"
#include "ring_position.h"

namespace {
constexpr uint64_t us(double microseconds) {
	return (uint64_t)(microseconds * 33.33); // the host clock's ticks
}
} // namespace

TEST_GROUP(RingPosition) { host_audio::RingPosition position; };

// Periods at a card's usual times (745 us five times, then 620, as measured on the UNO Q): the engine sees each move
// at once, round the ring and back to its start.
TEST(RingPosition, PeriodsAtTheCardsPaceAreSeenAtOnce) {
	uint64_t now = us(1000);
	CHECK_EQUAL(0u, position.shown(now));
	uint32_t const expected[] = {32, 64, 96, 0, 32, 64, 96};
	double const gaps[] = {745, 745, 745, 745, 745, 620, 745};
	for (int i = 0; i < 7; i++) {
		now += us(gaps[i]);
		position.moved(expected[i], now);
		CHECK_EQUAL(expected[i], position.shown(now));
		CHECK_EQUAL(expected[i], position.taken());
	}
}

// A cull's periods as recorded on the board: nothing for 2.4 ms, then three within 15 us. The engine sees the first at
// once and each of the others half a period (363 us) after the one before.
TEST(RingPosition, PeriodsThatComeTogetherAreSeenHalfAPeriodApart) {
	position.moved(32, us(10000));
	uint64_t const back = us(12406);
	position.moved(64, back);
	position.moved(96, back + us(9));
	position.moved(0, back + us(14));
	CHECK_EQUAL(0u, position.taken()); // the player's own place is not held back
	CHECK_EQUAL(64u, position.shown(back + us(14)));
	CHECK_EQUAL(64u, position.shown(back + us(350)));
	CHECK_EQUAL(96u, position.shown(back + us(370)));
	CHECK_EQUAL(96u, position.shown(back + us(715)));
	CHECK_EQUAL(0u, position.shown(back + us(735)));
}

// Never past what the player has taken, and never backwards, whatever the times: the engine renders up to a ring's
// length past the place it sees. Moves 1 us to 3 ms apart, looked at every 50 us.
TEST(RingPosition, ItNeverPassesThePlayerNorGoesBack) {
	uint64_t now = us(1000);
	uint64_t taken = 0;
	uint64_t seen = 0;
	uint32_t random = 1;
	for (int i = 0; i < 20000; i++) {
		random = random * 1664525 + 1013904223;
		uint32_t const kind = random >> 30;
		double const gap = kind == 0 ? 1 + (random >> 8) % 20 : kind == 1 ? 1000 + (random >> 8) % 2000 : 726;
		for (double t = 0; t < gap; t += 50) {
			uint32_t const shown = position.shown(now + us(t));
			uint32_t const on = (shown - (uint32_t)seen) % 128; // seen on by this much, if it went on
			CHECK(seen + on <= taken);
			seen += on;
		}
		now += us(gap);
		taken += 32;
		position.moved((uint32_t)(taken % 128), now);
		// The engine can't be told of a move more than a ring's length ago: it would look like none.
		CHECK(taken - seen <= 128);
	}
}

// Any time without periods (a card unplugged and back, a stop) leaves nothing held back.
TEST(RingPosition, AfterAPauseTheNextPeriodIsSeenAtOnce) {
	for (uint32_t i = 1; i <= 4; i++) {
		position.moved(i * 32 % 128, us(1000 + i));
	}
	position.moved(32, us(9e6));
	CHECK_EQUAL(32u, position.shown(us(9e6)));
}

// Settled (the player has stopped): nothing is held back any more.
TEST(RingPosition, SettledTheEngineSeesThePlayersOwnPlace) {
	position.moved(32, us(1000));
	position.moved(64, us(1001));
	position.moved(96, us(1002));
	CHECK_EQUAL(32u, position.shown(us(1003)));
	position.settle();
	CHECK_EQUAL(96u, position.shown(us(1003)));
}
