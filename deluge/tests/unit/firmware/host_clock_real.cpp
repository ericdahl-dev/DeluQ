// The real host clock (host_time.h), for the engine and headless profiles: the host's monotonic clock, from when the
// program started, as the Deluge's timers count from boot. On 32-bit ARM Linux (the UNO Q) it is the ARM generic timer's
// virtual counter (CNTVCT), read in user space and converted with a multiply and a shift (host_clock_scale.h): there a
// clock_gettime() is a system call and dividing its count a libgcc call, together about a quarter of the firmware
// thread (Dex 5t3ww5ls). It falls back to clock_gettime() where the counter can't be read or its rate isn't right;
// other hosts (the PC's x86, a Mac) keep clock_gettime(), which their vDSO answers without a system call.
#include "host_clock_scale.h"
#include "host_time.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include <csetjmp>
#include <csignal>
#include <cstdio>
#include <ctime>

namespace {
uint64_t nanoseconds() {
	timespec at{};
	clock_gettime(CLOCK_MONOTONIC, &at);
	return (uint64_t)at.tv_sec * 1000000000ULL + (uint64_t)at.tv_nsec;
}
#if defined(__arm__) && defined(__linux__)
// The generic timer's virtual count (CNTVCT), 64 bits. The ISB keeps the read from running ahead of the code before it,
// so a thread never reads an earlier count after a later one (as the kernel's vDSO reads it).
uint64_t counterNow() {
	uint64_t counts = 0;
	asm volatile("isb\n\tmrrc p15, 1, %Q0, %R0, c14" : "=r"(counts) : : "memory");
	return counts;
}
// How fast it says it counts (CNTFRQ), as firmware set it.
uint32_t counterHz() {
	uint32_t hz = 0;
	asm volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(hz));
	return hz;
}
sigjmp_buf counterUnreadable; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
void counterTrapped(int /*signal*/) {
	siglongjmp(counterUnreadable, 1);
}
// The clock, fixed once at start-up, before any thread reads it: which one, its scale to ticks, and where it stood.
struct Clock {
	host_time::scale::Source source;
	host_time::scale::Scale scale;
	uint64_t startedAt;
};
Clock start() {
	using host_time::scale::Source;
	// A kernel that doesn't let user space read the counter (CNTKCTL) raises SIGILL: caught here, once.
	struct sigaction trap {};
	struct sigaction before {};
	trap.sa_handler = counterTrapped;
	sigemptyset(&trap.sa_mask);
	sigaction(SIGILL, &trap, &before);
	// volatile: set between sigsetjmp() and a SIGILL's siglongjmp().
	volatile bool readable = false;
	volatile uint64_t reportedHz = 0;
	if (sigsetjmp(counterUnreadable, 1) == 0) {
		reportedHz = counterHz();
		(void)counterNow();
		readable = true;
	}
	sigaction(SIGILL, &before, nullptr);
	// Its rate, timed against the monotonic clock over 2 ms, each end's counter read between two monotonic reads and
	// timed at their midpoint. A hold-off at an end (a busy board) can still put it 1% out: up to three tries.
	auto timedCounter = [](uint64_t& ns) {
		const uint64_t before = nanoseconds();
		const uint64_t counts = counterNow();
		ns = before + (nanoseconds() - before) / 2;
		return counts;
	};
	uint64_t measuredHz = 0;
	Source source = Source::monotonic;
	for (int attempt = 0; attempt < 3 && source == Source::monotonic && readable && reportedHz != 0; attempt++) {
		uint64_t fromNs = 0;
		uint64_t toNs = 0;
		const uint64_t fromCounts = timedCounter(fromNs);
		const timespec twoMilliseconds{.tv_sec = 0, .tv_nsec = 2000000};
		clock_nanosleep(CLOCK_MONOTONIC, 0, &twoMilliseconds, nullptr);
		const uint64_t counts = timedCounter(toNs) - fromCounts;
		measuredHz = toNs == fromNs ? 0 : counts * 1000000000ULL / (toNs - fromNs);
		source = host_time::scale::choose(readable, reportedHz, measuredHz);
	}
	if (source == Source::counter) {
		std::fprintf(stderr, "host clock: the ARM counter (CNTVCT, %llu Hz, counted %llu Hz), read in user space\n",
		             (unsigned long long)reportedHz, (unsigned long long)measuredHz);
		return {.source = Source::counter,
		        .scale = host_time::scale::between(reportedHz, DELUGE_CLOCKS_PER),
		        .startedAt = counterNow()};
	}
	std::fprintf(stderr,
	             "host clock: the ARM counter %s (says %llu Hz, counted %llu Hz): on clock_gettime() (a system call "
	             "a read)\n",
	             readable ? "isn't counting as it says" : "can't be read", (unsigned long long)reportedHz,
	             (unsigned long long)measuredHz);
	return {.source = Source::monotonic,
	        .scale = host_time::scale::between(1000000000, DELUGE_CLOCKS_PER),
	        .startedAt = nanoseconds()};
}
// Until start-up has run start(), a read is 0 on the monotonic clock (constant-initialized, so before any other
// translation unit's static initialization): never the counter, which might trap, nor a shift of 0.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): written only here, before any thread starts
Clock hostClock{.source = host_time::scale::Source::monotonic, .scale = {.multiplier = 0, .shift = 1}, .startedAt = 0};
[[maybe_unused]] const bool hostClockStarted = (hostClock = start(), true); // NOLINT(cert-err58-cpp)
#else
const uint64_t startedAt = nanoseconds(); // NOLINT(cert-err58-cpp)
#endif
} // namespace

namespace host_time {
uint64_t now() {
#if defined(__arm__) && defined(__linux__)
	const uint64_t at = hostClock.source == scale::Source::counter ? counterNow() : nanoseconds();
	return scale::apply(at - hostClock.startedAt, hostClock.scale);
#else
	// DELUGE_CLOCKS_PER is 33,330,000: 3,333 ticks every 100 microseconds, exactly.
	return (nanoseconds() - startedAt) * (DELUGE_CLOCKS_PER / 10000) / 100000;
#endif
}
} // namespace host_time
