// The host's time on the stepped host clock (host_time.h): the timers' counters the firmware reads, and interrupt
// dispatch, through the firmware's own interfaces. Built into InstrumentTests, whose instrument profile runs on the
// stepped host clock.
#include "CppUTest/TestHarness.h"
#include "definitions.h"
#include "host_clock_adapter.h"
#include "host_time.h"
#include "OSLikeStuff/scheduler_api.h"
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

// The MIDI and gate output timer's interrupt, as main.c's handler takes it: stop the timer, disable its interrupt and
// clear its compare match, then what midiAndGateTimerGoneOff() would do: here, count the call and re-arm if asked.
int handlerCalls = 0;
uint16_t rearmWith = 0;
void armMidiGateTimer(uint16_t counts) {
	// As the audio engine arms it (armMidiGateOutputTimer()).
	disableTimer(TIMER_MIDI_GATE_OUTPUT);
	*TCNT[TIMER_MIDI_GATE_OUTPUT] = 0;
	*TGRA[TIMER_MIDI_GATE_OUTPUT] = counts;
	timerClearCompareMatchTGRA(TIMER_MIDI_GATE_OUTPUT);
	R_INTC_Enable(INTC_ID_TGIA[TIMER_MIDI_GATE_OUTPUT]);
	enableTimer(TIMER_MIDI_GATE_OUTPUT);
}
void midiGateTimerInterrupt(uint32_t /*intSense*/) {
	disableTimer(TIMER_MIDI_GATE_OUTPUT);
	R_INTC_Disable(INTC_ID_TGIA[TIMER_MIDI_GATE_OUTPUT]);
	timerClearCompareMatchTGRA(TIMER_MIDI_GATE_OUTPUT);
	handlerCalls++;
	if (rearmWith != 0) {
		armMidiGateTimer(rearmWith);
		rearmWith = 0;
	}
}
} // namespace

TEST_GROUP(HostTime) {
	void setup() override {
		host_time::reset();
		handlerCalls = 0;
		rearmWith = 0;
	}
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

// Its counter wraps at 16 bits, as delayMS() expects of it: 100 counts on from 65500 read 100 on from there.
TEST(HostTime, TheSlowTimerWrapsAt16Bits) {
	setupRunningClock(TIMER_SYSTEM_SLOW, 1024);
	host_time::step(ticksOf(65500, 1024));
	const uint16_t start = *TCNT[TIMER_SYSTEM_SLOW];
	CHECK_EQUAL(65500, start);
	host_time::step(ticksOf(100, 1024));
	CHECK_EQUAL(64, *TCNT[TIMER_SYSTEM_SLOW]);
	CHECK_EQUAL(100, (uint16_t)(*TCNT[TIMER_SYSTEM_SLOW] - start));
}

// The MIDI and gate output timer, set up as main.c does and armed as the audio engine arms it, calls its handler once
// the host clock passes its due time, and only once.
TEST(HostTime, TheMidiGateTimerCallsItsHandlerOnceWhenDue) {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiGateTimerInterrupt, 5);
	armMidiGateTimer(100);
	host_time::step(ticksOf(99, 64));
	CHECK_EQUAL(0, handlerCalls);
	host_time::step(ticksOf(2, 64));
	CHECK_EQUAL(1, handlerCalls);
	host_time::step(ticksOf(1000, 64));
	CHECK_EQUAL(1, handlerCalls);
}

// The MTU2's compare match comes at the last state in which TCNT and TGRA match: as the count after TGRA clears TCNT
// to 0. So a timer armed at 0 with TGRA 100 reads 100 for one count with nothing flagged, and interrupts on the 101st
// count, a count of the host clock later, not on the 100th.
TEST(HostTime, TheMidiGateTimerInterruptsOnTheCountAfterItReadsTGRA) {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiGateTimerInterrupt, 5);
	armMidiGateTimer(100);
	host_time::step(ticksOf(100, 64));
	CHECK_EQUAL(100, *TCNT[TIMER_MIDI_GATE_OUTPUT]);
	CHECK_EQUAL(0, handlerCalls);
	host_time::step(ticksOf(1, 64) - 1);
	CHECK_EQUAL(0, handlerCalls);
	host_time::step(1);
	CHECK_EQUAL(1, handlerCalls);
}

// A handler which arms the timer again, as midiAndGateTimerGoneOff() does for what's still to come, is called again
// once the host clock passes the new due time: TGRA 50 interrupts 51 counts on.
TEST(HostTime, TheMidiGateTimerCanBeReArmedFromItsHandler) {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiGateTimerInterrupt, 5);
	armMidiGateTimer(100);
	rearmWith = 50;
	host_time::step(ticksOf(101, 64));
	CHECK_EQUAL(1, handlerCalls);
	host_time::step(ticksOf(50, 64));
	CHECK_EQUAL(1, handlerCalls);
	host_time::step(ticksOf(1, 64));
	CHECK_EQUAL(2, handlerCalls);
}

// Armed with TCNT already past TGRA, as a late re-arm can leave it, the timer counts up through 16 bits' wrap and on to
// TGRA before it matches: from 200 with TGRA 100, 65,436 counts read TGRA (65,336 to wrap to 0, then 100) and the
// 65,437th is the compare match.
TEST(HostTime, AnInterruptTimerArmedPastItsMatchInterruptsAfterTheWrap) {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiGateTimerInterrupt, 5);
	armMidiGateTimer(100);
	*TCNT[TIMER_MIDI_GATE_OUTPUT] = 200;
	host_time::step(ticksOf(65436, 64));
	CHECK_EQUAL(100, *TCNT[TIMER_MIDI_GATE_OUTPUT]);
	CHECK_EQUAL(0, handlerCalls);
	host_time::step(ticksOf(1, 64));
	CHECK_EQUAL(1, handlerCalls);
}

// A backlog of several periods at once, as after a stall, flags one compare match and calls the handler once, the
// count landing where the periods leave it: 250 counts from 0 at TGRA 100 are 101 to the match, 101 more to the next,
// and 48 on.
TEST(HostTime, ABacklogOfSeveralPeriodsCallsTheHandlerOnce) {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiGateTimerInterrupt, 5);
	armMidiGateTimer(100);
	host_time::step(ticksOf(250, 64));
	CHECK_EQUAL(48, *TCNT[TIMER_MIDI_GATE_OUTPUT]);
	CHECK_EQUAL(1, handlerCalls);
}

// An interrupt timer whose interrupt isn't enabled counts on through its compare match: it reads TGRA, not yet
// flagged, for one count, then the compare match flags it as it clears to 0, and it counts up again, a period of
// TGRA + 1 counts.
TEST(HostTime, AnInterruptTimerReadsItsMatchForOneCountThenClearsFlagged) {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiGateTimerInterrupt, 5);
	*TGRA[TIMER_MIDI_GATE_OUTPUT] = 100;
	enableTimer(TIMER_MIDI_GATE_OUTPUT);
	host_time::step(ticksOf(100, 64));
	CHECK_EQUAL(100, *TCNT[TIMER_MIDI_GATE_OUTPUT]);
	CHECK((*TSR[TIMER_MIDI_GATE_OUTPUT] & 0x01) == 0);
	host_time::step(ticksOf(1, 64));
	CHECK_EQUAL(0, *TCNT[TIMER_MIDI_GATE_OUTPUT]);
	CHECK((*TSR[TIMER_MIDI_GATE_OUTPUT] & 0x01) != 0);
	host_time::step(ticksOf(100, 64));
	CHECK_EQUAL(100, *TCNT[TIMER_MIDI_GATE_OUTPUT]);
	CHECK_EQUAL(0, handlerCalls);
}

// The scheduler's clock, which the audio engine and the MIDI output time things by, is the host clock.
TEST(HostTime, TheSystemTicksAreTheHostClock) {
	host_time::step(123456);
	CHECK_EQUAL(123456u, getSystemTicks());
	DOUBLES_EQUAL(123456.0 / 33330000, getSystemTime(), 1e-9);
}

// The real host clock's publisher catches up in steps (host_clock_real.cpp, ADR 0003): from the host clock time it last
// published to the one it's at, the next to publish. While no running clock runs (a step of 0), the host clock at once.
TEST(HostTime, WithNoRunningClockThePublisherPublishesTheHostClockAtOnce) {
	CHECK_EQUAL(5000000u, host_time::adapter::nextPublished(1000, 5000000, 0));
}

// After a 6 ms hold-off (199,980 ticks) with main.c's three running clocks, it catches up in 28 publishes: the slow
// counter moves at most 7 counts each time (7,168 ticks), so delayMS()'s window of 8 can't be skipped, and the fast and
// superfast counters read 16 and 1,024 times the slow one's count, as they do in real time, until the last publish,
// the host clock itself.
TEST(HostTime, AfterAHoldOffThePublisherCatchesUpAtMost7SlowCountsAtATime) {
	setupRunningClock(TIMER_SYSTEM_SLOW, 1024);
	setupRunningClock(TIMER_SYSTEM_FAST, 64);
	setupRunningClock(TIMER_SYSTEM_SUPERFAST, 1);
	const uint64_t step = host_time::adapter::largestPublishingStep();
	CHECK_EQUAL(7168u, step);
	uint64_t published = 0;
	int publishes = 0;
	while (published != 199980) {
		const uint16_t slowBefore = *TCNT[TIMER_SYSTEM_SLOW];
		published = host_time::adapter::nextPublished(published, 199980, step);
		host_time::adapter::publishRunningClocks(published);
		publishes++;
		const uint16_t slow = *TCNT[TIMER_SYSTEM_SLOW];
		CHECK((uint16_t)(slow - slowBefore) <= 7);
		if (published != 199980) {
			CHECK_EQUAL((uint16_t)(16 * slow), *TCNT[TIMER_SYSTEM_FAST]);
			CHECK_EQUAL((uint16_t)(1024 * slow), *TCNT[TIMER_SYSTEM_SUPERFAST]);
		}
		CHECK(publishes <= 28);
	}
	CHECK_EQUAL(28, publishes);
	CHECK_EQUAL(195, *TCNT[TIMER_SYSTEM_SLOW]);
	CHECK_EQUAL(3124, *TCNT[TIMER_SYSTEM_FAST]);
	CHECK_EQUAL(3372, *TCNT[TIMER_SYSTEM_SUPERFAST]);
}

// A backlog of a step or less it publishes whole: it doesn't overshoot the host clock.
TEST(HostTime, ABacklogOfAStepOrLessIsPublishedWhole) {
	CHECK_EQUAL(6000u, host_time::adapter::nextPublished(1000, 6000, 7168));
	CHECK_EQUAL(8168u, host_time::adapter::nextPublished(1000, 8168, 7168));
}

// A running clock started after the host clock time published reads 0 then: the publisher can be that far behind
// start-up.
TEST(HostTime, ARunningClockStartedAfterThePublishedTimeReads0) {
	host_time::step(100000);
	setupRunningClock(TIMER_SYSTEM_SLOW, 1024);
	host_time::adapter::publishRunningClocks(50000);
	CHECK_EQUAL(0, *TCNT[TIMER_SYSTEM_SLOW]);
}

// After a stall of whole slow-counter wraps (65,536 counts of 1,024 ticks, ~2 s each), it first skips them, which
// changes no counter (every running clock's prescaler divides the slow one's), then steps: 3 wraps and 100,000 ticks
// behind, it publishes 3 wraps and one step on.
TEST(HostTime, AfterAStallOfWholeWrapsThePublisherSkipsThemThenSteps) {
	CHECK_EQUAL(3 * 67108864ULL + 7168, host_time::adapter::nextPublished(0, 3 * 67108864ULL + 100000, 7168));
	CHECK_EQUAL(500 + 3 * 67108864ULL + 7168,
	            host_time::adapter::nextPublished(500, 500 + 3 * 67108864ULL + 100000, 7168));
}
