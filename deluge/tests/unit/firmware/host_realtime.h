// The firmware's thread at a real-time priority while the main loop runs, and the guard that takes it back if it spins
// (ADR 0009). Since the main loop sleeps between tasks (engine patch 0006), an ordinary firmware thread is one the
// kernel preempts halfway through the audio routine, for milliseconds on a busy board.
//
// The real-time threads, highest first: the sound card's (80, host_audio_alsa.cpp), the kernel's threaded interrupts
// (50), the card reader's (45, host_card.cpp), the firmware's (40), USB MIDI out's writer (30, becomeMidiWriter()), PipeWire's (20), the counter publisher's
// (1, ADR 0003). Everything else is ordinary (the surface runner's, the Push's).
//
// The guard: part of the firmware still polls without sleeping (TaskManager::yield()'s idle loop, as while a song
// loads), and a real-time thread that polls keeps every ordinary thread off its core. The kernel counts the CPU time a
// real-time thread uses without blocking (RLIMIT_RTTIME) and sends SIGXCPU when it passes kSpinLimitMicroseconds; the
// handler makes the spinning thread ordinary at once. The firmware's is made real-time again when it next sleeps.
#pragma once
#include <cstdint>
#include <string>

namespace host_realtime {
/// The firmware's thread's SCHED_FIFO priority.
constexpr int kFirmwarePriority = 40;
/// The sound card's thread's (host_audio_alsa.cpp).
constexpr int kAudioPriority = 80;
/// The card reader's (card_reader.h, host_card.cpp): above the firmware's thread, which may wait on a sample cluster's
/// read without sleeping, so the reader gets the core it waits on; it blocks on the card nearly all the time.
constexpr int kCardReaderPriority = 45;
/// PipeWire's own (RR 20, set by PipeWire, not here): the MIDI writer ranks above it.
constexpr int kPipeWirePriority = 20;
/// USB MIDI out's writer's (usb_midi_out.h): below the firmware's thread, which queues the MIDI it sends, above every
/// ordinary thread, so a busy board doesn't hold the MIDI clock up.
constexpr int kMidiWriterPriority = 30;
static_assert(1 < kPipeWirePriority && kPipeWirePriority < kMidiWriterPriority
              && kMidiWriterPriority < kFirmwarePriority && kFirmwarePriority < kAudioPriority);
static_assert(kFirmwarePriority < kCardReaderPriority && kCardReaderPriority < kAudioPriority);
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

/// The calling thread, the MIDI writer's, made what it should be now; called again and again (about every second).
/// Real-time, SCHED_FIFO kMidiWriterPriority (threads it starts are ordinary), only while the firmware's thread is
/// real-time and guarded (a FirmwareThread: while the main loop runs), and only where the sound card's priority is
/// allowed too: so it never outranks a thread meant to rank above it (Dex zlsz5mer). Otherwise ordinary. Made
/// ordinary by the spin guard, it says so (how) once, and is real-time again at the next call. Whether it is
/// real-time; how says what it got, or why not. HEADLESS_REALTIME=0 leaves it ordinary.
bool becomeMidiWriter(std::string& how);

/// The current FirmwareThread's, or the last one's. From any thread.
struct Stats {
	bool realtime;          ///< It got SCHED_FIFO
	uint32_t timesGivenUp;  ///< Times the guard made the firmware's thread ordinary, for spinning
	uint32_t othersGivenUp; ///< Times it made another real-time thread ordinary, which then stays so
	uint32_t midiWriterGivenUp; ///< Of those, the MIDI writer's, as becomeMidiWriter() found (for the whole run)
};
Stats stats();
} // namespace host_realtime
