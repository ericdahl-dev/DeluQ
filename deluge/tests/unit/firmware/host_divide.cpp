// Integer division by zero, as on the Deluge (host_divide.h).
//
// 32-bit ARM, the board's build: as on the Deluge, the compiler calls its library (libgcc) for a division. By zero, the
// library puts the result in place, 0 for 0 / 0, else the largest value of n's sign, with no remainder, and calls
// __aeabi_idiv0 or __aeabi_ldiv0. The Deluge's (gcc's for bare metal) is one instruction, a return; gcc's for Linux raises SIGFPE. These are
// in its place, and only count. They are what is called only if the division itself is linked into the program: a C++
// program takes it from the shared libgcc, which calls its own, so CMakeLists.txt links the static one first, and stops
// deluq's build if a division is still the shared one's. Hidden: every shared library keeps its own.
//
// x86, the PC tests' build: 64-bit divisions are the library's too, and those are wrapped (--wrap, CMakeLists.txt) to give
// the same. 32-bit ones are the CPU's own instruction, which traps, as INT_MIN / -1 does there too: still the end of a PC
// test, though not of the board's engine.
#include "host_divide.h"
#include <atomic>

namespace {
std::atomic<uint32_t> count{0};
std::atomic<uint32_t> first{0};
} // namespace

// In whatever thread divided, the audio routine's among them: it counts, and nothing else.
extern "C" [[gnu::used, gnu::visibility("hidden")]] void deluqDividedByZero(uintptr_t caller) {
	uint32_t none = 0;
	first.compare_exchange_strong(none, static_cast<uint32_t>(caller), std::memory_order_relaxed);
	count.fetch_add(1, std::memory_order_relaxed);
}

namespace host_divide {
ByZero byZero() {
	return {.count = count.load(std::memory_order_relaxed), .firstAt = first.load(std::memory_order_relaxed)};
}
} // namespace host_divide

// NOLINTBEGIN(bugprone-reserved-identifier, readability-identifier-naming)
#if defined(__arm__)
// Jumped to with the result in r0 to r3, which must come through, and lr where the division was asked for (its lowest bit
// says Thumb code).
#define DELUQ_DIVIDED_BY_ZERO                                                                                          \
	__asm__("push {r0, r1, r2, r3, ip, lr}\n"                                                                           \
	        "bic r0, lr, #1\n"                                                                                         \
	        "bl deluqDividedByZero\n"                                                                                  \
	        "pop {r0, r1, r2, r3, ip, pc}")
extern "C" [[gnu::naked, gnu::visibility("hidden")]] void __aeabi_idiv0() {
	DELUQ_DIVIDED_BY_ZERO;
}
extern "C" [[gnu::naked, gnu::visibility("hidden")]] void __aeabi_ldiv0() {
	DELUQ_DIVIDED_BY_ZERO;
}
#elif defined(__i386__)
namespace {
uint64_t byZero(uint64_t n, void* caller) {
	deluqDividedByZero(reinterpret_cast<uintptr_t>(caller));
	return n == 0 ? 0 : UINT64_MAX;
}
int64_t byZero(int64_t n, void* caller) {
	deluqDividedByZero(reinterpret_cast<uintptr_t>(caller));
	return n == 0 ? 0 : n < 0 ? INT64_MIN : INT64_MAX;
}
} // namespace

extern "C" {
uint64_t __real___udivdi3(uint64_t n, uint64_t by);
int64_t __real___divdi3(int64_t n, int64_t by);
uint64_t __real___umoddi3(uint64_t n, uint64_t by);
int64_t __real___moddi3(int64_t n, int64_t by);
uint64_t __real___udivmoddi4(uint64_t n, uint64_t by, uint64_t* rest);
int64_t __real___divmoddi4(int64_t n, int64_t by, int64_t* rest);

uint64_t __wrap___udivdi3(uint64_t n, uint64_t by) {
	return by != 0 ? __real___udivdi3(n, by) : byZero(n, __builtin_return_address(0));
}
int64_t __wrap___divdi3(int64_t n, int64_t by) {
	return by != 0 ? __real___divdi3(n, by) : byZero(n, __builtin_return_address(0));
}
uint64_t __wrap___umoddi3(uint64_t n, uint64_t by) {
	return by != 0 ? __real___umoddi3(n, by) : byZero(uint64_t{0}, __builtin_return_address(0));
}
int64_t __wrap___moddi3(int64_t n, int64_t by) {
	return by != 0 ? __real___moddi3(n, by) : byZero(int64_t{0}, __builtin_return_address(0));
}
uint64_t __wrap___udivmoddi4(uint64_t n, uint64_t by, uint64_t* rest) {
	if (by != 0) {
		return __real___udivmoddi4(n, by, rest);
	}
	*rest = 0;
	return byZero(n, __builtin_return_address(0));
}
int64_t __wrap___divmoddi4(int64_t n, int64_t by, int64_t* rest) {
	if (by != 0) {
		return __real___divmoddi4(n, by, rest);
	}
	*rest = 0;
	return byZero(n, __builtin_return_address(0));
}
}
#endif
// NOLINTEND(bugprone-reserved-identifier, readability-identifier-naming)
