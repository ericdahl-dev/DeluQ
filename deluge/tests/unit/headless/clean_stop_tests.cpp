// A clean stop asked for by a signal (host_stop.h, Dex 59jyduv9): SIGTERM (systemctl stop or restart, the run scripts'
// board pause), SIGINT (Ctrl-C) and SIGHUP ask the firmware's main loop to end, so the run goes on to its own stop: the
// song ends, the sound card stops and the surface runner puts the Push 2's palette back and hands it to Live. Each
// signal here is sent to the whole process (kill(), as systemd and the terminal send it), not to one thread: main()
// blocked the three in every thread before any started, and the stop thread takes them.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "host_main.h"
#include "host_stop.h"
#include "scheduler_api.h"
#include <cstdint>
#include <chrono>
#include <csignal>
#include <limits>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>

namespace {
/// Waits up to a second for a stop to be asked for: whether it was.
bool stopAsked() {
	for (int i = 0; i < 200; i++) {
		if (host_stop::requested()) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return false;
}
} // namespace

namespace {
/// Whether one of the stop signals waits, sent but not yet taken by the stop thread.
bool stopSignalPending() {
	sigset_t pending;
	sigpending(&pending);
	return sigismember(&pending, SIGTERM) || sigismember(&pending, SIGINT) || sigismember(&pending, SIGHUP);
}
} // namespace

TEST_GROUP(HeadlessCleanStop) {
	// A signal a test sent must be taken before the stop is forgotten, or it would ask the next test to stop.
	void teardown() override {
		for (int i = 0; i < 200 && stopSignalPending(); i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(20)); // the stop thread done with the last one
		host_stop::reset();
	}
};

TEST(HeadlessCleanStop, NoStopIsAskedForUntilASignalComes) {
	CHECK_FALSE(host_stop::requested());
	STRCMP_EQUAL("no signal", host_stop::signalName());
}

TEST(HeadlessCleanStop, SigtermAsksForACleanStop) {
	kill(getpid(), SIGTERM);
	CHECK(stopAsked());
	CHECK_EQUAL(SIGTERM, host_stop::signalNumber());
	STRCMP_EQUAL("SIGTERM", host_stop::signalName()); // as the run's summary prints it
}

TEST(HeadlessCleanStop, SigintAsksForACleanStop) {
	kill(getpid(), SIGINT);
	CHECK(stopAsked());
	CHECK_EQUAL(SIGINT, host_stop::signalNumber());
}

TEST(HeadlessCleanStop, SighupAsksForACleanStop) {
	kill(getpid(), SIGHUP);
	CHECK(stopAsked());
	CHECK_EQUAL(SIGHUP, host_stop::signalNumber());
}

// One stop can arrive as several signals at once: on the board, the run scripts' guard sends SIGTERM to the run's
// whole session, and timeout(1), which runs HeadlessTests, passes the one it gets on too. A second signal within a
// second of the first is the same stop: the process goes on stopping cleanly, not exiting at once.
TEST(HeadlessCleanStop, ASecondSignalRightAfterTheFirstIsTheSameStop) {
	kill(getpid(), SIGTERM);
	CHECK(stopAsked());
	kill(getpid(), SIGINT);
	std::this_thread::sleep_for(std::chrono::milliseconds(100)); // time for the stop thread to take it
	CHECK(host_stop::requested());
	CHECK_EQUAL(SIGTERM, host_stop::signalNumber()); // still the stop the first one asked for
}

// A signal more than a second after the one that asked for the stop is a second stop: for a stop that hangs, it ends
// the process at once, exit status 128 + the signal (143 for SIGTERM). In a child process, which takes the signals
// with a stop thread of its own (fork() copies only the thread that called it).
TEST(HeadlessCleanStop, ASignalMoreThanASecondAfterTheFirstEndsTheProcessAtOnce) {
	pid_t const child = fork();
	if (child == 0) {
		host_stop::reset();
		host_stop::install();
		kill(getpid(), SIGTERM);
		if (!stopAsked()) {
			_exit(1);
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1100));
		kill(getpid(), SIGTERM);
		std::this_thread::sleep_for(std::chrono::seconds(2));
		_exit(2); // not ended: the test fails
	}
	int status = 0;
	waitpid(child, &status, 0);
	CHECK(WIFEXITED(status));
	CHECK_EQUAL(143, WEXITSTATUS(status));
}

// The main loop asked to run 10 s ends within a fraction of a second of the stop being asked for, and says how long it
// ran: the caller's checks (samples rendered, say) go by that, not by the time asked for.
TEST(HeadlessCleanStop, TheMainLoopEndsSoonAfterAStopIsAskedForAndSaysHowLongItRan) {
	bootOnce();
	std::thread asker([] {
		std::this_thread::sleep_for(std::chrono::milliseconds(300));
		kill(getpid(), SIGTERM);
	});
	auto const before = std::chrono::steady_clock::now();
	double const ran = host_main::run(10);
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
	asker.join();
	CHECK(took < 1.0);
	DOUBLES_EQUAL(took, ran, 0.05);
	CHECK(ran >= 0.3);
}

// A time too short for the scheduler's clock is Time(0) to it, which means "run forever" (TaskManager::start()), and
// the last slice of any run could be that short. A slice shorter than a millisecond is never run: run(1 ns) returns at
// once (it hung before).
TEST(HeadlessCleanStop, ATimeShorterThanAMillisecondRunsNoSlice) {
	bootOnce();
	auto const before = std::chrono::steady_clock::now();
	host_main::run(1e-9);
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
	CHECK(took < 0.5);
}

// With no stop asked for, the main loop runs the time asked for.
TEST(HeadlessCleanStop, WithNoStopTheMainLoopRunsTheTimeAskedFor) {
	bootOnce();
	DOUBLES_EQUAL(0.5, host_main::run(0.5), 0.05);
}

// With no time limit (infinity: the engine service's program, Dex drxaap06) the main loop runs until a stop is asked
// for, and ends soon after it.
TEST(HeadlessCleanStop, WithNoTimeLimitTheMainLoopRunsUntilAStopIsAskedFor) {
	bootOnce();
	std::thread asker([] {
		std::this_thread::sleep_for(std::chrono::milliseconds(400));
		kill(getpid(), SIGTERM);
	});
	double const ran = host_main::run(std::numeric_limits<double>::infinity());
	asker.join();
	CHECK(ran >= 0.4);
	CHECK(ran < 1.0);
}

// Between its slices (a tenth of a second each) the main loop calls back, on its own thread: where the DeluQ instance
// looks for the sound card and logs its status line. Half a second is five slices.
TEST(HeadlessCleanStop, TheMainLoopCallsBackBetweenItsSlicesOnItsOwnThread) {
	bootOnce();
	int calls = 0;
	bool sameThread = true;
	auto const loopThread = std::this_thread::get_id();
	host_main::run(0.5, [&] {
		calls++;
		sameThread = sameThread && std::this_thread::get_id() == loopThread;
	});
	CHECK(calls >= 4);
	CHECK(calls <= 6);
	CHECK(sameThread);
}

namespace {
uint32_t lastTicks = 0;
bool sampled = false;
int ticksBackward = 0; ///< Samples of the system tick count that were behind the one before
void sampleTicks() {
	uint32_t const now = getSystemTicks();
	if (sampled && int32_t(now - lastTicks) < 0) { // signed: the count wraps (scheduler_api.h)
		ticksBackward++;
	}
	lastTicks = now;
	sampled = true;
}
} // namespace

// The main loop runs in slices so a stop can end it, but the firmware's system tick count (getSystemTicks(), timer 0
// raw: MIDI's due times, the render headroom's underrun count, the card's and USB's timeouts) runs on across them, as
// on the Deluge, where the scheduler starts once: sampled every millisecond through 1 s of slices, it never goes back.
TEST(HeadlessCleanStop, TheSystemTickCountNeverGoesBackAcrossTheMainLoopsSlices) {
	bootOnce();
	sampled = false;
	ticksBackward = 0;
	TaskID const task = addRepeatingTask(&sampleTicks, 0, 0.0005, 0.001, 0.002, "tick sampler", RESOURCE_NONE);
	host_main::run(1.0);
	removeTask(task);
	CHECK(sampled);
	CHECK_EQUAL(0, ticksBackward);
}
