#include "host_stop.h"
#include <atomic>
#include <csignal>
#include <cstdio>
#include <pthread.h>
#include <thread>
#include <unistd.h>

namespace host_stop {
namespace {
std::atomic<int> asked{0}; ///< The signal that asked for the stop, 0 for none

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

// Takes the three signals for the whole process, for as long as it runs: the first asks for the stop, a second while
// it is asked for ends the process at once. Only async-signal-safe calls after the second: it may come mid-stop.
void takeSignals() {
	sigset_t const set = stopSignals();
	for (;;) {
		int signal = 0;
		if (sigwait(&set, &signal) != 0) {
			continue;
		}
		int expected = 0;
		if (asked.compare_exchange_strong(expected, signal)) {
			std::printf("stop asked (%s): stopping cleanly\n", nameOf(signal));
			std::fflush(stdout);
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

bool requested() {
	return asked.load(std::memory_order_relaxed) != 0;
}

int signalNumber() {
	return asked.load(std::memory_order_relaxed);
}

void reset() {
	asked.store(0, std::memory_order_relaxed);
}
} // namespace host_stop
