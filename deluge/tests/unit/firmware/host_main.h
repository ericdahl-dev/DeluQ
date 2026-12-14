// The firmware's start-up and main loop on a Linux host, headless (the headless profile): deluge.cpp's deluge_main()
// without its hardware set-up, then the firmware's own task scheduler (OSLikeStuff/task_scheduler) in this thread.
#pragma once
#include <cstdint>

namespace host_main {
// Starts the firmware as deluge_main() does, without the hardware: settings, the audio engine, the blank song.
void boot();
// Runs the firmware's tasks (deluge.cpp's registerTasks()) on its task scheduler, in this thread, for this long, or
// until a stop is asked for (host_stop.h), within a tenth of a second of it. Returns how long it ran, in seconds.
double run(double seconds);

// How long the audio routine (AudioEngine::routine_task) took, each time the scheduler ran it, since the last reset:
// how many calls, their total, and the longest one, in seconds of the host's monotonic clock.
struct AudioRoutineTiming {
	uint64_t calls;
	double seconds;
	double worstSeconds;
};
AudioRoutineTiming audioRoutineTiming();
void resetAudioRoutineTiming();
// From any thread: the time the audio routine has taken in all, since the program started (never reset), in seconds.
// The HDMI status line's AUDIO LOAD is its share of real time. The scheduler no longer runs the routine again whenever
// it is idle (engine patch 0006), so this is the routine's scheduled calls only: its renders, and its checks for room
// to render, at most one per back-off (8 samples), when the DMA hasn't moved on enough.
double audioRoutineSeconds();
} // namespace host_main
