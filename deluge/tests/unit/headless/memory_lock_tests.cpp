// The switch that keeps the engine's memory in memory (memory_lock.h, Dex szx0v0u7): off unless asked for, and a
// process the kernel refuses is left as it was. Each locking case runs in a child of its own, since a lock holds for
// the whole process: the child says what it found by its exit code.
#include "CppUTest/TestHarness.h"
#include "memory_lock.h"
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
/// The process's locked memory in kB, as the kernel says (VmLck); -1 if it doesn't say.
long lockedKb() {
	std::FILE* const status = std::fopen("/proc/self/status", "r");
	if (status == nullptr) {
		return -1;
	}
	char line[256];
	long kb = -1;
	while (std::fgets(line, sizeof(line), status) != nullptr) {
		if (std::sscanf(line, "VmLck: %ld", &kb) == 1) {
			break;
		}
	}
	std::fclose(status);
	return kb;
}
/// Runs check in a child and gives its exit code (0 to 255), -1 if it didn't exit by itself.
template <typename Check>
int inAChild(Check check) {
	pid_t const child = fork();
	if (child == 0) {
		_exit(check());
	}
	int status = 0;
	waitpid(child, &status, 0);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
} // namespace

TEST_GROUP(MemoryLock){};

TEST(MemoryLock, offUnlessAskedFor) {
	CHECK(memory_lock::parse(nullptr).mode == memory_lock::Mode::off);
	CHECK(memory_lock::parse("").mode == memory_lock::Mode::off);
	CHECK(memory_lock::parse("0").mode == memory_lock::Mode::off);
	CHECK_FALSE(memory_lock::parse("0").unknown);
	CHECK(memory_lock::parse("1").mode == memory_lock::Mode::all);
	CHECK(memory_lock::parse("touched").mode == memory_lock::Mode::touched);
	CHECK(memory_lock::parse("yes").mode == memory_lock::Mode::off);
	CHECK(memory_lock::parse("yes").unknown);
	LONGS_EQUAL(0, memory_lock::flags(memory_lock::Mode::off));
	LONGS_EQUAL(MCL_CURRENT | MCL_FUTURE, memory_lock::flags(memory_lock::Mode::all));
	LONGS_EQUAL(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT, memory_lock::flags(memory_lock::Mode::touched));
}

TEST(MemoryLock, nothingIsLockedWhenNotAskedOrNotUnderstood) {
	LONGS_EQUAL(0, inAChild([] {
		            auto const unset = memory_lock::apply(nullptr);
		            auto const unknown = memory_lock::apply("yes");
		            bool const quiet = unset.said.empty() && !unset.locked && !unknown.locked && !unknown.said.empty();
		            return quiet && lockedKb() <= 0 ? 0 : 1;
	            }));
}

// Where the host lets the process lock (root, or a memlock limit that is large enough), memory is locked and the kernel
// says so; where it doesn't, the result says why and nothing stays locked. Either way the two agree.
TEST(MemoryLock, lockedOrLeftAsItWasAndSaysWhich) {
	for (char const* text : {"1", "touched"}) {
		LONGS_EQUAL(0, inAChild([text] {
			            auto const result = memory_lock::apply(text);
			            long const kb = lockedKb();
			            if (result.said.empty()) {
				            return 2;
			            }
			            if (kb < 0) {
				            return 0; // this host's kernel doesn't say
			            }
			            return result.locked == (kb > 0) ? 0 : 1;
		            }));
	}
}

// With no memlock allowance and no privilege, the kernel refuses: the process is as it was, and the line says so.
TEST(MemoryLock, refusedLeavesNothingLocked) {
	LONGS_EQUAL(0, inAChild([] {
		            if (geteuid() == 0) {
			            return 0; // root is never refused
		            }
		            rlimit const none{.rlim_cur = 0, .rlim_max = 0};
		            setrlimit(RLIMIT_MEMLOCK, &none);
		            auto const result = memory_lock::apply("1");
		            return !result.locked && lockedKb() <= 0 && result.said.find("as before") != std::string::npos ? 0 : 1;
	            }));
}
