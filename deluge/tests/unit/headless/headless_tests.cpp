// The firmware run headless on a Linux host (the headless profile): its start-up, its task scheduler, its card and
// its songs, through the firmware's own interfaces.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "engine_status.h"
#include "headless_song.h"
#include "host_main.h"
#include "host_realtime.h"
#include "note_repeat_engine.h"
#include "host_stop.h"
#include "leak_checks.h"
#include "output_meters.h"
#include "popup_text.h"
#include "host_audio.h"
#include "host_time.h"
#include "host_encoder_pins.h"
#include "surface_link.h"
#include "surface_runner.h"
#include "hid/encoders.h"
#include "hid/encoder_input.h"
#include "gui/views/session_view.h"
#include "model/song/song.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "storage/storage_manager.h"
#include <string>
#include <string_view>
#include <atomic>
#include <thread>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <climits>
#include <ctime>
#include <map>
#include <vector>
#include <pthread.h>
#include <sched.h>
#include "definitions.h"
extern "C" {
#include "deluge/drivers/mtu/mtu.h"
#include "drivers/oled/oled.h"
}
#include <array>
#include <chrono>

extern Song* currentSong;
// util/cfunctions.c's.
extern "C" void delayMS(uint32_t ms);

TEST_GROUP(HeadlessBoot){};

// Start-up completes with no hardware, and leaves the firmware a song to work on.
TEST(HeadlessBoot, LeavesACurrentSong) {
	bootOnce();
	CHECK(currentSong != nullptr);
}

// Start-up sets the timers up as main.c does, on the real host clock: the slow system timer, which delayMS() and the
// OLED's waits poll, counts in real time, about 33 a millisecond, even while no host code runs.
TEST_GROUP(HeadlessTime){};

TEST(HeadlessTime, TheSlowTimerCountsInRealTime) {
	bootOnce();
	const uint16_t start = *TCNT[TIMER_SYSTEM_SLOW];
	timespec twentyMilliseconds{.tv_sec = 0, .tv_nsec = 20000000};
	nanosleep(&twentyMilliseconds, nullptr);
	const uint16_t counted = *TCNT[TIMER_SYSTEM_SLOW] - start;
	CHECK(counted >= 600);  // 20 ms is 651
	CHECK(counted <= 3300); // allowing the sleep 80 ms more: the board is shared
}

namespace {
// Boots, and waits up to 100 ms for the publisher to start: start-up starts it, and it sets its priority itself.
host_time::PublisherStats startedPublisher() {
	bootOnce();
	host_time::PublisherStats stats = host_time::publisherStats();
	for (int tries = 0; !stats.started && tries < 100; tries++) {
		timespec oneMillisecond{.tv_sec = 0, .tv_nsec = 1000000};
		nanosleep(&oneMillisecond, nullptr);
		stats = host_time::publisherStats();
	}
	return stats;
}
} // namespace

// Start-up starts the running clocks' publisher (host_clock_real.cpp), at SCHED_FIFO 1 where the host allows it (ADR
// 0003): this says which it got, and says so plainly if it's an ordinary thread, on which delayMS() may end early. On
// the board (a sound card named, HEADLESS_AUDIO) it must be real-time: the board's timing rests on it, and an ordinary
// publisher there is a setup fault (no rtprio limit), not load. A PC without a card only says so.
TEST(HeadlessTime, TheCounterPublisherSaysWhetherItIsRealTime) {
	const host_time::PublisherStats stats = startedPublisher();
	CHECK(stats.started);
	printf("counter publisher real-time (SCHED_FIFO 1): %s\n", stats.realtime ? "yes" : "no");
	if (!stats.realtime) {
		printf("counter publisher NOT real-time: delayMS() may end early on a busy host\n");
	}
	char const* device = std::getenv("HEADLESS_AUDIO");
	if (device != nullptr && *device != '\0') {
		CHECK_TEXT(stats.realtime, "a sound card is named (HEADLESS_AUDIO), so this is the board: the publisher must "
		                           "be real-time (SCHED_FIFO 1; check the rtprio limit)");
	}
}

// delayMS() ends only while the slow counter reads one of the 8 counts from its end, so the counter, as a poller that
// keeps running sees it, never moves 8 or more counts at once, even while the shared board holds its publisher off:
// else the wait runs on for one more 16-bit wrap, about 2 s. Each read is timed from just before it: a read more than
// 5 us after the time taken before the read before it (the poller itself held off, as the firmware's thread can be)
// may have missed a step, so its move doesn't count; such moves are counted apart, as unfiltered moves of 8 or more.
namespace {
struct SlowCounterPoll {
	long reads = 0;
	long qualifying = 0; // reads that followed the one before within 5 us
	int skips = 0;       // qualifying reads 8 or more counts on from the one before
	int widest = 0;      // the most a qualifying read moved
	int unfiltered = 0;  // reads 8 or more counts on, qualifying or not
	int afterHoldOffs = 0;      // first reads after a holder's hold-off (holdOffs, if given)
	int skipsAfterHoldOffs = 0; // of those, reads 8 or more counts on
	uint64_t catchUps = 0; // the publisher's catch-ups meanwhile
};
// The time the publisher has run on a CPU, from the kernel's scheduler statistics (/proc/self/task/<tid>/schedstat).
double publisherRunNanoseconds() {
	char path[64];
	snprintf(path, sizeof path, "/proc/self/task/%d/schedstat", host_time::publisherStats().thread);
	FILE* file = fopen(path, "r");
	unsigned long long ran = 0;
	if (file != nullptr) {
		if (fscanf(file, "%llu", &ran) != 1) {
			ran = 0;
		}
		fclose(file);
	}
	return (double)ran;
}
SlowCounterPoll pollTheSlowCounter(double seconds, std::atomic<int> const* holdOffs = nullptr) {
	auto microseconds = [] {
		timespec at{};
		clock_gettime(CLOCK_MONOTONIC, &at);
		return at.tv_sec * 1e6 + at.tv_nsec / 1e3;
	};
	SlowCounterPoll poll;
	const uint64_t catchUpsBefore = host_time::publisherStats().catchUps;
	const double runBefore = publisherRunNanoseconds();
	const double end = microseconds() + seconds * 1e6;
	double before = microseconds();
	int lastHeld = holdOffs != nullptr ? holdOffs->load() : 0;
	uint16_t last = *TCNT[TIMER_SYSTEM_SLOW];
	for (double at = before; at < end;) {
		const double lastBefore = before;
		before = microseconds();
		const uint16_t count = *TCNT[TIMER_SYSTEM_SLOW];
		at = microseconds();
		const int moved = (uint16_t)(count - last);
		poll.reads++;
		poll.unfiltered += moved >= 8 ? 1 : 0;
		const int held = holdOffs != nullptr ? holdOffs->load() : 0;
		if (held != lastHeld) {
			poll.afterHoldOffs++;
			poll.skipsAfterHoldOffs += moved >= 8 ? 1 : 0;
			lastHeld = held;
		}
		if (at - lastBefore <= 5) {
			poll.qualifying++;
			if (moved >= 8) {
				poll.skips++;
				poll.widest = std::max(poll.widest, moved);
			}
		}
		last = count;
	}
	const host_time::PublisherStats stats = host_time::publisherStats();
	poll.catchUps = stats.catchUps - catchUpsBefore;
	const double publisherCpu = (publisherRunNanoseconds() - runBefore) / (seconds * 1e9) * 100;
	printf("in %.0f s: %ld reads, %ld qualifying; the publisher caught up %llu times; skips of delayMS()'s window %d, at "
	       "most %d counts; unfiltered moves of 8+ %d; first reads after a holder's hold-off %d, of them moves of 8+ %d; "
	       "publisher %.2f%% of a core, real-time %s, longest step %.0f us, spun catch-ups %llu (all runs)\n",
	       seconds, poll.reads, poll.qualifying, (unsigned long long)poll.catchUps, poll.skips, poll.widest,
	       poll.unfiltered, poll.afterHoldOffs, poll.skipsAfterHoldOffs, publisherCpu, stats.realtime ? "yes" : "NO",
	       stats.longestStepMicroseconds, (unsigned long long)stats.spunCatchUps);
	return poll;
}
} // namespace

TEST(HeadlessTime, TheSlowCounterNeverSkipsDelayMSsWindow) {
	bootOnce();
	const SlowCounterPoll poll = pollTheSlowCounter(3);
	CHECK(poll.qualifying >= 100000); // it measured something
	CHECK_EQUAL(0, poll.skips);
}

// The same on the publisher's own core after a hold-off, as the firmware's thread, an ordinary one, can be there: the
// publisher, at a real-time priority, preempts it whenever it runs, so between its catch-up steps it must let the
// poller run, else the poller, held off for the whole catch-up, sees one move of 8 or more counts, the skip the steps
// are there to prevent. A thread at SCHED_FIFO 2 on that core (as anything above the publisher can be) holds both off
// for 2 ms every 20 ms, 150 times. The poller's first read after each is 8 or more counts on at most 1 time in 5:
// measured on the shared UNO Q, ~45% with the publisher spinning between steps, ~27% sleeping 10 us, 0-6% sleeping
// 30 us. The rest are other ordinary threads on the core holding the poller off past a step, which the publisher
// can't help, as are the unfiltered moves, printed, not checked.
TEST(HeadlessTime, TheSlowCounterNeverSkipsDelayMSsWindowOnThePublishersCoreAfterAHoldOff) {
	const pid_t publisher = startedPublisher().thread;
	CHECK(publisher != 0);
	cpu_set_t all;
	CHECK_EQUAL(0, sched_getaffinity(0, sizeof all, &all));
	cpu_set_t one;
	CPU_ZERO(&one);
	CPU_SET(3, &one);
	CHECK_EQUAL(0, sched_setaffinity(0, sizeof one, &one));
	CHECK_EQUAL(0, sched_setaffinity(publisher, sizeof one, &one));
	std::atomic<bool> holding{true};
	std::atomic<int> holdOffs{0};
	std::atomic<bool> holderRealtime{false};
	std::thread holder([&] {
		sched_setaffinity(0, sizeof one, &one);
		const sched_param above{.sched_priority = 2};
		holderRealtime = pthread_setschedparam(pthread_self(), SCHED_FIFO, &above) == 0;
		const timespec eighteenMilliseconds{.tv_sec = 0, .tv_nsec = 18000000};
		while (holding) {
			timespec from{};
			timespec at{};
			clock_gettime(CLOCK_MONOTONIC, &from);
			do {
				clock_gettime(CLOCK_MONOTONIC, &at);
			} while ((at.tv_sec - from.tv_sec) * 1000000000L + (at.tv_nsec - from.tv_nsec) < 2000000);
			holdOffs++;
			nanosleep(&eighteenMilliseconds, nullptr);
		}
	});
	const SlowCounterPoll poll = pollTheSlowCounter(3, &holdOffs);
	holding = false;
	holder.join();
	sched_setaffinity(publisher, sizeof all, &all);
	sched_setaffinity(0, sizeof all, &all);
	CHECK(holderRealtime);
	CHECK(poll.afterHoldOffs >= 100);
	CHECK(poll.skipsAfterHoldOffs * 5 <= poll.afterHoldOffs);
}

// How far the slow counter lagged the host clock over a poll: the poll as stretches of reads, in the order read, each
// the counter's offset from host_time::now() / 1,024, when (on the monotonic clock, in microseconds) its first read
// started and its last ended, and the microseconds polled in it. Reads the poller was held off for aren't polled, so a
// stretch's polled time can be less than its span.
struct Stretch {
	uint16_t offset;
	double start;
	double end;
	double polled;
};
using Runs = std::vector<Stretch>;
struct SlowCounterLag {
	double polled = 0;     // microseconds polled
	double behind = 0;     // microseconds polled while the counter was more than 8 counts behind
	double longestRun = 0; // the longest time, on the clock, from the start of a stretch more than 8 counts behind to
	                       // the end of the last such stretch with none current between: held-off time included
	int furthest = 0;      // the most counts behind
};

// The counter reads the host clock's ticks over 1,024 less those before it started, so each read's offset is that
// start plus how far behind the counter is: least when it's current (to a count's rounding). Offsets are taken
// relative to the commonest, through the 16 bits' wrap; behind is the excess over the least.
static SlowCounterLag slowCounterLag(const Runs& runs) {
	std::map<uint16_t, double> timeAtOffset;
	for (const Stretch& stretch : runs) {
		timeAtOffset[stretch.offset] += stretch.polled;
	}
	SlowCounterLag lag;
	if (timeAtOffset.empty()) {
		return lag;
	}
	const uint16_t commonest =
	    std::max_element(timeAtOffset.begin(), timeAtOffset.end(), [](auto& a, auto& b) { return a.second < b.second; })
	        ->first;
	int least = INT_MAX;
	for (auto& [offset, time] : timeAtOffset) {
		least = std::min(least, (int)(int16_t)(offset - commonest));
	}
	double runStart = -1; // the start of the run of stretches behind, or -1 if the last stretch was current
	for (const Stretch& stretch : runs) {
		const int counts = (int16_t)(stretch.offset - commonest) - least;
		lag.polled += stretch.polled;
		lag.furthest = std::max(lag.furthest, counts);
		if (counts > 8) {
			lag.behind += stretch.polled;
			runStart = runStart < 0 ? stretch.start : runStart;
			lag.longestRun = std::max(lag.longestRun, stretch.end - runStart);
		}
		else {
			runStart = -1;
		}
	}
	return lag;
}

// The verdict on a poll: over a second polled, more than 8 counts behind under 5% of it, and never for 20 ms of the
// clock at a time, held-off time included. The second bound is what finds a counter that stalls or drifts: it falls
// behind and stays behind, a stretch as long as the rest of the poll. A publisher held off by load catches up in steps
// (ADR 0003), a few milliseconds even on a shared CI runner, whose hypervisor holds off even a real-time thread:
// GitHub's runner was behind 1.06% of a poll on 2026-12-13, the board 0.00-0.06%. 5% leaves the runner room and still
// fails an ordinary (not real-time) publisher on the shared board, behind 13.8% of the time (ADR 0003). The longest
// runs measured on 2026-12-13: the devvm 0.0-0.6 ms, with every CPU busy and the publisher not real-time 8.8-9.5 ms;
// armhf under qemu 0.1-0.5 ms; GitHub's runner's catch-ups about 3 ms each. 20 ms is twice the worst of them.
constexpr double kMostBehind = 0.05;      // of the time polled
constexpr double kLongestRunUs = 20e3;    // on the clock
static bool slowCounterKeepsUp(const SlowCounterLag& lag) {
	return lag.polled > 1e6 && lag.behind < kMostBehind * lag.polled && lag.longestRun < kLongestRunUs;
}

// delayMS() counts from the slow counter as it reads at its start, so a counter left behind the host clock makes it
// return that much early: as a poller that keeps running reads it, the counter is more than 8 counts (~240 us) behind
// the host clock only briefly, while the publisher catches up (slowCounterKeepsUp()). Polls 3 s, counting only reads
// the poller made within 5 us of the one before (not its own hold-offs).
TEST(HeadlessTime, TheSlowCounterKeepsUpWithTheHostClock) {
	bootOnce();
	auto microseconds = [] {
		timespec at{};
		clock_gettime(CLOCK_MONOTONIC, &at);
		return at.tv_sec * 1e6 + at.tv_nsec / 1e3;
	};
	Runs runs; // in order
	runs.reserve(1 << 18);
	const double end = microseconds() + 3e6;
	double polledAt = microseconds();
	for (double at = polledAt; at < end; polledAt = at) {
		const uint64_t host = host_time::now();
		const uint16_t count = *TCNT[TIMER_SYSTEM_SLOW];
		at = microseconds();
		if (at - polledAt <= 5) {
			const auto offset = (uint16_t)(host / 1024 - count);
			if (!runs.empty() && runs.back().offset == offset) {
				runs.back().end = at;
				runs.back().polled += at - polledAt;
			}
			else {
				runs.push_back({.offset = offset, .start = polledAt, .end = at, .polled = at - polledAt});
			}
		}
	}
	const SlowCounterLag lag = slowCounterLag(runs);
	printf("slow counter more than 8 counts behind the host clock %.2f%% of %.2f s polled, at most %d counts, longest "
	       "%.1f ms at a time\n",
	       100 * lag.behind / lag.polled, lag.polled / 1e6, lag.furthest, lag.longestRun / 1e3);
	CHECK(slowCounterKeepsUp(lag));
}

namespace {
// Synthetic polls for the verdict: 3 s of reads, the counter current (offset 100) except where a profile says.
constexpr double kCountUs = 1e6 / 32768; // a slow count: 1,024 host ticks, ~30.5 us
constexpr double kPollUs = 2.96e6;

// Adds a stretch polled for us microseconds at offset, starting where the last ended (after heldOffUs unpolled).
void poll(Runs& runs, uint16_t offset, double us, double heldOffUs = 0) {
	const double start = (runs.empty() ? 0 : runs.back().end) + heldOffUs;
	runs.push_back({.offset = offset, .start = start, .end = start + us, .polled = us});
}

// A poll current all along but for bursts, spread evenly: in each, for burstUs, the counter is counts behind.
Runs pollWithBursts(int bursts, double burstUs, int counts) {
	Runs runs;
	const double gap = (kPollUs - bursts * burstUs) / (bursts + 1);
	for (int b = 0; b < bursts; b++) {
		poll(runs, 100, gap);
		poll(runs, 100 + counts, burstUs);
	}
	poll(runs, 100, gap);
	return runs;
}

// A poll whose counter falls behind from atUs on by one count every usPerCount (a stall: one count each count, so
// kCountUs), until untilUs, after which it stays that far behind.
Runs pollFallingBehind(double atUs, double usPerCount, double untilUs) {
	Runs runs;
	poll(runs, 100, atUs);
	uint16_t offset = 100;
	for (double at = atUs; at < untilUs; at += usPerCount) {
		poll(runs, ++offset, usPerCount);
	}
	poll(runs, offset, kPollUs - untilUs);
	return runs;
}
} // namespace

// The polls below are the verdict's own tests: what a runner's load does, which passes, and what a broken publisher
// does, which fails.
TEST(HeadlessTime, TheSlowCounterVerdictPassesACounterCurrentAllAlong) {
	CHECK(slowCounterKeepsUp(slowCounterLag(pollWithBursts(0, 0, 0))));
}

// A shared CI runner, as GitHub's pc-suites saw it on 2026-12-13: 1.06% of 2.96 s behind, at most 33 counts, over the
// publisher's 10 catch-ups, so about 3 ms each. Load, not a fault: the counter caught up each time.
TEST(HeadlessTime, TheSlowCounterVerdictPassesASharedRunnersShortCatchUps) {
	CHECK(slowCounterKeepsUp(slowCounterLag(pollWithBursts(10, 3.14e3, 33))));
}

// A stall of 80 ms, the poller held off for the middle 40 ms of it (its reads then don't count): 40 ms polled behind,
// but the counter behind for 80 ms of the clock, too long for a catch-up.
TEST(HeadlessTime, TheSlowCounterVerdictFailsAStallThePollerWasHeldOffForHalfOf) {
	Runs runs;
	poll(runs, 100, 1e6);
	poll(runs, 140, 20e3);
	poll(runs, 140, 20e3, 40e3); // after 40 ms held off, no reads
	poll(runs, 100, kPollUs - 1e6 - 40e3);
	CHECK_FALSE(slowCounterKeepsUp(slowCounterLag(runs)));
}

// Each bound at its edge: behind for one stretch just under the longest run allowed, and just over; behind in 1 ms
// catch-ups for just under the share of the poll allowed, and just over.
TEST(HeadlessTime, TheSlowCounterVerdictPassesARunJustUnderItsBound) {
	CHECK(slowCounterKeepsUp(slowCounterLag(pollWithBursts(1, 0.95 * kLongestRunUs, 33))));
}
TEST(HeadlessTime, TheSlowCounterVerdictFailsARunJustOverItsBound) {
	CHECK_FALSE(slowCounterKeepsUp(slowCounterLag(pollWithBursts(1, 1.05 * kLongestRunUs, 33))));
}
TEST(HeadlessTime, TheSlowCounterVerdictPassesBehindJustUnderItsShare) {
	CHECK(slowCounterKeepsUp(slowCounterLag(pollWithBursts(145, (kMostBehind - 0.001) * kPollUs / 145, 33))));
}
TEST(HeadlessTime, TheSlowCounterVerdictFailsBehindJustOverItsShare) {
	CHECK_FALSE(slowCounterKeepsUp(slowCounterLag(pollWithBursts(145, (kMostBehind + 0.001) * kPollUs / 145, 33))));
}

// The host clock running on while the counter stands still for half a second.
TEST(HeadlessTime, TheSlowCounterVerdictFailsACounterThatStalls) {
	CHECK_FALSE(slowCounterKeepsUp(slowCounterLag(pollFallingBehind(1e6, kCountUs, 1.5e6))));
}

// A counter 0.5% slow: it falls one count behind every 200 counts, and never catches up.
TEST(HeadlessTime, TheSlowCounterVerdictFailsACounterThatDrifts) {
	CHECK_FALSE(slowCounterKeepsUp(slowCounterLag(pollFallingBehind(0, 200 * kCountUs, 2.96e6))));
}

// One hold-off of 100 ms before the counter catches up: 3.4% of the poll, but far longer than a catch-up takes.
TEST(HeadlessTime, TheSlowCounterVerdictFailsOneLongHoldOff) {
	CHECK_FALSE(slowCounterKeepsUp(slowCounterLag(pollWithBursts(1, 100e3, 3000))));
}

// An ordinary (not real-time) publisher on the shared board, as ADR 0003 measured it: 13.8% of the time behind, in
// hold-offs of a few milliseconds each.
TEST(HeadlessTime, TheSlowCounterVerdictFailsAnOrdinaryPublishersHoldOffs) {
	CHECK_FALSE(slowCounterKeepsUp(slowCounterLag(pollWithBursts(68, 6e3, 200))));
}

// The verdict on five delayMS(10) waits, in ms.
static bool delayMSWaitsPass(const double (&ms)[5]) {
	int early = 0;
	for (double took : ms) {
		if (took > 40.0) {
			return false;
		}
		early += took < 9.8 ? 1 : 0;
	}
	return early <= 2;
}

// So the firmware's own busy-wait, delayMS(), which no host code runs inside, ends on time: 10 ms is 330 slow counts
// (10.1 ms), less up to one publishing period's lag at its start, plus however late the host runs it. Five waits: none
// runs on for a wrap of the slow counter (2 s), and at most two, which the shared board held off at their start, end
// early. Under the shared board's load about 1 wait in 25 ends early (ADR 0003), so this fails about 0.06% of runs,
// assuming independent waits.
TEST(HeadlessTime, DelayMSWaitsAboutItsTime) {
	bootOnce();
	double ms[5];
	for (double& took : ms) {
		timespec before{};
		timespec after{};
		clock_gettime(CLOCK_MONOTONIC, &before);
		delayMS(10);
		clock_gettime(CLOCK_MONOTONIC, &after);
		took = (after.tv_sec - before.tv_sec) * 1e3 + (after.tv_nsec - before.tv_nsec) / 1e6;
		printf("delayMS(10) took %.3f ms\n", took);
	}
	CHECK(delayMSWaitsPass(ms));
}

// Waits measured on the board (ADR 0003): 8.51 ms early (FIFO 1 publisher), the rest 10.04-10.23 ms; 9.79 ms early
// (ordinary publisher, ADR 0003 Context).
TEST(HeadlessTime, DelayMSAllowsTwoEarlyWaits) {
	const double ms[5] = {10.04, 8.51, 10.23, 9.79, 10.12};
	CHECK(delayMSWaitsPass(ms));
}

TEST(HeadlessTime, DelayMSFailsThreeEarlyWaits) {
	const double ms[5] = {10.04, 8.51, 10.23, 9.79, 8.22};
	CHECK_FALSE(delayMSWaitsPass(ms));
}

TEST(HeadlessTime, DelayMSFailsAWaitOver40ms) {
	const double ms[5] = {10.04, 10.12, 40.5, 10.23, 10.10};
	CHECK_FALSE(delayMSWaitsPass(ms));
}

TEST(HeadlessTime, DelayMSPassesAtItsBoundaries) {
	const double ms[5] = {9.8, 9.8, 9.79, 9.79, 40.0};
	CHECK(delayMSWaitsPass(ms));
}

TEST(HeadlessTime, DelayMSFailsJustOver40ms) {
	const double ms[5] = {10.04, 10.12, 40.001, 10.23, 10.10};
	CHECK_FALSE(delayMSWaitsPass(ms));
}

// The firmware's scheduler runs its tasks, the audio routine among them, while the sound card (HEADLESS_AUDIO, e.g.
// hw:EVO4) plays what it renders: for HEADLESS_SECONDS (default 10), the engine renders every sample the card plays,
// and the card never runs dry.
TEST_GROUP(HeadlessScheduler){};

TEST(HeadlessScheduler, RunsTheAudioRoutineWithNoUnderruns) {
	char const* device = std::getenv("HEADLESS_AUDIO");
	if (device == nullptr) {
		return;
	}
	const double seconds = envSeconds("HEADLESS_SECONDS", 10);
	bootOnce();
	CHECK(host_audio::start(device));
	const uint32_t samplesBefore = AudioEngine::audioSampleTimer;
	const double ran = host_main::run(seconds); // less than asked for if a stop was (host_stop.h)
	const uint32_t rendered = AudioEngine::audioSampleTimer - samplesBefore;
	host_audio::stop();
	auto const& stats = host_audio::getStats();
	printf("\nscheduler ran %.1f s: engine rendered %u samples (%.1f s), card played %zu periods, %zu underruns\n",
	            ran, rendered, rendered / 44100.0, stats.periods, stats.underruns);
	CHECK(rendered >= (uint32_t)(0.95 * ran * 44100));
	CHECK_EQUAL(0, stats.underruns);
}

// The card is the folder headless/card, made into a disk image (HEADLESS_CARD, e.g. card.img) as the run scripts make
// it: the firmware mounts it as it does the SD card, and FatFs reads its files.
TEST_GROUP(HeadlessCard){};

TEST(HeadlessCard, ReadsAFileFromTheCardFolder) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	CHECK(StorageManager::initSD() == Error::NONE);
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, "/HEADLESS.TXT", FA_READ));
	char text[64] = {};
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text, sizeof(text) - 1, &read));
	f_close(&file);
	STRCMP_EQUAL("The card folder, read through FatFs.\n", text);
}

// A flag with a default (envFlagOr): unset or empty, the default; 1 on, 0 off. The headless session publishes to the
// HDMI kiosk unless HEADLESS_HDMI_MIRROR=0 (Eric, 2026-12-13: on by default, 1eik2uul).
TEST_GROUP(HeadlessEnv){};

namespace {
// Runs check() with the variable set to value (unset if null), then puts back what was there.
template <typename Check>
void withEnv(char const* name, char const* value, Check check) {
	char const* was = std::getenv(name);
	std::string const saved = was != nullptr ? was : "";
	if (value != nullptr) {
		setenv(name, value, 1);
	}
	else {
		unsetenv(name);
	}
	check();
	if (was != nullptr) {
		setenv(name, saved.c_str(), 1);
	}
	else {
		unsetenv(name);
	}
}
} // namespace

TEST(HeadlessEnv, AFlagWithADefaultIsTheDefaultUnlessSetTo1Or0) {
	withEnv("DELUQ_ENV_TEST_FLAG", nullptr, [] {
		CHECK(envFlagOr("DELUQ_ENV_TEST_FLAG", true));
		CHECK_FALSE(envFlagOr("DELUQ_ENV_TEST_FLAG", false));
	});
	withEnv("DELUQ_ENV_TEST_FLAG", "", [] {
		CHECK(envFlagOr("DELUQ_ENV_TEST_FLAG", true));
		CHECK_FALSE(envFlagOr("DELUQ_ENV_TEST_FLAG", false));
	});
	withEnv("DELUQ_ENV_TEST_FLAG", "0", [] { CHECK_FALSE(envFlagOr("DELUQ_ENV_TEST_FLAG", true)); });
	withEnv("DELUQ_ENV_TEST_FLAG", "1", [] { CHECK(envFlagOr("DELUQ_ENV_TEST_FLAG", false)); });
}

TEST(HeadlessEnv, TheHeadlessSessionPublishesToTheHdmiKioskUnlessTurnedOff) {
	withEnv("HEADLESS_HDMI_MIRROR", nullptr, [] { CHECK(hdmiMirrorWanted()); });
	withEnv("HEADLESS_HDMI_MIRROR", "1", [] { CHECK(hdmiMirrorWanted()); });
	withEnv("HEADLESS_HDMI_MIRROR", "0", [] { CHECK_FALSE(hdmiMirrorWanted()); });
}

// The Push 2 as the surface (HEADLESS_PUSH2_DISPLAY=1) talks MIDI too (quut810b), unless HEADLESS_PUSH2_MIDI=0.
TEST(HeadlessEnv, ThePush2TalksMidiWhenItIsTheSurfaceUnlessTurnedOff) {
	withEnv("HEADLESS_PUSH2_DISPLAY", "1", [] {
		withEnv("HEADLESS_PUSH2_MIDI", nullptr, [] { CHECK(push2MidiWanted()); });
		withEnv("HEADLESS_PUSH2_MIDI", "0", [] { CHECK_FALSE(push2MidiWanted()); });
	});
	withEnv("HEADLESS_PUSH2_DISPLAY", nullptr, [] {
		withEnv("HEADLESS_PUSH2_MIDI", nullptr, [] { CHECK_FALSE(push2MidiWanted()); });
	});
}

// The surface runner's readers of the engine (surface_runner.h): the card's levels, the engine's state and each
// track's peak, and the firmware's popup, for the HDMI dashboard and the Push 2's Mix page. All on the runner's thread,
// never the song itself; the meters' peaks start again when taken, so EngineFeed (engine_feed.h) is their one reader.
surface::Runner::Options engineReaders(surface::Runner::Options options) {
	options.levels = [] {
		const auto levels = host_audio::takeLevels();
		return surface::hdmi::EngineLevels{.underruns = levels.underruns,
		                                   .outputPeak = levels.peak,
		                                   .audioSeconds = host_main::audioRoutineSeconds()};
	};
	options.dashboard = [](surface::hdmi::DashboardData& data) {
		static_assert(engine_status::kMaxTracks == output_meters::kMaxOutputs);
		data.statusRead = engine_status::read(data.status) || data.statusRead;
		for (int32_t i = 0; i < engine_status::kMaxTracks; i++) {
			data.peaks[i] = output_meters::meters().take(i).peak;
		}
	};
	options.popup = [] { return popup_text::slot().read(); };
	return options;
}

// The card's song SONGS/HEADLESS.XML (made from the firmware's own blank song, saved) is at 100 BPM, with two clips.
// The firmware loads it as it does a song chosen in its load-song UI, which, as on the Deluge, opens on the card's song
// nearest the name asked for.
TEST_GROUP(HeadlessSong){};

TEST(HeadlessSong, LoadsTheSongsTempoAndClips) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	STRCMP_EQUAL("HEADLESS", currentSong->name.get());
	DOUBLES_EQUAL(100.0, currentSong->calculateBPM(), 0.01);
	CHECK_EQUAL(2, currentSong->sessionClips.getNumElements());
}

// The card's song plays, from the firmware's own play button's code, for HEADLESS_PLAY_SECONDS (default 60) through
// the sound card: what reaches the card is audible (peaks above -40 dBFS), and the card never runs dry. Each audio
// routine the scheduler runs is timed: the run reports the routine's share of real time and its longest call.
// HOST_AUDIO_TAP keeps a raw copy (S32_LE, 4 channels, 44.1 kHz) to listen to.
TEST_GROUP(HeadlessPlayback){};

TEST(HeadlessPlayback, PlaysTheSongAudiblyWithNoUnderruns) {
	char const* device = std::getenv("HEADLESS_AUDIO");
	if (device == nullptr || std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	const double seconds = envSeconds("HEADLESS_PLAY_SECONDS", 60);
	bootOnce();
	// HEADLESS_PUSH2_DISPLAY=1: the Push 2's display shows the firmware's OLED meanwhile (surface_runner.h), from
	// before the song loads, so the frames its loading draws reach it. HEADLESS_PUSH2_REFRESH_FPS sends the last frame
	// again at that rate, to load the USB as a busy display would (default: once a second, to keep the image up).
	// The same frames, and the card's levels, go to the HDMI kiosk's shared memory (hdmi_shm.h), unless
	// HEADLESS_HDMI_MIRROR=0. With the Push 2 as the surface it talks MIDI too (its User Port: pads, buttons and encoders
	// in, pad colors and LEDs out), unless HEADLESS_PUSH2_MIDI=0; HEADLESS_PUSH2_LOG=1 prints each message from it.
	// Boot guard (docs/push2-ux-spec.md 2.8): bootOnce() above has run start-up's PIC read loop, the one that
	// factory-resets on RESET_SETTINGS (byte 175, the select encoder's press: the Push 2's Master button), to its end
	// before the runner plugs the link into the PIC: no Push 2 press can reach that loop here.
	surface::Runner surfaceRunner;
	const bool withPush2 = envFlag("HEADLESS_PUSH2_DISPLAY");
	const bool withMidi = push2MidiWanted();
	const bool withMirror = hdmiMirrorWanted();
	const bool withDisplay = withPush2 || withMirror;
	if (withDisplay) {
		const double refreshFps = envSeconds("HEADLESS_PUSH2_REFRESH_FPS", 0);
		surfaceRunner.start(engineReaders({.repeatSeconds = refreshFps > 0 ? 1 / refreshFps : 1.0,
		                                   .push2Display = withPush2,
		                                   .hdmiMirror = withMirror,
		                                   .push2Midi = withMidi,
		                                   .logPush2Midi = envFlag("HEADLESS_PUSH2_LOG")}));
	}
	loadHeadlessSong();
	if (host_stop::requested()) { // asked to stop while the song loaded: nothing to play (the runner stops as it goes)
		printf("\nstopped before the song played (%s)\n", host_stop::signalName());
		return;
	}
	if (withDisplay) { // the HDMI dashboard and the Push 2's Mix page read them
		output_meters::install();
		engine_status::install(); // it says why if it can't: the song plays on
	}
	CHECK(host_audio::start(device));
	if (withMidi) {
		note_repeat::install(); // The Push 2's note repeat
	}
	playbackHandler.setupPlaybackUsingInternalClock();
	const uint32_t samplesBefore = AudioEngine::audioSampleTimer;
	host_main::resetAudioRoutineTiming();
	// A stop asked for (SIGTERM from systemctl stop or restart, Ctrl-C: host_stop.h) ends the song early; the run then
	// stops as it does at the end of its time, so the surface runner puts the Push 2's palette back and hands it to
	// Live, and the checks below go by the time it ran.
	const double ran = host_main::run(seconds);
	const auto timing = host_main::audioRoutineTiming();
	const bool playing = playbackHandler.isEitherClockActive();
	if (withMidi) {
		note_repeat::uninstall(); // Every pad it holds released
	}
	playbackHandler.endPlayback();
	const uint32_t rendered = AudioEngine::audioSampleTimer - samplesBefore;
	host_audio::stop();
	const auto shown = withDisplay ? surfaceRunner.stop() : surface::Runner::Stats{};
	output_meters::uninstall();
	engine_status::uninstall();
	if (withPush2) {
		printf("\npush 2 display: %s; %llu frames sent whole in %.1f s (%.2f fps), %llu failed, %llu OLED frames from the "
		       "firmware (%llu replaced while the display was busy), %llu MIDI/sysex messages dropped, %llu PIC bytes "
		       "lost\npush 2 midi: %s; in %llu messages, %llu sysex (%llu sysex dropped); out %llu messages, %llu sysex, "
		       "%llu dropped (queue full), %llu unsent at the stop\nsurface pump: %llu pumps (%.1f per s), worst gap between pumps %.1f ms\n",
		       shown.pushFound ? "found" : "NOT found", (unsigned long long)shown.framesSent, shown.seconds,
		       shown.seconds > 0 ? shown.framesSent / shown.seconds : 0.0, (unsigned long long)shown.framesFailed,
		       (unsigned long long)shown.firmwareFrames, (unsigned long long)shown.framesReplaced,
		       (unsigned long long)shown.midiDropped, (unsigned long long)shown.picBytesLost,
		       !withMidi ? "off" : shown.midiFound ? "User Port open" : "NOT found", (unsigned long long)shown.midiIn,
		       (unsigned long long)shown.sysexIn, (unsigned long long)shown.midiInDropped,
		       (unsigned long long)shown.midiOut, (unsigned long long)shown.sysexOut,
		       (unsigned long long)shown.midiOutDropped, (unsigned long long)shown.midiOutUnsent,
		       (unsigned long long)shown.pumps, shown.seconds > 0 ? shown.pumps / shown.seconds : 0.0,
		       shown.worstPumpGapSeconds * 1e3);
	}
	if (withMirror) {
		printf("\nhdmi mirror: shared memory %s; %llu OLED frames from the firmware; the kiosk drew %u pictures in %.1f s "
		       "(%.2f fps)\n",
		       shown.mirrorOpen ? "open" : "NOT open", (unsigned long long)shown.firmwareFrames, shown.kioskDraws,
		       shown.seconds, shown.seconds > 0 ? shown.kioskDraws / shown.seconds : 0.0);
	}
	auto const& stats = host_audio::getStats();
	const double peakDB = 20 * std::log10(std::max(stats.peak, 1) / 2147483647.0);
	printf("\nsong played %.1f s: engine rendered %u samples (%.1f s), card played %zu periods, %zu underruns, peak "
	       "%.1f dBFS\n",
	       ran, rendered, rendered / 44100.0, stats.periods, stats.underruns, peakDB);
	printf("audio routine: %llu calls, %.1f %% of real time, worst call %.0f us\n", (unsigned long long)timing.calls,
	       100 * timing.seconds / ran, timing.worstSeconds * 1e6);
	if (const auto realtime = host_realtime::stats(); realtime.realtime) {
		printf("firmware thread: SCHED_FIFO %d, gave it up %u times (spinning); other real-time threads made ordinary: "
		       "%u\n",
		       host_realtime::kFirmwarePriority, (unsigned)realtime.timesGivenUp, (unsigned)realtime.othersGivenUp);
	}
	else {
		printf("firmware thread: ordinary, NOT real-time\n");
	}
	if (host_stop::requested()) {
		printf("stopped early after %.1f s of %.0f (%s)\n", ran, seconds, host_stop::signalName());
	}
	CHECK(playing);
	CHECK(timing.calls > 0);
	CHECK(rendered >= (uint32_t)(0.95 * ran * 44100));
	CHECK_EQUAL(0, stats.underruns);
	CHECK(peakDB > -40);
}

// A Push 2 encoder turn, through the surface link (surface_link.h: the surface core and the front panel, which turns
// the encoders' pins, host_encoder_pins.h), reaches the firmware as it reads its encoders: the firmware's own poll of
// the pins (hid/encoders.cpp poll_encoder_pins(), which its encoder task runs every millisecond) turns the pin changes
// into detents on its encoder objects. No card or sound card needed. Each test first takes what an earlier test left,
// so it sees only its own turn.
TEST_GROUP(HeadlessEncoders){};

namespace {
namespace encoders = deluge::hid::encoders;
/// The Push 2 as these tests see it: what the link sends it goes nowhere.
struct QuietPush : surface::Push2Io {
	void send(surface::MidiMessage /*message*/) override {}
	void sendSysex(std::span<uint8_t const> /*message*/) override {}
};
// Push 2 doc, Encoders: a turn is control change (0xB0) on the encoder's CC, value 7-bit two's complement: 1-63
// right (clockwise), 127-64 left. Each message goes through the link, and the pump plays the turns it asks for.
void turnPush2Encoder(surface::Link& link, uint8_t cc, int steps) {
	link.fromPush({0xB0, cc, uint8_t(steps & 0x7f)});
	link.pump();
}
// Polls the pins as often as the encoder task would in a while: one pin change a poll, four a detent, so this sees
// a turn of up to 15 detents through.
void pollPins() {
	for (int i = 0; i < 64; i++) {
		encoders::poll_encoder_pins();
	}
}
} // namespace

// Push 2 doc, MIDI Implementation Chart: CC 14 is the tempo encoder, which is detented: one step is one detent
// (surface_mapping.cpp). Two steps clockwise are two detents clockwise of the Deluge's tempo encoder.
TEST(HeadlessEncoders, ATempoEncoderTurnClockwiseIsThatManyDetentsClockwise) {
	QuietPush push;
	surface::Link link(push);
	encoders::tempo.take();
	turnPush2Encoder(link, 14, 1);
	turnPush2Encoder(link, 14, 1);
	pollPins();
	LONGS_EQUAL(2, encoders::tempo.take());
}

// Push 2 doc, Encoders: 127 is one step left (counterclockwise). Three of them are three detents counterclockwise.
TEST(HeadlessEncoders, ATempoEncoderTurnCounterclockwiseIsThatManyDetentsCounterclockwise) {
	QuietPush push;
	surface::Link link(push);
	encoders::tempo.take();
	for (int i = 0; i < 3; i++) {
		turnPush2Encoder(link, 14, -1);
	}
	pollPins();
	LONGS_EQUAL(-3, encoders::tempo.take());
}

// Push 2 doc, MIDI Implementation Chart: CC 79 is the master encoder, which turns the Deluge's select encoder; it is
// smooth, 8 steps a detent (surface_mapping.cpp). 16 steps right are 2 detents clockwise; then 24 steps left (value
// 104) are 3 detents counterclockwise.
TEST(HeadlessEncoders, AMasterEncoderTurnIsThatManyDetentsOfSelectEitherWay) {
	QuietPush push;
	surface::Link link(push);
	encoders::select.take();
	turnPush2Encoder(link, 79, 16);
	pollPins();
	LONGS_EQUAL(2, encoders::select.take());
	turnPush2Encoder(link, 79, -24);
	pollPins();
	LONGS_EQUAL(-3, encoders::select.take());
}

// MIDI Implementation Chart: CC 77 is track encoder 7, which turns the Deluge's horizontal (scroll X) encoder, 8 steps
// a detent. 8 steps right are 1 detent clockwise; 32 steps left (value 96) are 4 counterclockwise.
TEST(HeadlessEncoders, ATrack7EncoderTurnIsThatManyDetentsOfScrollXEitherWay) {
	QuietPush push;
	surface::Link link(push);
	encoders::scrollX.take();
	turnPush2Encoder(link, 77, 8);
	pollPins();
	LONGS_EQUAL(1, encoders::scrollX.take());
	turnPush2Encoder(link, 77, -32);
	pollPins();
	LONGS_EQUAL(-4, encoders::scrollX.take());
}

// MIDI Implementation Chart: CC 78 is track encoder 8, which turns the Deluge's vertical (scroll Y) encoder, 8 steps
// a detent. 24 steps right are 3 detents clockwise; 8 steps left (value 120) are 1 counterclockwise.
TEST(HeadlessEncoders, ATrack8EncoderTurnIsThatManyDetentsOfScrollYEitherWay) {
	QuietPush push;
	surface::Link link(push);
	encoders::scrollY.take();
	turnPush2Encoder(link, 78, 24);
	pollPins();
	LONGS_EQUAL(3, encoders::scrollY.take());
	turnPush2Encoder(link, 78, -8);
	pollPins();
	LONGS_EQUAL(-1, encoders::scrollY.take());
}

// MIDI Implementation Chart: CC 71 is track encoder 1, which turns the Deluge's upper gold knob (mod 1), 8 steps a
// detent. A gold knob has no detents: the firmware counts each pin change, 4 a detent (ContinuousEncoder). 2 detents
// (16 steps) clockwise are 8 edges, and 2 counterclockwise (value 112) are -8. The knob is first let go of any hold at
// a parameter's center, which would spend an edge.
TEST(HeadlessEncoders, ATrack1EncoderTurnIsFourEdgesADetentOfTheUpperGoldKnobEitherWay) {
	QuietPush push;
	surface::Link link(push);
	encoders::mod1.clearCenterHold();
	encoders::mod1.take();
	turnPush2Encoder(link, 71, 16);
	pollPins();
	LONGS_EQUAL(8, encoders::mod1.take());
	turnPush2Encoder(link, 71, -16);
	pollPins();
	LONGS_EQUAL(-8, encoders::mod1.take());
}

// MIDI Implementation Chart: CC 72 is track encoder 2, which turns the Deluge's lower gold knob (mod 0), 8 steps a
// detent, counted as the upper one is: 3 detents (24 steps) clockwise are 12 edges, and 1 counterclockwise (value
// 120) is -4.
TEST(HeadlessEncoders, ATrack2EncoderTurnIsFourEdgesADetentOfTheLowerGoldKnobEitherWay) {
	QuietPush push;
	surface::Link link(push);
	encoders::mod0.clearCenterHold();
	encoders::mod0.take();
	turnPush2Encoder(link, 72, 24);
	pollPins();
	LONGS_EQUAL(12, encoders::mod0.take());
	turnPush2Encoder(link, 72, -8);
	pollPins();
	LONGS_EQUAL(-4, encoders::mod0.take());
}

// Story 16: each turn reaches the Deluge as a matching number of detents. A Push 2 turn arrives whole, so a gold knob
// counts every one of its edges at once, 4 a detent, with no later turn to confirm the last: the lower gold knob's
// first turn, 2 detents (16 steps) clockwise, is 8 edges; 1 detent back (value 120) is -4, 2 more (value 112) -8, and
// 3 clockwise again (24 steps) 12. (CppUTest runs a file's tests last first, so this is the knob's first turn.)
// LONGS_EQUAL, not CHECK_EQUAL: CHECK_EQUAL evaluates a failing actual again to print it, and take() is 0 by then.
TEST(HeadlessEncoders, EveryGoldKnobTurnIsFourEdgesADetentFromTheFirstAndAfterReversing) {
	QuietPush push;
	surface::Link link(push);
	encoders::mod0.clearCenterHold();
	encoders::mod0.take();
	turnPush2Encoder(link, 72, 16);
	pollPins();
	LONGS_EQUAL(8, encoders::mod0.take());
	turnPush2Encoder(link, 72, -8);
	pollPins();
	LONGS_EQUAL(-4, encoders::mod0.take());
	turnPush2Encoder(link, 72, -16);
	pollPins();
	LONGS_EQUAL(-8, encoders::mod0.take());
	turnPush2Encoder(link, 72, 24);
	pollPins();
	LONGS_EQUAL(12, encoders::mod0.take());
}

// A turn asked for while the pins are partway through another, the other way, waits for that one to finish, as a
// hand turning the knob back would: the firmware sees both, and its count, which sums what it saw until taken, is
// their difference. The master encoder (select): 3 detents clockwise (24 steps), 6 of their 12 pin changes polled,
// then 1 detent back (value 120): 2. The upper gold knob: 2 detents clockwise (16 steps, 8 edges), 3 changes polled,
// then 1 back (value 120, -4 edges): 4.
TEST(HeadlessEncoders, ATurnTheOtherWayMidTurnFollowsItAndTheFirmwareSumsThem) {
	QuietPush push;
	surface::Link link(push);
	encoders::select.take();
	turnPush2Encoder(link, 79, 24);
	for (int i = 0; i < 6; i++) {
		encoders::poll_encoder_pins();
	}
	turnPush2Encoder(link, 79, -8);
	pollPins();
	LONGS_EQUAL(2, encoders::select.take());
	encoders::mod1.clearCenterHold();
	encoders::mod1.take();
	turnPush2Encoder(link, 71, 16);
	for (int i = 0; i < 3; i++) {
		encoders::poll_encoder_pins();
	}
	turnPush2Encoder(link, 71, -8);
	pollPins();
	LONGS_EQUAL(4, encoders::mod1.take());
}

// Turns come from another thread (the surface link's, reading the Push 2) while the firmware's thread polls the pins:
// none is lost or counted twice. 30000 turns of the vertical encoder, 1 detent clockwise each, and 1 back after every
// fourth (7500), asked for while the pins are polled, are 22500 detents clockwise once the pins come to rest.
TEST(HeadlessEncoders, TurnsFromAnotherThreadAllReachTheFirmware) {
	constexpr int kTurns = 30000;
	encoders::scrollY.take();
	std::atomic<bool> done{false};
	std::thread surfaceThread([&done] {
		for (int i = 1; i <= kTurns; i++) {
			host_encoder_pins::turn(front_panel::Encoder::SCROLL_Y, 1);
			if (i % 4 == 0) {
				host_encoder_pins::turn(front_panel::Encoder::SCROLL_Y, -1);
			}
		}
		done = true;
	});
	while (!done) {
		encoders::poll_encoder_pins();
	}
	surfaceThread.join();
	// Enough polls for every turn still queued, at one pin change a poll.
	for (int i = 0; i < 4 * (kTurns + kTurns / 4) + 8; i++) {
		encoders::poll_encoder_pins();
	}
	LONGS_EQUAL(kTurns - kTurns / 4, encoders::scrollY.take());
}

// A turn is at most 1000 detents either way, far more than a Push 2 message asks for (63 steps): 5000 clockwise are
// 1000, and the most an int holds counterclockwise is -1000, not an overflow.
TEST(HeadlessEncoders, ATurnIsAtMostAThousandDetentsEitherWay) {
	encoders::scrollX.take();
	host_encoder_pins::turn(front_panel::Encoder::SCROLL_X, 5000);
	for (int i = 0; i < 4 * 1000 + 8; i++) {
		encoders::poll_encoder_pins();
	}
	LONGS_EQUAL(1000, encoders::scrollX.take());
	host_encoder_pins::turn(front_panel::Encoder::SCROLL_X, INT_MIN);
	for (int i = 0; i < 4 * 1000 + 8; i++) {
		encoders::poll_encoder_pins();
	}
	LONGS_EQUAL(-1000, encoders::scrollX.take());
}

// The tempo encoder changes the song's tempo, through the firmware's encoder task (interpretEncodersTask(): the pins'
// poll, then the detents actioned), run as the scheduler runs it, every millisecond. The expected change, from the
// firmware: interpretEncoders() hands the tempo detents to playbackHandler.tempoEncoderAction(), which takes at most one
// a call (it clamps the offset to -1..1); in song (session) view on the OLED, with the fine tempo knob feature on (its
// default: the card holds no settings) and the encoder not pushed, each is commandEditTempoFine(): the tempo rounded
// to a whole BPM, plus or minus 1. A detent's four pin changes take four runs of the task, so each detent is its own
// call, and 3 detents take the card's song from 100 BPM to 103, or to 97 the other way. Needs the card's song.
// The song opens in clip view (a Song's inClipMinderViewOnLoad starts on, and the file doesn't turn it off), where
// the tempo encoder quantizes notes instead, so each test first goes to song view, where the song button's transition
// ends (SessionView::finishedTransitioningHere(): changeRootUI()).
// Song view stays after these tests. No test relies on the order the tests run in: each that needs a view loads the
// song itself (loadHeadlessSong(), whose performLoad() sets the root UI: setUIForLoadedSong()), e.g.
// SurfaceLinkPadPress for clip view.
namespace {
void openTheCardsSongInSongView() {
	bootOnce();
	loadHeadlessSong();
	changeRootUI(&sessionView);
	DOUBLES_EQUAL(100.0, currentSong->calculateBPM(), 0.01);
}
void runEncoderTask() {
	for (int i = 0; i < 64; i++) {
		encoders::interpretEncodersTask();
	}
}
} // namespace

TEST(HeadlessEncoders, TempoEncoderTurnsClockwiseRaiseTheSongsTempoOneBPMADetent) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInSongView();
	QuietPush push;
	surface::Link link(push);
	for (int i = 0; i < 3; i++) {
		turnPush2Encoder(link, 14, 1);
	}
	runEncoderTask();
	DOUBLES_EQUAL(103.0, currentSong->calculateBPM(), 0.01);
}

TEST(HeadlessEncoders, TempoEncoderTurnsCounterclockwiseLowerTheSongsTempoOneBPMADetent) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInSongView();
	QuietPush push;
	surface::Link link(push);
	for (int i = 0; i < 3; i++) {
		turnPush2Encoder(link, 14, -1);
	}
	runEncoderTask();
	DOUBLES_EQUAL(97.0, currentSong->calculateBPM(), 0.01);
}

// The same turns, with the firmware's own scheduler running its tasks (host_main::run()), the encoder task among them
// (deluge.cpp's registerTasks(): every millisecond), for a fifth of a second: 3 detents clockwise take the card's song
// from 100 BPM to 103. The sound card isn't started, so the audio routine finds nothing to render.
TEST(HeadlessEncoders, TempoEncoderTurnsReachTheSongsTempoThroughTheFirmwaresScheduler) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInSongView();
	QuietPush push;
	surface::Link link(push);
	for (int i = 0; i < 3; i++) {
		turnPush2Encoder(link, 14, 1);
	}
	host_main::run(0.2);
	DOUBLES_EQUAL(103.0, currentSong->calculateBPM(), 0.01);
}

int main(int argc, char** argv) {
	host_stop::install(); // first, before any thread starts: SIGTERM, SIGINT and SIGHUP ask for a clean stop
	std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash must not swallow what was printed
	firmware_host::exitWithoutDestroyingTheFirmware(CommandLineTestRunner::RunAllTests(argc, argv));
}

// The surface runner on the Push 2 (HEADLESS_PUSH2_DISPLAY=1 only: it needs the Push 2 plugged in). start() returns
// once the link is plugged into the PIC link, so an OLED frame the firmware queues right after reaches the display:
// one frame from the firmware, sent whole.
TEST_GROUP(SurfaceRunner){};

TEST(SurfaceRunner, AnOledFrameQueuedRightAfterStartReachesThePush2) {
	if (!envFlag("HEADLESS_PUSH2_DISPLAY")) {
		return;
	}
	bootOnce();
	surface::Runner runner;
	runner.start({});
	std::array<uint8_t, 768> image{};
	image[0] = 1;
	enqueueOLEDFrame(image.data());
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	const auto stats = runner.stop();
	CHECK(stats.pushFound);
	CHECK_EQUAL(1, stats.firmwareFrames);
	CHECK(stats.framesSent >= 1);
	CHECK_EQUAL(0, stats.framesFailed);
}

namespace {
// A Push 2 display that takes kFrameSeconds to take each frame, as a busy USB bus might: each frame header's write
// waits that long. Writes from any thread.
class SlowDisplaySink : public surface::DisplaySink {
public:
	static constexpr double kFrameSeconds = 0.2;
	bool write(std::span<uint8_t const> transfer) override {
		if (transfer.size() == surface::kDisplayFrameHeader.size()) {
			std::this_thread::sleep_for(std::chrono::duration<double>(kFrameSeconds));
		}
		writes++;
		return true;
	}
	std::atomic<uint64_t> writes{0};
};
} // namespace

// Ticket l1efivvt: the Push screen on a thread of its own, so the surface runner's pump (presses, releases
// and turns to the firmware, and what the firmware sends back over the PIC link) never waits on a display frame's USB
// transfers. With a display that takes 200 ms a frame, sent again as often as it can be (a forced 60 fps), no two
// pumps are more than 50 ms apart; with the writer on the pump's thread, they would be a frame's time apart. No Push 2
// needed: the display is the slow sink.
TEST(SurfaceRunner, ASlowPush2DisplayNeverHoldsUpThePump) {
	bootOnce();
	SlowDisplaySink* sink = nullptr;
	surface::Runner runner;
	runner.start({.repeatSeconds = 1.0 / 60, .openPush2Display = [&sink]() -> std::unique_ptr<surface::DisplaySink> {
		              auto slow = std::make_unique<SlowDisplaySink>();
		              sink = slow.get();
		              return slow;
	              }});
	std::array<uint8_t, 768> image{};
	image[0] = 1;
	enqueueOLEDFrame(image.data());
	std::this_thread::sleep_for(std::chrono::milliseconds(700));
	const auto stats = runner.stop();
	printf("\nslow push 2 display: %llu frames sent whole, %llu pumps, worst gap between pumps %.1f ms\n",
	       (unsigned long long)stats.framesSent, (unsigned long long)stats.pumps, stats.worstPumpGapSeconds * 1e3);
	CHECK(stats.pushFound);
	CHECK(sink != nullptr);
	CHECK(stats.framesSent >= 1);
	CHECK(stats.pumps >= 10);
	CHECK(stats.worstPumpGapSeconds < 0.05);
}
