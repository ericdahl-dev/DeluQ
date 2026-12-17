// The real host clock (host_time.h), for the engine and headless profiles: the host's monotonic clock, from when the
// program started, as the Deluge's timers count from boot. Once start-up has started the running clocks, a thread of
// its own publishes their counters every 100 microseconds, as the firmware polls them where no host code runs, e.g.
// delayMS(), which stops within 8 of the slow timer's 30-microsecond counts of its end. A shared host can hold that
// thread off for milliseconds, so it catches up in steps of at most 7 slow counts, sleeping about 30 microseconds after
// each, so that a poll that keeps running, even on the same core, has the chance to see each one (ADR 0003).
#include "host_clock_adapter.h"
#include "host_time.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include <atomic>
#include <cstdio>
#include <ctime>
#include <pthread.h>
#include <sched.h>
#include <thread>
#include <unistd.h>

namespace {
uint64_t nanoseconds() {
	timespec at{};
	clock_gettime(CLOCK_MONOTONIC, &at);
	return (uint64_t)at.tv_sec * 1000000000ULL + (uint64_t)at.tv_nsec;
}
const uint64_t startedAt = nanoseconds(); // NOLINT(cert-err58-cpp)
// What the publisher has done (publisherStats()), stored by it, read from any thread.
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
std::atomic<bool> publisherStarted{false};
std::atomic<bool> publisherRealtime{false};
std::atomic<uint64_t> publisherCatchUps{0};
std::atomic<int> publisherThread{0};
std::atomic<uint64_t> publisherLongestHold{0};   // host clock ticks
std::atomic<uint64_t> publisherSpunCatchUps{0};
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
} // namespace

namespace host_time {
uint64_t now() {
	// DELUGE_CLOCKS_PER is 33,330,000: 3,333 ticks every 100 microseconds, exactly.
	return (nanoseconds() - startedAt) * (DELUGE_CLOCKS_PER / 10000) / 100000;
}
PublisherStats publisherStats() {
	return {.started = publisherStarted.load(), .realtime = publisherRealtime.load(),
	        .catchUps = publisherCatchUps.load(),
	        .thread = publisherThread.load(),
	        .longestStepMicroseconds = (double)publisherLongestHold.load() * 1e6 / DELUGE_CLOCKS_PER,
	        .spunCatchUps = publisherSpunCatchUps.load()};
}
} // namespace host_time

namespace host_time::adapter {
void runningClocksStarted() {
	static bool publishing = false;
	if (publishing) {
		return;
	}
	publishing = true;
	// The lowest real-time priority, far below the audio thread's 80 and, if the kernel threads an interrupt, its
	// thread's 50: an ordinary thread is held off often enough on the shared board to leave the counters behind (ADR
	// 0003), and this one only stores them, taking no lock and a few microseconds each time. Without the right to it (no rtprio limit), an
	// ordinary thread, said once. It sets its policy itself, not inheriting the starting thread's.
	std::thread([] {
		const sched_param lowestRealtime{.sched_priority = 1};
		if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &lowestRealtime) == 0) {
			publisherRealtime = true;
		}
		else {
			const sched_param ordinary{.sched_priority = 0};
			pthread_setschedparam(pthread_self(), SCHED_OTHER, &ordinary);
			std::fprintf(stderr, "host clock: counter publisher NOT real-time (no SCHED_FIFO; rtprio limit?): on a busy "
			                     "host delayMS() may end early\n");
		}
		publisherThread = gettid();
		publisherStarted = true;
		const timespec hundredMicroseconds{.tv_sec = 0, .tv_nsec = 100000};
		// Each catch-up step is left for 30 us asleep, so that ordinary threads on this core, the firmware's among them,
		// run and see it: a spin would hold them off for the whole catch-up, which they'd then see as one move, the skip
		// the steps are there to prevent (ADR 0003; measured on the UNO Q, 10 us asleep still let them miss a step after
		// ~27% of hold-offs, 20-50 us ~1-5%). A step lasts as long as the sleep really takes (~55-105 us measured);
		// while that's under the 7 slow counts (~215 us) a step publishes, the counter still gains on the host clock. A
		// sleep taking half that or more (~107 us) catches up too slowly, so the rest of that catch-up spins about 10 us
		// a step instead.
		const timespec stepHold{.tv_sec = 0, .tv_nsec = 30000};
		const uint64_t tenMicrosecondsOfTicks = DELUGE_CLOCKS_PER / 100000;
		uint64_t published = now();
		while (true) {
			const uint64_t to = now();
			bool spinning = false;
			int spunSteps = 0;
			for (bool first = true;; first = false) {
				const uint64_t step = largestPublishingStep();
				published = nextPublished(published, to, step);
				publishRunningClocks(published);
				if (published == to) {
					break;
				}
				if (first) {
					publisherCatchUps.fetch_add(1, std::memory_order_relaxed);
				}
				const uint64_t from = now();
				// A whole wrap spun through is ~94 ms or more on the CPU, near the 100 ms at which the spin guard would make
				// this thread ordinary for good (host_realtime.h): one sleep every 1000 spun steps (~10 ms) sets its count
				// back to zero.
				if (spinning && ++spunSteps % 1000 != 0) {
					while (now() - from < tenMicrosecondsOfTicks) {
					}
					continue;
				}
				clock_nanosleep(CLOCK_MONOTONIC, 0, &stepHold, nullptr);
				const uint64_t held = now() - from;
				if (held > publisherLongestHold.load(std::memory_order_relaxed)) {
					publisherLongestHold.store(held, std::memory_order_relaxed);
				}
				if (held >= step / 2) {
					spinning = true;
					publisherSpunCatchUps.fetch_add(1, std::memory_order_relaxed);
				}
			}
			clock_nanosleep(CLOCK_MONOTONIC, 0, &hundredMicroseconds, nullptr);
		}
	}).detach();
}
} // namespace host_time::adapter
