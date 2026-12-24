#include "null_card.h"
#include "definitions_cxx.hpp"

#include <cerrno>
#include <pthread.h>
#include <sched.h>

namespace host_audio {

long NullCard::take(Period& period) {
	if (frames_ == 0) {
		cpu_set_t set;
		CPU_ZERO(&set);
		if (cpu_ >= 0 && cpu_ < CPU_SETSIZE) {
			CPU_SET(cpu_, &set);
			pinned_.store(pthread_setaffinity_np(pthread_self(), sizeof set, &set) == 0, std::memory_order_relaxed);
		}
		clock_gettime(CLOCK_MONOTONIC, &start_);
	}
	frames_ += Period::kFrames;
	// Whole seconds, then the rest in nanoseconds: no product that overflows, however long it plays.
	uint64_t const ns = (uint64_t)start_.tv_nsec + frames_ % kSampleRate * 1000000000ull / kSampleRate;
	timespec const due{.tv_sec = start_.tv_sec + (time_t)(frames_ / kSampleRate) + (time_t)(ns / 1000000000ull),
	                   .tv_nsec = (long)(ns % 1000000000ull)};
	timespec now{};
	clock_gettime(CLOCK_MONOTONIC, &now);
	if (now.tv_sec > due.tv_sec || (now.tv_sec == due.tv_sec && now.tv_nsec >= due.tv_nsec)) {
		lateWakeUps_.store(lateWakeUps_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
	}
	else {
		while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &due, nullptr) == EINTR) {}
	}
	period.frames(); // only now: the engine had until the period's time to render it
	return Period::kFrames;
}

} // namespace host_audio
