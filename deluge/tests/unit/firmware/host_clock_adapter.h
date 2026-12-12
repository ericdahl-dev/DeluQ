// What host_time.cpp asks of the host clock's adapter, and offers it (host_time.h): the adapter's side of the seam.
#pragma once

namespace host_time::adapter {
// The adapter's: start-up has started the running clocks (setupRunningClock()), whose counters the firmware polls,
// e.g. in delayMS(), where no host code runs: the adapter keeps them current from then on.
void runningClocksStarted();

// host_time.cpp's: writes each running clock's counter from the host clock. Only the running clocks' counters, which
// the firmware only reads, so it's safe from any thread.
void publishRunningClocks();
// host_time.cpp's: every timer and interrupt as before start-up set any up. Stepped only (host_time::reset()): the
// real host clock's publisher may be running, and nothing resets under it.
void resetTimers();
} // namespace host_time::adapter
