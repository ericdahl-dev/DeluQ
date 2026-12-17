// The firmware's thread at a real-time priority while the main loop runs, and the guard that takes it back if it spins
// (ADR 0009). Since the main loop sleeps between tasks (engine patch 0006), an ordinary firmware thread is one the
// kernel preempts halfway through the audio routine, for milliseconds on a busy board.
//
// The real-time threads, highest first: the sound card's (80, host_audio_alsa.cpp), the kernel's threaded interrupts
// (50), the firmware's (40), PipeWire's (20), the counter publisher's (1, ADR 0003). Everything else is ordinary.
//
// The guard: part of the firmware still polls without sleeping (TaskManager::yield()'s idle loop, as while a song
// loads), and a real-time thread that polls keeps every ordinary thread off its core. The kernel counts the CPU time a
// real-time thread uses without blocking (RLIMIT_RTTIME) and sends SIGXCPU when it passes kSpinLimitMicroseconds; the
// handler makes the spinning thread ordinary at once. The firmware's is made real-time again when it next sleeps.
#pragma once
#include <cstdint>

namespace host_realtime {
/// The firmware's thread's SCHED_FIFO priority.
constexpr int kFirmwarePriority = 40;
/// The CPU time a real-time thread may use without blocking before it is made ordinary.
constexpr uint64_t kSpinLimitMicroseconds = 100'000;

/// The calling thread is the firmware's, real-time for as long as this lives; then it is as it was before. One at a
/// time, made and destroyed on the same thread; one made while another is real-time does nothing. Threads started from it are ordinary. Where real-time isn't permitted
/// (no rtprio limit), or the guard can't be set up, the thread stays as it is, which is said once on stderr;
/// HEADLESS_REALTIME=0 in the environment leaves it as it is too.
class FirmwareThread {
public:
	FirmwareThread();
	~FirmwareThread();
	FirmwareThread(FirmwareThread const&) = delete;
	FirmwareThread& operator=(FirmwareThread const&) = delete;

private:
	int earlierPolicy_;
	int earlierPriority_;
	uint64_t earlierSpinLimit_ = 0;
	bool realtime_ = false;
};

/// The firmware's thread calls this just before it sleeps: if the guard made it ordinary, it is real-time again. (Just
/// before: waking from a sleep as a real-time thread is what sets the kernel's count back to zero.) Otherwise it costs
/// one read of a flag.
void aboutToSleep();

/// The current FirmwareThread's, or the last one's. From any thread.
struct Stats {
	bool realtime;          ///< It got SCHED_FIFO
	uint32_t timesGivenUp;  ///< Times the guard made the firmware's thread ordinary, for spinning
	uint32_t othersGivenUp; ///< Times it made another real-time thread ordinary, which then stays so
};
Stats stats();
} // namespace host_realtime
