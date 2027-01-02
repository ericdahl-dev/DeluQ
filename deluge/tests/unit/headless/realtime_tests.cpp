// The firmware's thread is real-time while the main loop runs (host_realtime.h, Dex 45gorohk, ADR 0009): below the
// sound card's thread, above every ordinary one, so nothing ordinary preempts the audio routine halfway. What each test
// expects is the kernel's own answer (sched_getscheduler()) from inside a task, as the scheduler runs it.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "host_main.h"
#include "host_realtime.h"
#include "scheduler_api.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <sched.h>
#include <string>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace {
struct Scheduling {
	int policy = -1;
	int priority = -1;
};
/// The calling thread's, as the kernel has it, without the flag that only says what its children get.
Scheduling myScheduling() {
	sched_param param{};
	sched_getparam(0, &param);
	return {.policy = sched_getscheduler(0) & ~SCHED_RESET_ON_FORK, .priority = param.sched_priority};
}
/// Whether this process may have a real-time thread as high as the sound card's (80), tried on a thread of its own.
bool mayBeRealtime() {
	bool may = false;
	std::thread([&may] {
		sched_param const param{.sched_priority = 80};
		may = sched_setscheduler(0, SCHED_FIFO, &param) == 0;
	}).join();
	return may;
}
bool soundCardNamed() {
	char const* const device = std::getenv("HEADLESS_AUDIO");
	return device != nullptr && *device != '\0';
}
/// Says why a test that needs real-time rights does nothing here. With a sound card named it's the board, which must
/// have them: the test fails.
bool skippedWithoutRights() {
	if (mayBeRealtime()) {
		return false;
	}
	CHECK_TEXT(!soundCardNamed(), "a sound card is named (HEADLESS_AUDIO), so this is the board: it must allow real-time "
	                              "threads (check the rtprio limit)");
	std::printf("\nskipped: no real-time rights here (ulimit -r under 80)\n");
	return true;
}

Scheduling inTask; ///< What a task saw
void noteMyScheduling() {
	inTask = myScheduling();
}
} // namespace

TEST_GROUP(HeadlessRealtime) {
	std::string earlierWanted;
	bool wasSet = false;
	void setup() override {
		bootOnce();
		inTask = {};
		// A run compared with HEADLESS_REALTIME=0 tests the same.
		char const* const wanted = std::getenv("HEADLESS_REALTIME");
		wasSet = wanted != nullptr;
		earlierWanted = wasSet ? wanted : "";
		unsetenv("HEADLESS_REALTIME");
	}
	void teardown() override {
		if (wasSet) {
			setenv("HEADLESS_REALTIME", earlierWanted.c_str(), 1);
		}
		else {
			unsetenv("HEADLESS_REALTIME");
		}
	}
};

TEST(HeadlessRealtime, TheMainLoopsThreadIsRealtimeBelowTheSoundCardsWhileItRunsAndAsBeforeAfter) {
	if (skippedWithoutRights()) {
		return;
	}
	Scheduling const before = myScheduling();
	addOnceTask(&noteMyScheduling, 0, 0.01, "note scheduling", RESOURCE_NONE);
	host_main::run(0.1);
	Scheduling const after = myScheduling();
	CHECK_EQUAL(SCHED_FIFO, inTask.policy);
	CHECK(inTask.priority > 20); // above PipeWire's threads
	CHECK(inTask.priority < 50); // below the kernel's interrupt threads, and so the sound card's thread at 80
	CHECK_EQUAL(before.policy, after.policy);
	CHECK_EQUAL(before.priority, after.priority);
}

namespace {
Scheduling inStartedThread;
void startAThread() {
	std::thread([] { inStartedThread = myScheduling(); }).join();
}
} // namespace

TEST(HeadlessRealtime, AThreadStartedFromATaskIsOrdinary) {
	if (skippedWithoutRights()) {
		return;
	}
	inStartedThread = {};
	addOnceTask(&startAThread, 0, 0.01, "start a thread", RESOURCE_NONE);
	host_main::run(0.1);
	CHECK_EQUAL(SCHED_OTHER, inStartedThread.policy);
}

// The guard against spinning: firmware code that polls without sleeping (a song load's yield() does) loses its
// real-time priority, so it can't hold every ordinary thread off its core, and has it back once the loop has slept.
namespace {
/// One spin in a task: how long until the kernel said its thread was ordinary, then how long until it was real-time
/// again (the loop first idles once it has caught up on what the spin held up), and what it was then.
struct Spin {
	double seconds = 0;
	Scheduling ended;
	double endedAt = 0;
	double secondsToComeBack = 0;
	Scheduling afterIdling;
};
std::array<Spin, 2> spins;
size_t spinsDone = 0; ///< Spun and real-time again, or given up on
bool watching = false;
double monotonicSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// For 0.6 s at most, so a guard that fails fails the test, not the host.
void spinUntilOrdinary() {
	Spin& spin = spins[spinsDone];
	double const start = monotonicSeconds();
	do {
		spin.ended = myScheduling();
		spin.seconds = monotonicSeconds() - start;
	} while (spin.ended.policy != SCHED_OTHER && spin.seconds < 0.6);
	spin.endedAt = monotonicSeconds();
	watching = true;
}
// A task of its own, which repeats: after each spin it watches for the thread to be real-time again, then asks for the
// next spin.
void watchForRealtime() {
	if (!watching) {
		return;
	}
	Spin& spin = spins[spinsDone];
	spin.afterIdling = myScheduling();
	spin.secondsToComeBack = monotonicSeconds() - spin.endedAt;
	if (spin.afterIdling.policy != SCHED_FIFO && spin.secondsToComeBack < 1.0) {
		return;
	}
	watching = false;
	if (++spinsDone < spins.size()) {
		addOnceTask(&spinUntilOrdinary, 0, 0.01, "spin", RESOURCE_NONE);
	}
}

/// Whether the host counts a real-time thread's CPU time at all and says so (qemu-user may not pass it on): the
/// kernel's own limit on a child process, whose SIGXCPU, not handled, ends it.
bool hostLimitsRealtimeSpins() {
	pid_t const child = fork();
	if (child == 0) {
		std::signal(SIGXCPU, SIG_DFL);
		rlimit const noCore{.rlim_cur = 0, .rlim_max = 0};
		setrlimit(RLIMIT_CORE, &noCore);
		rlimit limit{};
		getrlimit(RLIMIT_RTTIME, &limit);
		limit.rlim_cur = 100000;
		sched_param const param{.sched_priority = 1};
		if (setrlimit(RLIMIT_RTTIME, &limit) != 0 || sched_setscheduler(0, SCHED_FIFO, &param) != 0) {
			_exit(1);
		}
		double const start = monotonicSeconds();
		while (monotonicSeconds() - start < 1.0) {
		}
		_exit(2);
	}
	int status = 0;
	waitpid(child, &status, 0);
	return WIFSIGNALED(status) && WTERMSIG(status) == SIGXCPU;
}
} // namespace

// Twice in one run: after the first, the kernel has raised its limit by a second (ADR 0009), which must not stand.
TEST(HeadlessRealtime, ATaskThatSpinsMakesTheThreadOrdinaryUntilTheLoopHasSleptEachTime) {
	if (skippedWithoutRights()) {
		return;
	}
	if (!hostLimitsRealtimeSpins()) {
		CHECK_TEXT(!soundCardNamed(), "a sound card is named (HEADLESS_AUDIO), so this is the board: its kernel must send "
		                              "SIGXCPU past RLIMIT_RTTIME");
		std::printf("\nskipped: no SIGXCPU for a real-time thread past RLIMIT_RTTIME on this host (qemu-user?)\n");
		return;
	}
	spins = {};
	spinsDone = 0;
	watching = false;
	TaskID const watcher = addRepeatingTask(&watchForRealtime, 10, 0.002, 0.005, 0.02, "watch", RESOURCE_NONE);
	addOnceTask(&spinUntilOrdinary, 0, 0.01, "spin", RESOURCE_NONE);
	host_main::run(3.5); // two spins of 0.6 s and 1 s each to come back, at most
	removeTask(watcher);
	CHECK_EQUAL(2, spinsDone);
	for (Spin const& spin : spins) {
		std::printf("\nspun %.3f s before the thread was ordinary; real-time again %.3f s later", spin.seconds,
		            spin.secondsToComeBack);
		CHECK_EQUAL(SCHED_OTHER, spin.ended.policy);
		CHECK(spin.seconds < 0.5);
		CHECK_EQUAL(SCHED_FIFO, spin.afterIdling.policy);
	}
	CHECK_TRUE(host_realtime::stats().realtime);
	CHECK(host_realtime::stats().timesGivenUp >= 2);
}

// Without the right to it (a PC with no rtprio limit) the main loop runs all the same, on the ordinary thread it was
// given. The soft limit of 0 is what such a PC has; it goes back up to the hard one after.
TEST(HeadlessRealtime, WithoutPermissionTheMainLoopRunsOnAnOrdinaryThread) {
	rlimit earlier{};
	getrlimit(RLIMIT_RTPRIO, &earlier);
	rlimit const none{.rlim_cur = 0, .rlim_max = earlier.rlim_max};
	CHECK_EQUAL(0, setrlimit(RLIMIT_RTPRIO, &none));
	bool const may = mayBeRealtime(); // with CAP_SYS_NICE (root) the limit doesn't count
	if (!may) {
		addOnceTask(&noteMyScheduling, 0, 0.01, "note scheduling", RESOURCE_NONE);
	}
	double const ran = may ? 0 : host_main::run(0.2);
	bool const gotIt = host_realtime::stats().realtime;
	setrlimit(RLIMIT_RTPRIO, &earlier);
	if (may) {
		std::printf("\nskipped: CAP_SYS_NICE here, so real-time can't be forbidden\n");
		return;
	}
	CHECK(ran >= 0.2);
	CHECK(ran < 2.0); // it ended, however busy the host
	CHECK_EQUAL(SCHED_OTHER, inTask.policy);
	CHECK_FALSE(gotIt);
}

// HEADLESS_REALTIME=0 leaves the thread ordinary, to compare the two on the board.
TEST(HeadlessRealtime, TheEnvironmentCanTurnItOff) {
	setenv("HEADLESS_REALTIME", "0", 1);
	addOnceTask(&noteMyScheduling, 0, 0.01, "note scheduling", RESOURCE_NONE);
	host_main::run(0.1);
	CHECK_EQUAL(SCHED_OTHER, inTask.policy);
	CHECK_FALSE(host_realtime::stats().realtime);
}

// One made while another is real-time (a run() from a task, say) leaves the thread, and the guard, to the one that has
// it: a spin after it is still noticed, and the thread still real-time again after.
namespace {
void makeAndDropAnotherThenSpin() {
	{ host_realtime::FirmwareThread const another; }
	spinUntilOrdinary();
}
} // namespace

TEST(HeadlessRealtime, ASecondOneInsideTheFirstChangesNothing) {
	if (skippedWithoutRights() || !hostLimitsRealtimeSpins()) {
		return;
	}
	spins = {};
	spinsDone = spins.size() - 1; // one spin only
	watching = false;
	TaskID const watcher = addRepeatingTask(&watchForRealtime, 10, 0.002, 0.005, 0.02, "watch", RESOURCE_NONE);
	addOnceTask(&makeAndDropAnotherThenSpin, 0, 0.01, "another", RESOURCE_NONE);
	host_main::run(1.8);
	removeTask(watcher);
	CHECK_EQUAL(SCHED_OTHER, spins.back().ended.policy);
	CHECK_EQUAL(SCHED_FIFO, spins.back().afterIdling.policy);
	CHECK(host_realtime::stats().timesGivenUp >= 1);
}

// The MIDI writer (USB MIDI out, Dex exz8vwb8): real-time below the firmware's thread, which sends it the MIDI, and
// above every ordinary thread (the surface runner, the Push's), so a busy board doesn't
// hold the MIDI clock up; but only while the firmware's thread is real-time itself, so it never outranks it. Asked on a
// thread of its own, as the writer's is, again and again (about every second).
namespace {
struct Became {
	bool realtime = false;
	std::string how;
	Scheduling scheduling;
};
Became becomeMidiWriterHere() {
	Became became;
	became.realtime = host_realtime::becomeMidiWriter(became.how);
	became.scheduling = myScheduling();
	return became;
}
Became becomeMidiWriterOnAThread() {
	Became became;
	std::thread([&became] { became = becomeMidiWriterHere(); }).join();
	return became;
}
/// A writer's thread, started from a task while the main loop runs: what it was asked first (in the loop), then after
/// a guard's spin made it ordinary, then again, then once the loop has ended.
struct WriterThread {
	std::thread thread;
	std::atomic<bool> loopEnded{false};
	std::atomic<bool> askedInTheLoop{false};
	Became first, afterTheGuard, again, afterTheLoop;
} writerThread;
void startAWriterThread() {
	writerThread.thread = std::thread([] {
		writerThread.first = becomeMidiWriterHere();
		if (writerThread.first.realtime) {
			std::raise(SIGXCPU); // Let the guard make this thread ordinary.
		}
		writerThread.afterTheGuard = becomeMidiWriterHere();
		writerThread.again = becomeMidiWriterHere();
		writerThread.askedInTheLoop = true;
		while (!writerThread.loopEnded) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		writerThread.afterTheLoop = becomeMidiWriterHere();
	});
}
void runWithAWriterThread(double seconds) {
	writerThread.loopEnded = false;
	writerThread.askedInTheLoop = false;
	addOnceTask(&startAWriterThread, 0, 0.01, "start a writer", RESOURCE_NONE);
	host_main::run(seconds);
	writerThread.loopEnded = true;
	if (writerThread.thread.joinable()) {
		writerThread.thread.join();
	}
}
} // namespace

TEST(HeadlessRealtime, TheMidiWriterIsRealtimeBelowTheFirmwareOnlyWhileTheFirmwareIs) {
	if (skippedWithoutRights()) {
		return;
	}
	Became const before = becomeMidiWriterOnAThread(); // no main loop running: its thread isn't real-time
	CHECK_FALSE(before.realtime);
	CHECK_EQUAL(SCHED_OTHER, before.scheduling.policy);
	STRCMP_EQUAL("the engine's thread isn't real-time", before.how.c_str());

	runWithAWriterThread(0.2);
	CHECK(writerThread.askedInTheLoop);
	CHECK_TRUE(writerThread.first.realtime);
	CHECK_EQUAL(SCHED_FIFO, writerThread.first.scheduling.policy);
	CHECK_EQUAL(host_realtime::kMidiWriterPriority, writerThread.first.scheduling.priority);
	CHECK(writerThread.first.scheduling.priority < host_realtime::kFirmwarePriority);
	CHECK(writerThread.first.scheduling.priority > 20); // PipeWire's
	STRCMP_EQUAL("SCHED_FIFO 30", writerThread.first.how.c_str());
	// Made ordinary by the spin guard: said, then real-time again at the next ask.
	CHECK_FALSE(writerThread.afterTheGuard.realtime);
	CHECK(writerThread.afterTheGuard.how.find("spin guard") != std::string::npos);
	CHECK_TRUE(writerThread.again.realtime);
	CHECK_EQUAL(SCHED_FIFO, writerThread.again.scheduling.policy);
	// The main loop ended, its thread ordinary again: so is the writer.
	CHECK_FALSE(writerThread.afterTheLoop.realtime);
	CHECK_EQUAL(SCHED_OTHER, writerThread.afterTheLoop.scheduling.policy);
	STRCMP_EQUAL("the engine's thread isn't real-time", writerThread.afterTheLoop.how.c_str());
}

TEST(HeadlessRealtime, TheGuardCountsTheMidiWriterApartFromTheFirmware) {
	if (skippedWithoutRights()) {
		return;
	}
	runWithAWriterThread(0.2);
	CHECK_EQUAL(1, host_realtime::stats().othersGivenUp);
	CHECK_EQUAL(0, host_realtime::stats().timesGivenUp);
}

// An rtprio limit of 60: the firmware's thread (40) is real-time, the sound card's (80) can't be, so the writer stays
// ordinary: it never ranks above a thread meant to rank above it.
TEST(HeadlessRealtime, TheMidiWriterStaysOrdinaryWhereTheSoundCardsPriorityIsntAllowed) {
	rlimit earlier{};
	getrlimit(RLIMIT_RTPRIO, &earlier);
	if (earlier.rlim_max < 60) {
		std::printf("\nskipped: the hard rtprio limit is under 60 here\n");
		return;
	}
	rlimit const some{.rlim_cur = 60, .rlim_max = earlier.rlim_max};
	CHECK_EQUAL(0, setrlimit(RLIMIT_RTPRIO, &some));
	bool const may = mayBeRealtime(); // with CAP_SYS_NICE (root) the limit doesn't count
	if (!may) {
		runWithAWriterThread(0.2);
	}
	setrlimit(RLIMIT_RTPRIO, &earlier);
	if (may) {
		std::printf("\nskipped: CAP_SYS_NICE here, so real-time can't be forbidden\n");
		return;
	}
	CHECK(host_realtime::stats().realtime); // the firmware's 40 was allowed
	CHECK_FALSE(writerThread.first.realtime);
	CHECK_EQUAL(SCHED_OTHER, writerThread.first.scheduling.policy);
	CHECK(writerThread.first.how.find("not allowed") != std::string::npos);
}

// HEADLESS_REALTIME=0 leaves the writer ordinary too.
TEST(HeadlessRealtime, TheEnvironmentTurnsTheMidiWritersOff) {
	setenv("HEADLESS_REALTIME", "0", 1);
	Became const became = becomeMidiWriterOnAThread();
	CHECK_FALSE(became.realtime);
	CHECK_EQUAL(SCHED_OTHER, became.scheduling.policy);
	STRCMP_EQUAL("HEADLESS_REALTIME=0", became.how.c_str());
}
