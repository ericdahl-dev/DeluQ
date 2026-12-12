// The host's time on the stepped host clock (host_time.h): the timers' counters the firmware reads, and interrupt
// dispatch, through the firmware's own interfaces. Built into InstrumentTests, whose instrument profile runs on the
// stepped host clock.
#include "CppUTest/TestHarness.h"
#include "definitions.h"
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

// A handler which arms the timer again, as midiAndGateTimerGoneOff() does for what's still to come, is called again
// once the host clock passes the new due time.
TEST(HostTime, TheMidiGateTimerCanBeReArmedFromItsHandler) {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiGateTimerInterrupt, 5);
	armMidiGateTimer(100);
	rearmWith = 50;
	host_time::step(ticksOf(100, 64));
	CHECK_EQUAL(1, handlerCalls);
	host_time::step(ticksOf(49, 64));
	CHECK_EQUAL(1, handlerCalls);
	host_time::step(ticksOf(1, 64));
	CHECK_EQUAL(2, handlerCalls);
}

// An interrupt timer whose interrupt isn't enabled counts on through its compare match: it reads TGRA, flagged, for
// one count, then clears to 0 and counts up again, a period of TGRA + 1 counts.
TEST(HostTime, AnInterruptTimerReadsItsMatchForOneCountThenClears) {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiGateTimerInterrupt, 5);
	*TGRA[TIMER_MIDI_GATE_OUTPUT] = 100;
	enableTimer(TIMER_MIDI_GATE_OUTPUT);
	host_time::step(ticksOf(100, 64));
	CHECK_EQUAL(100, *TCNT[TIMER_MIDI_GATE_OUTPUT]);
	CHECK((*TSR[TIMER_MIDI_GATE_OUTPUT] & 0x01) != 0);
	host_time::step(ticksOf(1, 64));
	CHECK_EQUAL(0, *TCNT[TIMER_MIDI_GATE_OUTPUT]);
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
