// The first late moment since the start (late_moment.h): what the status line's 300 s can't say, when it was and what the
// engine's thread was at. First the watch by itself, given calls of the audio routine worked out by hand; then a DeluQ
// instance whose audio routine is held up on purpose, and what it logs.
#include "CppUTest/TestHarness.h"
#include "deluq_instance.h"
#include "host_audio.h"
#include "host_main.h"
#include "late_moment.h"
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {
late_moment::Usage usage; ///< What the thread has used by now, as the kernel would say
int usageReads = 0;
late_moment::Usage readUsage() {
	usageReads++;
	return usage;
}
} // namespace

TEST_GROUP(LateMoment) {
	late_moment::Watch watch{&readUsage};
	double now = 100;
	uint64_t frames = 4410;
	uint64_t late = 7; // from before
	int noticed = 0;
	void setup() override {
		usage = {.pageFaults = 40, .fromStorage = 2, .preempted = 9};
		usageReads = 0;
		watch.start(late, frames);
	}
	/// A gap, then a call, in seconds: the thread on the CPU for all of the call but offCpu.
	void call(double gap, double took, double offCpu = 0) {
		now += gap + took;
		frames += uint64_t((gap + took) * 44100 + 0.5);
		noticed += watch.called({.end = now,
		                         .gap = gap,
		                         .took = took,
		                         .onCpu = took - offCpu,
		                         .framesTaken = frames,
		                         .latePeriods = late});
	}
	void usualCalls(int count) {
		for (int i = 0; i < count; i++) {
			call(0.0002, 0.0001);
		}
	}
};

// The call that held the engine up, the thread off the CPU for most of it: how long, after what gap, on the CPU for how
// long, and what the thread met with.
TEST(LateMoment, TheCallThatHeldTheEngineUpIsKept) {
	usualCalls(100);
	CHECK_EQUAL(0, noticed);
	late += 5;
	usage = {.pageFaults = 43, .fromStorage = 3, .preempted = 11};
	call(0.0002, 0.0034, 0.0030);
	CHECK_EQUAL(1, noticed);
	auto const moment = watch.first();
	CHECK(moment.has_value());
	DOUBLES_EQUAL(0.0034, moment->took, 1e-9);
	DOUBLES_EQUAL(0.0002, moment->gap, 1e-9);
	DOUBLES_EQUAL(0.0004, moment->onCpu, 1e-9);
	DOUBLES_EQUAL(0.0034, moment->ago, 1e-9); // since the call began
	CHECK_EQUAL(159, (int)moment->framesTaken); // 3.6 ms of 44.1 kHz
	CHECK_EQUAL(5, (int)moment->latePeriods);
	CHECK_EQUAL(3, (int)moment->used.pageFaults);
	CHECK_EQUAL(1, (int)moment->used.fromStorage);
	CHECK_EQUAL(2, (int)moment->used.preempted);
	CHECK(moment->usedOver >= 0.0036 - 1e-9);
	CHECK(moment->usedOver < 0.0136 + 1e-9); // read every 10 ms at least
}

// Noticed only at the end of a call after the one that was to blame: a period rendered too late may be played a little later.
TEST(LateMoment, TheLongestCallShortlyBeforeIsKeptNotTheOneItWasNoticedAt) {
	usualCalls(100);
	usage.preempted++;
	call(0.0002, 0.0025);
	usualCalls(2);
	late++;
	usualCalls(1);
	auto const moment = watch.first();
	CHECK(moment.has_value());
	DOUBLES_EQUAL(0.0025, moment->took, 1e-9);
	DOUBLES_EQUAL(0.0025 + 3 * 0.0003, moment->ago, 1e-9);
	CHECK_EQUAL(1, (int)moment->used.preempted);
}

// A long call half a second before has nothing to do with it.
TEST(LateMoment, ALongCallLongBeforeIsForgotten) {
	usualCalls(10);
	call(0.0002, 0.0024);
	usualCalls(1700);
	late++;
	call(0.0021, 0.0001);
	DOUBLES_EQUAL(0.0021, watch.first()->gap, 1e-9);
	DOUBLES_EQUAL(0.0001, watch.first()->took, 1e-9);
}

// Only the first is kept; the late periods right after it are counted with it, those of another moment aren't. The kernel
// is asked nothing more.
TEST(LateMoment, OnlyTheFirstIsKept) {
	late += 2;
	call(0.0002, 0.0030);
	late += 3;
	usualCalls(1);
	int const readsThen = usageReads;
	usualCalls(1000);
	late += 40;
	call(0.0002, 0.0100);
	CHECK_EQUAL(1, noticed);
	DOUBLES_EQUAL(0.0030, watch.first()->took, 1e-9);
	CHECK_EQUAL(5, (int)watch.first()->latePeriods);
	CHECK_EQUAL(readsThen, usageReads);
}

// The kernel is asked once in 10 ms, not after each of the 3000 calls a second.
TEST(LateMoment, TheKernelIsAskedAHundredTimesASecond) {
	usualCalls(10000); // 3 s
	CHECK(usageReads <= 300);
	CHECK(usageReads >= 280);
}

// Nothing is kept of a time before start(), and a new start forgets the last.
TEST(LateMoment, AStartForgetsTheLast) {
	late++;
	usualCalls(1);
	CHECK(watch.first().has_value());
	watch.start(late, frames);
	usualCalls(100);
	CHECK_FALSE(watch.first().has_value());
	late_moment::Watch never{&readUsage};
	CHECK_FALSE(never.called({.end = 1, .gap = 0, .took = 1, .onCpu = 0, .framesTaken = 0, .latePeriods = 1}));
}

TEST_GROUP(LateMomentLine){};

// Everything known: the 3.4 ms call of the board's start of 2026-12-28, its other figures made up.
TEST(LateMomentLine, SaysWhenHowLongAndWhatWasGoingOn) {
	STRCMP_EQUAL("first late moment: 0.912 s after the start, 0.840 s after the sound card opened, 0.733 s after the song "
	             "started: an audio call of 3426 us, 180 us after the one before it, 410 us of the two on the CPU; the "
	             "sound card took 160 frames meanwhile; 5 late periods; in the 9.8 ms up to its end 12 page faults (1 from "
	             "storage), preempted 2 times; song playing, 7 voices, share sync running, a song loading, the card in "
	             "use, the engine's thread made ordinary 1 times (spinning)",
	             deluq::lateLine({.moment = {.gap = 0.000180,
	                                         .took = 0.003426,
	                                         .onCpu = 0.000410,
	                                         .framesTaken = 160,
	                                         .used = {.pageFaults = 12, .fromStorage = 1, .preempted = 2},
	                                         .usedOver = 0.0098,
	                                         .latePeriods = 5},
	                              .upSeconds = 0.912,
	                              .cardSeconds = 0.840,
	                              .songSeconds = 0.733,
	                              .songPlaying = true,
	                              .voices = 7,
	                              .syncing = true,
	                              .songLoading = true,
	                              .cardInUse = true,
	                              .timesSpun = 1})
	                 .c_str());
}

// Before the song's start, with nothing else going on.
TEST(LateMomentLine, SaysThatTheSongHadNotStarted) {
	STRCMP_EQUAL("first late moment: 0.012 s after the start, 0.004 s after the sound card opened, before the song "
	             "started: an audio call of 90 us, 3100 us after the one before it, 100 us of the two on the CPU; the "
	             "sound card took 141 frames meanwhile; 1 late periods; in the 4.0 ms up to its end 0 page faults (0 from "
	             "storage), preempted 0 times; song stopped, 0 voices",
	             deluq::lateLine({.moment = {.gap = 0.0031,
	                                         .took = 0.00009,
	                                         .onCpu = 0.0001,
	                                         .framesTaken = 141,
	                                         .usedOver = 0.004,
	                                         .latePeriods = 1},
	                              .upSeconds = 0.012,
	                              .cardSeconds = 0.004})
	                 .c_str());
}

namespace {
int callsUntilHeldUp = -1;
void holdUpOneCall() {
	if (host_audio::playing() && callsUntilHeldUp > 0 && --callsUntilHeldUp == 0) {
		std::this_thread::sleep_for(std::chrono::milliseconds(12)); // four times what the ring holds
	}
}
} // namespace

TEST_GROUP(LateMomentInstance) {
	std::vector<std::string> lines;
	host_main::AudioRoutineHooks const hooks = host_main::audioRoutineHooks();
	deluq::Config options() {
		return {.audioDevice = "null", .log = [this](std::string const& line) { lines.push_back(line); }};
	}
	[[nodiscard]] std::vector<size_t> with(char const* part) const {
		std::vector<size_t> at;
		for (size_t i = 0; i < lines.size(); i++) {
			if (lines[i].find(part) != std::string::npos) {
				at.push_back(i);
			}
		}
		return at;
	}
	/// The engine's first renders held up as the sound card opens, before the song starts: a PC can't render the card's own.
	void heldUpAsTheCardOpens(deluq::Instance& instance) {
		callsUntilHeldUp = 8;
		host_main::setAudioRoutineHooks(&holdUpOneCall, nullptr);
		instance.run(0.004);
		CHECK_EQUAL(0, callsUntilHeldUp);
		host_audio::stop(); // no card from here on, so nothing is rendered
	}
	void teardown() override {
		host_audio::stop();
		host_main::setAudioRoutineHooks(hooks.before, hooks.after);
		callsUntilHeldUp = -1;
	}
};

// Said once, with the status line, however many follow, and not again at the stop.
TEST(LateMomentInstance, ItIsLoggedOnceWithTheStatusLine) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	o.logEverySeconds = 0.05;
	deluq::Instance instance(o);
	heldUpAsTheCardOpens(instance);
	CHECK_EQUAL(0, (int)with("first late moment").size()); // not where it could make the engine late again
	instance.run(0.6);
	instance.stop();
	auto const said = with("first late moment: ");
	auto const status = with("engine up ");
	CHECK_EQUAL(1, (int)said.size());
	CHECK(status.size() >= 2);
	CHECK_EQUAL(status.front() + 1, said.front());
	CHECK(lines[said.front()].find("before the song started: an audio call of ") != std::string::npos);
}

// A run stopped before its first status line says it as it stops.
TEST(LateMomentInstance, ItIsLoggedAtAStopBeforeTheFirstStatusLine) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	deluq::Instance instance(options());
	heldUpAsTheCardOpens(instance);
	instance.stop();
	CHECK_EQUAL(1, (int)with("first late moment: ").size());
}

// An engine that is never late says nothing of it.
TEST(LateMomentInstance, NothingIsSaidWithNoLatePeriod) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	auto o = options();
	o.soundCard = {.open = [](std::string&) { return true; }, .lost = [] { return false; }, .close = [] {}};
	o.logEverySeconds = 0.05;
	deluq::Instance instance(o);
	instance.run(0.5);
	instance.stop();
	CHECK(!with("engine up ").empty());
	CHECK_EQUAL(0, (int)with("first late moment").size());
}
