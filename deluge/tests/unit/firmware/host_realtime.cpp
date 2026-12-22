#include "host_realtime.h"
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace host_realtime {
namespace {
// Written by the SIGXCPU handler, or read by it: lock-free.
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
std::atomic<bool> gotRealtime{false};
std::atomic<int> firmwareThread{0}; ///< Its thread id while it is a guarded real-time thread, else 0
std::atomic<bool> gaveUp{false};    ///< The guard made it ordinary, and it hasn't slept since
std::atomic<uint32_t> timesGivenUp{0};
std::atomic<uint32_t> othersGivenUp{0};
std::atomic<uint32_t> midiWriterGivenUp{0}; ///< Not reset by a FirmwareThread: the writer lives longer
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
static_assert(std::atomic<bool>::is_always_lock_free && std::atomic<int>::is_always_lock_free
              && std::atomic<uint32_t>::is_always_lock_free);

// The kernel's own calls, as the handler needs them: glibc's wrappers aren't all on the async-signal-safe list. The
// kernel's struct rlimit64 is two 64-bit numbers, also for a 32-bit program.
struct Limit {
	uint64_t soft;
	uint64_t hard;
};
bool readSpinLimit(Limit& limit) {
	return syscall(SYS_prlimit64, 0, RLIMIT_RTTIME, nullptr, &limit) == 0;
}
/// Sets the soft limit and leaves the hard one.
bool setSpinLimit(uint64_t soft) {
	Limit limit{};
	if (!readSpinLimit(limit)) {
		return false;
	}
	limit.soft = soft;
	return syscall(SYS_prlimit64, 0, RLIMIT_RTTIME, &limit, nullptr) == 0;
}
/// The calling thread's policy. SCHED_RESET_ON_FORK: threads it starts are ordinary.
bool setPolicy(int policy, int priority) {
	sched_param const param{.sched_priority = priority};
	return syscall(SYS_sched_setscheduler, 0, policy, &param) == 0;
}
bool makeFirmwareRealtime() {
	return setPolicy(SCHED_FIFO | SCHED_RESET_ON_FORK, kFirmwarePriority);
}

// SIGXCPU: the kernel's tick, interrupting a real-time thread past the limit, sends it to the process, and to the
// thread it interrupted first, so the calling thread is the one that spins. Made ordinary with SCHED_RESET_ON_FORK
// kept: without CAP_SYS_NICE the kernel refuses to clear that flag once set (EPERM), and the thread would stay
// real-time. The kernel has also raised the soft limit by a second; it is set back here, whichever thread it was, but
// only if that thread is ordinary now (else the next tick would send the signal again).
void giveUpRealtime(int /*signal*/) {
	int const savedErrno = errno;
	if (setPolicy(SCHED_OTHER | SCHED_RESET_ON_FORK, 0)) {
		if (int(syscall(SYS_gettid)) == firmwareThread.load(std::memory_order_relaxed)) {
			timesGivenUp.fetch_add(1, std::memory_order_relaxed);
			gaveUp.store(true, std::memory_order_relaxed);
		}
		else {
			othersGivenUp.fetch_add(1, std::memory_order_relaxed);
		}
		if (firmwareThread.load(std::memory_order_relaxed) != 0) { // not once the earlier limit is back
			setSpinLimit(kSpinLimitMicroseconds);
		}
	}
	errno = savedErrno;
}

/// The handler first: SIGXCPU's default action ends the process. It stays for the rest of the process's life, so a
/// signal still on its way when the limit is lifted ends nothing.
bool setGuard(uint64_t& earlierSpinLimit) {
	struct sigaction action {};
	action.sa_handler = &giveUpRealtime;
	action.sa_flags = SA_RESTART;
	sigemptyset(&action.sa_mask);
	sigset_t spinSignal;
	sigemptyset(&spinSignal);
	sigaddset(&spinSignal, SIGXCPU);
	Limit limit{};
	if (sigaction(SIGXCPU, &action, nullptr) != 0 || pthread_sigmask(SIG_UNBLOCK, &spinSignal, nullptr) != 0
	    || !readSpinLimit(limit)) {
		return false;
	}
	// Past the hard limit the kernel kills the process, so one this near leaves the handler no time.
	if (limit.hard < 2 * kSpinLimitMicroseconds) {
		errno = EPERM;
		return false;
	}
	earlierSpinLimit = limit.soft;
	return setSpinLimit(kSpinLimitMicroseconds);
}

void sayOnce(char const* what) {
	static bool said = false;
	if (!said) {
		said = true;
		std::fprintf(stderr, "firmware thread NOT real-time (%s: %s): on a busy host the audio routine may be held off\n",
		             what, std::strerror(errno));
	}
}
} // namespace

FirmwareThread::FirmwareThread() : earlierPolicy_(sched_getscheduler(0)) {
	sched_param param{};
	sched_getparam(0, &param);
	earlierPriority_ = param.sched_priority;
	if (firmwareThread != 0) { // made while another is real-time: that one's thread, guard and stats stay
		return;
	}
	gotRealtime = false;
	gaveUp = false;
	timesGivenUp = 0;
	othersGivenUp = 0;
	char const* const wanted = std::getenv("HEADLESS_REALTIME");
	if (wanted != nullptr && std::strcmp(wanted, "0") == 0) {
		return;
	}
	if (!setGuard(earlierSpinLimit_)) {
		sayOnce("no guard against spinning");
		return;
	}
	firmwareThread = gettid();
	if (!makeFirmwareRealtime()) {
		sayOnce("no SCHED_FIFO; rtprio limit?");
		firmwareThread = 0;
		setSpinLimit(earlierSpinLimit_);
		return;
	}
	realtime_ = true;
	gotRealtime = true;
}

FirmwareThread::~FirmwareThread() {
	if (!realtime_) {
		return;
	}
	// The earlier policy, with the flag if the kernel won't clear it: on an ordinary thread it changes nothing here.
	if (!setPolicy(earlierPolicy_, earlierPriority_)) {
		setPolicy(earlierPolicy_ | SCHED_RESET_ON_FORK, earlierPriority_);
	}
	firmwareThread = 0;
	gaveUp = false;
	setSpinLimit(earlierSpinLimit_);
}

void aboutToSleep() {
	if (!gaveUp.load(std::memory_order_relaxed)) {
		return;
	}
	gaveUp.store(false, std::memory_order_relaxed); // first: the guard may take it back at once
	if (!makeFirmwareRealtime()) {
		gotRealtime = false;
		sayOnce("given up for spinning, and not given back");
	}
}

namespace {
thread_local bool midiWriterRealtime = false; ///< What becomeMidiWriter() last made this thread
thread_local int midiWriterTurnedOff = -1;    ///< HEADLESS_REALTIME=0, read once per thread (-1: not yet)
/// What becomeMidiWriter() says while real-time: made once, and short enough to be copied without allocating.
std::string const& midiWriterHow() {
	static std::string const how = "SCHED_FIFO " + std::to_string(kMidiWriterPriority);
	return how;
}
int myPolicy() {
	return sched_getscheduler(0) & ~SCHED_RESET_ON_FORK;
}
/// This thread ordinary, if it isn't: false, how saying why (and if it couldn't be).
bool midiWriterOrdinary(std::string why, std::string& how) {
	if (myPolicy() != SCHED_OTHER && !setPolicy(SCHED_OTHER | SCHED_RESET_ON_FORK, 0)) {
		why += std::string("; and it couldn't be made ordinary: ") + std::strerror(errno);
	}
	midiWriterRealtime = false;
	how = std::move(why);
	return false;
}
} // namespace

bool becomeMidiWriter(std::string& how) {
	if (midiWriterTurnedOff < 0) {
		char const* const wanted = std::getenv("HEADLESS_REALTIME");
		midiWriterTurnedOff = wanted != nullptr && std::strcmp(wanted, "0") == 0 ? 1 : 0;
	}
	if (midiWriterTurnedOff == 1) {
		return midiWriterOrdinary("HEADLESS_REALTIME=0", how);
	}
	if (midiWriterRealtime && myPolicy() != SCHED_FIFO) {
		// The guard's doing (giveUpRealtime()): it ran 100 ms without sleeping. Said; real-time again at the next ask.
		midiWriterRealtime = false;
		midiWriterGivenUp.fetch_add(1, std::memory_order_relaxed);
		how = "given up by the spin guard: it ran 100 ms without sleeping";
		return false;
	}
	// Only while the firmware's thread is real-time, guarded, itself (FirmwareThread: while the main loop runs).
	if (firmwareThread.load(std::memory_order_relaxed) == 0 || !gotRealtime.load(std::memory_order_relaxed)) {
		return midiWriterOrdinary("the engine's thread isn't real-time", how);
	}
	if (midiWriterRealtime) {
		how = midiWriterHow(); // the usual answer, every second: no allocation
		return true;
	}
	// The kernel's own answer to whether the sound card's priority is allowed: asked for, then come down from (coming
	// down is always allowed), on this thread, for a moment.
	if (!setPolicy(SCHED_FIFO | SCHED_RESET_ON_FORK, kAudioPriority)) {
		return midiWriterOrdinary(std::string("not allowed (SCHED_FIFO ") + std::to_string(kAudioPriority) + ": "
		                              + std::strerror(errno) + "; rtprio limit?)",
		                          how);
	}
	if (!setPolicy(SCHED_FIFO | SCHED_RESET_ON_FORK, kMidiWriterPriority)) {
		return midiWriterOrdinary(std::string("SCHED_FIFO ") + std::to_string(kMidiWriterPriority)
		                              + " refused: " + std::strerror(errno),
		                          how);
	}
	midiWriterRealtime = true;
	how = midiWriterHow();
	return true;
}

Stats stats() {
	return {.realtime = gotRealtime,
	        .timesGivenUp = timesGivenUp,
	        .othersGivenUp = othersGivenUp,
	        .midiWriterGivenUp = midiWriterGivenUp};
}
} // namespace host_realtime
