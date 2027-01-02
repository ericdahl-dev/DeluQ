// The firmware's start-up and main loop on a Linux host, headless (the headless profile): deluge.cpp's deluge_main()
// without its hardware set-up, then the firmware's own task scheduler (OSLikeStuff/task_scheduler) in this thread.
#pragma once
#include "late_moment.h"
#include <cstdint>
#include <functional>
#include <optional>

namespace host_main {
// Starts the firmware as deluge_main() does, without the hardware: settings, the audio engine, the blank song.
void boot();
// Runs the firmware's tasks (deluge.cpp's registerTasks()) on its task scheduler, in this thread, for this long, or
// until a stop is asked for (host_stop.h), within a tenth of a second of it. Returns how long it ran, in seconds.
// With no time limit (infinity: the engine service's way, Dex drxaap06) only a stop ends it.
// betweenSlices, if given, is called on this thread after each tenth of a second of the loop, with no task running:
// the place for the host's own housekeeping beside the firmware (the sound card looked for again, a line in the log).
// It must be short: the audio routine waits for it. It runs just before, so the ring is full, and first thing after.
// inAWait, if given, is called in its place, as often, while a slice doesn't end because one of the firmware's tasks waits
// inside it: a loaded song for the playing one's loop to end, a stem export for each stem. That task is then halfway through
// what it does, a song's load say, so not all that is right between slices is right here: nothing that uses the card. It
// isn't called while the card is used. A stop asked for in such a wait ends it: the song loaded comes up stopped, the
// export is canceled.
double run(double seconds, std::function<void()> const& betweenSlices = nullptr,
           std::function<void()> const& inAWait = nullptr);
// The firmware's thread, while no task runs: the audio routine now, not when the scheduler gets to it. run() calls it
// before and after betweenSlices.
void audioRoutineNow();
// The same, if it hasn't run for 0.2 ms. For work between slices that takes longer than that: called between its pieces,
// the ring stays full. With 2 of its 4 periods gone, the engine takes itself for overloaded and culls a voice.
void audioRoutineIfDue();
// The firmware's thread: whether the host has work between slices that wants them often (the share sync's steps,
// share_sync_engine.h; the firmware's timer while there is no sound card, no_card_timer.h): then a slice is 5 ms, not a
// tenth of a second, until it is set back.
void hurry(bool often);

// How long the audio routine (AudioEngine::routine_task) took, each time the scheduler ran it, since the last reset:
// how many calls, their total, and the longest one, in seconds of the host's monotonic clock. And the longest gap
// between the end of one call and the start of the next (1bh1qsw7), with the firmware thread's CPU time in it: nothing
// is rendered in a gap, so one near the ring's 2.9 ms makes the engine late however short the calls are. CPU time near
// the gap means other work on the thread (another task, the host's work between slices); well under it, the thread
// was held off or asleep. A gap that spans a reset counts in the period it ends in.
struct AudioRoutineTiming {
	uint64_t calls;
	double seconds;
	double worstSeconds;
	double longestGapSeconds;
	double longestGapCpuSeconds;
};
AudioRoutineTiming audioRoutineTiming();
void resetAudioRoutineTiming();
// The first late period from now on, and the audio routine call that held the engine up (late_moment.h). noticed is called
// once, at the end of the call it is noticed at, on the firmware's thread and inside the audio routine's task: it may
// neither wait nor allocate. Null ends the watch; what was found stays until the next one starts.
void watchForLate(std::function<void()> noticed);
std::optional<late_moment::Moment> const& firstLate();
// From any thread: the time the audio routine has taken in all, since the program started (never reset), in seconds.
// The HDMI status line's AUDIO LOAD is its share of real time. The scheduler no longer runs the routine again while
// start() is idle (engine patch 0006; yield()'s idle loop, as when a song loads, still does), so this is mostly its
// renders, plus at most one check for room to render per back-off (8 samples) when the DMA hasn't moved on enough.
// Calls from inside other tasks (routineWithClusterLoading()) count too; a call from inside the routine itself counts
// as part of the call it is in.
double audioRoutineSeconds();
// The voice benchmark's hooks (../bench, hfb41yd4), on the firmware's thread around each audio routine call the
// scheduler makes, routineWithClusterLoading()'s too: before it, and after it with how long it took on the host's
// monotonic clock. Null for none (the default).
void setAudioRoutineHooks(void (*before)(), void (*after)(double tookSeconds));
// The hooks set now, so a test can wrap the benchmark's and put them back.
struct AudioRoutineHooks {
	void (*before)();
	void (*after)(double tookSeconds);
};
AudioRoutineHooks audioRoutineHooks();
} // namespace host_main
