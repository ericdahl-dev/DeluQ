// What host_time.cpp asks of the host clock's adapter, and offers it (host_time.h): the adapter's side of the seam.
#pragma once
#include <cstdint>

namespace host_time::adapter {
// The adapter's: start-up has started the running clocks (setupRunningClock()), whose counters the firmware polls,
// e.g. in delayMS(), where no host code runs: the adapter keeps them current from then on.
void runningClocksStarted();

// host_time.cpp's: writes each running clock's counter as it was at this host clock time. Only the running clocks'
// counters, which the firmware only reads, so it's safe from any thread.
void publishRunningClocks(uint64_t at);
// host_time.cpp's: the most the host clock may move between two publishes so that no running clock's counter moves 8
// counts or more, the window delayMS() ends in: 7 counts of the slowest running clock (0 while none runs).
uint64_t largestPublishingStep();
// host_time.cpp's: the next host clock time for the adapter to publish, on its way from the one it last published to
// the one it's at, moving at most step (largestPublishingStep(): 7 slow counts) at a time, after skipping any whole
// wraps of the slow counter, which no counter shows; a step of 0, no limit.
uint64_t nextPublished(uint64_t published, uint64_t to, uint64_t step);
// host_time.cpp's: every timer and interrupt as before start-up set any up. Stepped only (host_time::reset()): the
// real host clock's publisher may be running, and nothing resets under it.
void resetTimers();
} // namespace host_time::adapter
