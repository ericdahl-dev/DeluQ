#include "simulated_time.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "definitions_cxx.hpp"
#include "host_audio.h"
#include "host_realtime.h"
#include "task_scheduler/task_scheduler.h"
#include <algorithm>
#include <ctime>
#include <utility>

extern TaskManager taskManager;

namespace {
constexpr uint64_t kPeriodFrames = 32; // the codec's (codec_ring.h)
constexpr uint64_t kTicksPerSecond = DELUGE_CLOCKS_PER;

uint64_t now = 0;     // in ticks
uint64_t periods = 0; // taken so far
std::function<void()> takeOne;
void (*realIdleHook)(double) = nullptr;

// Each read takes a tick (30 ns): a loop that polls the clock until some time has passed still ends.
uint64_t read() {
	return ++now;
}

// The same for the ring's place, read by the codec's player too: it reads while the firmware's thread waits for it to
// take a period (idle(), below), so never as the time moves.
uint64_t look() {
	return now;
}

std::function<double()> otherThread; // alongside()'s
uint64_t otherThreadAt = 0;

/// Time to this tick, and the card's periods up to it.
void passTo(uint64_t tick) {
	now = std::max(now, tick);
	while ((periods + 1) * kPeriodFrames * kTicksPerSecond / kSampleRate <= now) {
		periods++;
		takeOne();
		// In simulated time the thread never waits for anything. host_main::run() makes it real-time, and the kernel's guard
		// against a real-time thread that spins (host_realtime.h) counts until it sleeps: so a moment's real sleep.
		if (periods % 16 == 0) {
			host_realtime::aboutToSleep();
			timespec const moment{.tv_sec = 0, .tv_nsec = 1000};
			nanosleep(&moment, nullptr);
		}
	}
}

void pass(double seconds) {
	uint64_t const end = now + uint64_t(seconds * double(kTicksPerSecond));
	while (otherThread && otherThreadAt <= end) {
		passTo(otherThreadAt);
		otherThreadAt = now + std::max<uint64_t>(uint64_t(otherThread() * double(kTicksPerSecond)), 1);
	}
	passTo(end);
}

void idle(double secondsUntilDue) {
	// 0: a task is due but held off (TaskManager::idleHook). Something must pass, or nothing ever would.
	pass(std::max(secondsUntilDue, 1e-6));
}
} // namespace

SimulatedTime::SimulatedTime(std::function<void()> takePeriod) {
	now = 0;
	periods = 0;
	takeOne = std::move(takePeriod);
	host_os_timers::setClock(&read);
	host_audio::setClock(&look);
	realIdleHook = std::exchange(taskManager.idleHook, &idle);
}

SimulatedTime::~SimulatedTime() {
	taskManager.idleHook = realIdleHook;
	host_os_timers::setClock(nullptr);
	host_audio::setClock(nullptr);
	takeOne = nullptr;
	otherThread = nullptr;
}

void SimulatedTime::alongside(std::function<double()> step) {
	otherThread = std::move(step);
	otherThreadAt = now;
}

int64_t SimulatedTime::nanoseconds() {
	return int64_t(double(look()) * 1e9 / double(kTicksPerSecond));
}

int64_t SimulatedTime::nanoseconds() {
	return int64_t(double(look()) * 1e9 / double(kTicksPerSecond));
}

void SimulatedTime::run(double seconds) {
	taskManager.start(Time(seconds));
}

void SimulatedTime::spend(double seconds) {
	// A little at a time, so each period is taken at its own time.
	constexpr double kAtATime = 10e-6;
	for (double left = seconds; left > 0; left -= kAtATime) {
		pass(std::min(left, kAtATime));
	}
}
