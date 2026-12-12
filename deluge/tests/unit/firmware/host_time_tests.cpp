// The host's time on the stepped host clock (host_time.h): the timers' counters the firmware reads, and interrupt
// dispatch, through the firmware's own interfaces. Built into InstrumentTests, whose instrument profile runs on the
// stepped host clock.
#include "CppUTest/TestHarness.h"
#include "definitions.h"
#include "host_time.h"
#include "timers_interrupts/timers_interrupts.h"
#include "util/cfunctions.h"
extern "C" {
#include "deluge/drivers/mtu/mtu.h"
}

namespace {
// The Deluge's peripheral clock ticks (P0) in a count of a timer prescaled by this much.
constexpr uint64_t ticksOf(uint64_t counts, uint64_t prescale) {
	return counts * prescale;
}
} // namespace

TEST_GROUP(HostTime) {
	void teardown() override { host_time::reset(); }
};

// The slow system timer, set up as main.c does, counts with the host clock: delayMS(10) waits for it to count
// msToSlowTimerCount(10), 330, which it does once the clock has run 330 of its prescaled ticks.
TEST(HostTime, TheSlowTimerCountsWithTheHostClock) {
	setupRunningClock(TIMER_SYSTEM_SLOW, 1024);
	const uint16_t start = *TCNT[TIMER_SYSTEM_SLOW];
	host_time::step(ticksOf(330, 1024));
	CHECK_EQUAL(330, (uint16_t)(*TCNT[TIMER_SYSTEM_SLOW] - start));
	CHECK_EQUAL(330u, msToSlowTimerCount(10));
}
