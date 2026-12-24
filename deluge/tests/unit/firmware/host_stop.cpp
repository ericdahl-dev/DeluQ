#include "host_stop.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <pthread.h>
#include <thread>
#include <unistd.h>

namespace host_stop {
namespace {
std::atomic<int> asked{0}; ///< The signal that asked for the stop, 0 for none
std::atomic<bool> askedByProgram{false}; ///< request()
/// A signal this soon after the one that asked for the stop is the same stop, sent again (one stop can come as several
/// signals at once); a later one ends the process.
constexpr auto kSameStop = std::chrono::seconds(1);
std::chrono::steady_clock::time_point firstAt; ///< When the stop was asked for: the stop thread's only

char const* nameOf(int signal) {
	return signal == SIGTERM ? "SIGTERM" : signal == SIGINT ? "SIGINT" : signal == SIGHUP ? "SIGHUP" : "a signal";
}

sigset_t stopSignals() {
	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, SIGTERM);
	sigaddset(&set, SIGINT);
	sigaddset(&set, SIGHUP);
	return set;
}

// Takes the three signals for the whole process, for as long as it runs: the first asks for the stop, one more within
// kSameStop is the same stop, and one after that ends the process at once, with nothing but write() and _exit() (the
// stop it cuts short may hold stdio's lock).
void takeSignals() {
	sigset_t const set = stopSignals();
	for (;;) {
		int signal = 0;
		if (sigwait(&set, &signal) != 0) {
			continue;
		}
		auto const now = std::chrono::steady_clock::now();
		int expected = 0;
		if (asked.compare_exchange_strong(expected, signal)) {
			firstAt = now;
			std::printf("stop asked (%s): stopping cleanly\n", nameOf(signal));
			std::fflush(stdout);
		}
		else if (now - firstAt < kSameStop) {
			// The same stop, sent again: the guard's SIGTERM to the session and timeout(1) passing its own on
		}
		else {
			char const line[] = "stop asked again: exiting now\n";
			(void)!write(STDERR_FILENO, line, sizeof(line) - 1);
			_exit(128 + signal);
		}
	}
}
} // namespace

void install() {
	sigset_t const set = stopSignals();
	pthread_sigmask(SIG_BLOCK, &set, nullptr);
	std::thread(takeSignals).detach();
}

void request() {
	askedByProgram.store(true, std::memory_order_relaxed);
}

bool requested() {
	return asked.load(std::memory_order_relaxed) != 0 || askedByProgram.load(std::memory_order_relaxed);
}

int signalNumber() {
	return asked.load(std::memory_order_relaxed);
}

char const* signalName() {
	int const signal = signalNumber();
	return signal == 0 ? "no signal" : nameOf(signal);
}

void reset() {
	asked.store(0, std::memory_order_relaxed);
	askedByProgram.store(false, std::memory_order_relaxed);
}
} // namespace host_stop
