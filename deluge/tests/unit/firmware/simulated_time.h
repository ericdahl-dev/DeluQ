// Simulated time, for tests of what the engine does by the clock (SimulatedTime, below): the task scheduler's clock moves
// only as the scheduler idles, by just as long as it asked to, and the test's sound card takes each period as that time
// comes. The firmware's code takes no time at all, but what a test says it does (spend()). So a test sees the engine's own timing, the same on any machine:
// however long the machine holds the thread off, or a render takes there, no period is played meanwhile. What it can't
// see is real time: whether a render is fast enough, or the thread wakes when it asked to. Those are for the board.
//
// Only the OS timers (host_clock.cpp), which the scheduler keeps its clock on and the engine times its renders by, and
// the times of the ring's place (host_audio::setClock()) are simulated. The MTU2 timers (host_time.h) stay on the host clock.
#pragma once
#include <cstdint>
#include <functional>

namespace host_os_timers {
/// Makes the OS timers count this clock, in ticks of DELUGE_CLOCKS_PER a second, from where they stand; null: the host
/// clock again. The firmware's thread, with no other thread reading them.
void setClock(uint64_t (*ticks)());
} // namespace host_os_timers

/// While one exists, time is simulated. The firmware must have started, and its main loop run once (host_main::run()
/// registers the tasks). The thread that made it is the firmware's.
class SimulatedTime {
public:
	/// takePeriod: the sound card's next period, called each time 32 frames' time has passed.
	explicit SimulatedTime(std::function<void()> takePeriod);
	~SimulatedTime();
	SimulatedTime(SimulatedTime const&) = delete;
	SimulatedTime& operator=(SimulatedTime const&) = delete;

	/// The time now, in nanoseconds, from any thread that runs while time stands still (the card's player's, say).
	static int64_t nanoseconds();

	/// Another thread of the machine, one that does a little and sleeps: step is called when its time comes, by the thread
	/// that made this while the firmware's idles, and says in how many seconds to call it next. Null: none any more. One
	/// at a time.
	void alongside(std::function<double()> step);

	/// Runs the firmware's main loop for this long, in simulated time.
	void run(double seconds);
	/// From a task, or between slices of the main loop: the firmware's thread busy for this long. The card plays on.
	void spend(double seconds);
};
