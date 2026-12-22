// The real host clock's arithmetic (host_clock_scale.h): counts of a counter turned into the host clock's ticks
// (33,330,000 a second) without a division, and the choice of counter. Expected values are worked by hand (or, for the
// largest, with Python's exact integers), not recomputed the way the code does.
#include "CppUTest/TestHarness.h"
#include "host_clock_scale.h"
#include <cstdint>

using host_time::scale::apply;
using host_time::scale::between;
using host_time::scale::choose;
using host_time::scale::Source;

namespace {
constexpr uint64_t kTicksPerSecond = 33330000; // DELUGE_CLOCKS_PER
constexpr uint64_t kUnoQ = 19200000;           // the UNO Q's counter: "arch_timer: cp15 timer running at 19.20MHz (virt)"
} // namespace

TEST_GROUP(HostClockScale){};

// A second of the UNO Q's counter is a second of the host clock: 33,330,000 ticks, exactly.
TEST(HostClockScale, ASecondOfTheUnoQsCounterIsASecondOfTicks) {
	CHECK_EQUAL(kTicksPerSecond, apply(kUnoQ, between(kUnoQ, kTicksPerSecond)));
}

// Nothing counted is no time; a count is 1.736 ticks, rounded down.
TEST(HostClockScale, NoCountsAreNoTicksAndOneCountIsOneTick) {
	const auto scale = between(kUnoQ, kTicksPerSecond);
	CHECK_EQUAL(0, apply(0, scale));
	CHECK_EQUAL(1, apply(1, scale));
	CHECK_EQUAL(3, apply(2, scale)); // 3.47
}

// An hour (69,120,000,000 counts) and a year of 365 days (605,491,200,000,000) of the UNO Q's counter: 3,600 and
// 31,536,000 seconds of ticks, exactly.
TEST(HostClockScale, AnHourAndAYearOfTheUnoQsCounterAreExact) {
	const auto scale = between(kUnoQ, kTicksPerSecond);
	CHECK_EQUAL(119988000000ULL, apply(69120000000ULL, scale));
	CHECK_EQUAL(1051094880000000ULL, apply(605491200000000ULL, scale));
}

// At the far end of the range, 2^63 counts (15,000 years): 2^63 * 3,333 / 1,920 is 16,011,197,395,227,587,379.2; the
// multiplier is rounded up, so the result may be one over.
TEST(HostClockScale, TwoToTheSixtyThreeCountsAreWithinATick) {
	const uint64_t ticks = apply(uint64_t{1} << 63, between(kUnoQ, kTicksPerSecond));
	CHECK(ticks == 16011197395227587379ULL || ticks == 16011197395227587380ULL);
}

// Other counters' rates: a second of each is a second of ticks. 24 MHz and 54 MHz are common generic timer rates; a
// nanosecond count (the monotonic clock, at 1 GHz) is the fallback's.
TEST(HostClockScale, ASecondOfOtherCountersIsASecondOfTicks) {
	for (uint64_t hz : {24000000ULL, 54000000ULL, 1000000000ULL, 1000000ULL, 33330000ULL}) {
		CHECK_EQUAL(kTicksPerSecond, apply(hz, between(hz, kTicksPerSecond)));
	}
}

// The monotonic clock in nanoseconds, as the clock it falls back to counts: 100 microseconds are 3,333 ticks exactly
// (the old conversion's 3,333 every 100 microseconds), a nanosecond none, and a day 2,879,712,000,000.
TEST(HostClockScale, NanosecondsConvertAsTheOldConversionDid) {
	const auto scale = between(1000000000, kTicksPerSecond);
	CHECK_EQUAL(3333, apply(100000, scale));
	CHECK_EQUAL(0, apply(1, scale));
	CHECK_EQUAL(33, apply(1000, scale)); // 33.33
	CHECK_EQUAL(2879712000000ULL, apply(86400000000000ULL, scale));
}

// The clock never goes back: across each power of two's boundary from 4 to 2^62, where the 128-bit product carries from
// one 32-bit part to the next, the ticks of each count are no fewer than those of the count before, and at most two
// more (1.736 a count).
TEST(HostClockScale, TicksNeverGoBackAcrossTheProductsCarries) {
	const auto scale = between(kUnoQ, kTicksPerSecond);
	for (unsigned power = 2; power <= 62; power++) {
		const uint64_t boundary = uint64_t{1} << power;
		uint64_t before = apply(boundary - 3, scale);
		for (uint64_t counts = boundary - 2; counts != boundary + 3; counts++) {
			const uint64_t ticks = apply(counts, scale);
			CHECK(ticks >= before);
			CHECK(ticks - before <= 2);
			before = ticks;
		}
	}
}

// The counter is read when it can be and counts as fast as it says: the UNO Q's, timed at 19,190,000 a second over
// start-up's few milliseconds.
TEST(HostClockScale, TheCounterIsReadWhenItCountsAsFastAsItSays) {
	CHECK(choose(true, kUnoQ, 19190000) == Source::counter);
	CHECK(choose(true, kUnoQ, 19390000) == Source::counter); // 0.99% fast
}

// The fallback: the monotonic clock, when the counter can't be read (SIGILL), says no rate (CNTFRQ left 0), or counts at
// another rate than it says (more than 1% off).
TEST(HostClockScale, TheMonotonicClockIsReadWhenTheCounterCantBeTrusted) {
	CHECK(choose(false, kUnoQ, kUnoQ) == Source::monotonic);
	CHECK(choose(true, 0, kUnoQ) == Source::monotonic);
	CHECK(choose(true, kUnoQ, 24000000) == Source::monotonic);
	CHECK(choose(true, kUnoQ, 19000000) == Source::monotonic); // 1.04% slow
	CHECK(choose(true, kUnoQ, 0) == Source::monotonic);
}
