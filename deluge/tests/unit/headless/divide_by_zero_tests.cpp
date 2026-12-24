// Integer division by zero gives what it gives on the Deluge and is counted (../firmware/host_divide.h). The values are
// those of the same divisions built with the firmware's own toolchain (v22, gcc 14.2.1, -mcpu=cortex-a9) and run under
// qemu-arm; the library code they come from is the same in a built deluge.elf.
#include "CppUTest/TestHarness.h"
#include "host_divide.h"
#include <cstdint>
#include <limits>

namespace {
// noipa: the compiler must not see the zero, or the -1 (undefined in C++, so it would plant a trap), but divide.
template <typename T>
[[gnu::noipa]] T quotient(T n, T by) {
	return n / by;
}
template <typename T>
[[gnu::noipa]] T remainder(T n, T by) {
	return n % by;
}
template <typename T>
[[gnu::noipa]] void both(T n, T by, T& quotient, T& rest) {
	quotient = n / by;
	rest = n % by;
}
template <typename T>
void dividesByZeroAsTheDeluge(T n, T expected) {
	uint32_t const before = host_divide::byZero().count;
	CHECK(quotient<T>(n, 0) == expected);
	CHECK(remainder<T>(n, 0) == 0);
	T q = 1;
	T rest = 1;
	both<T>(n, 0, q, rest);
	CHECK(q == expected);
	CHECK(rest == 0);
	// Each of the three divisions; the last may be made as one or as two.
	uint32_t const counted = host_divide::byZero().count - before;
	CHECK(counted == 3 || counted == 4);
	CHECK(host_divide::byZero().firstAt != 0);
}
} // namespace

TEST_GROUP(DivideByZero){};

TEST(DivideByZero, A64BitOneGivesTheLargestValueOfItsSign) {
#if defined(__arm__) || defined(__i386__)
	dividesByZeroAsTheDeluge<uint64_t>(0, 0);
	dividesByZeroAsTheDeluge<uint64_t>(5, UINT64_MAX);
	dividesByZeroAsTheDeluge<uint64_t>(0x100000000, UINT64_MAX);
	dividesByZeroAsTheDeluge<int64_t>(0, 0);
	dividesByZeroAsTheDeluge<int64_t>(5, INT64_MAX);
	dividesByZeroAsTheDeluge<int64_t>(-5, INT64_MIN);
#endif
}

// On x86 these are the CPU's own instruction, which traps (host_divide.cpp).
TEST(DivideByZero, A32BitOneToo) {
#if defined(__arm__)
	dividesByZeroAsTheDeluge<uint32_t>(0, 0);
	dividesByZeroAsTheDeluge<uint32_t>(5, UINT32_MAX);
	dividesByZeroAsTheDeluge<int32_t>(0, 0);
	dividesByZeroAsTheDeluge<int32_t>(5, INT32_MAX);
	dividesByZeroAsTheDeluge<int32_t>(-5, INT32_MIN);
#endif
}

TEST(DivideByZero, TheMostNegativeNumberByMinusOneIsItself) {
	uint32_t const before = host_divide::byZero().count;
#if defined(__arm__)
	CHECK_EQUAL(INT32_MIN, quotient<int32_t>(INT32_MIN, -1));
	CHECK_EQUAL(0, remainder<int32_t>(INT32_MIN, -1));
#endif
#if defined(__arm__) || defined(__i386__)
	CHECK(quotient<int64_t>(INT64_MIN, -1) == INT64_MIN);
	CHECK(remainder<int64_t>(INT64_MIN, -1) == 0);
#endif
	CHECK_EQUAL(before, host_divide::byZero().count);
}

TEST(DivideByZero, OtherDivisionsAreAsEver) {
	uint32_t const before = host_divide::byZero().count;
	CHECK(quotient<uint64_t>(1000000000007, 10) == 100000000000);
	CHECK(remainder<uint64_t>(1000000000007, 10) == 7);
	CHECK(quotient<int64_t>(-1000000000007, 10) == -100000000000);
	CHECK(remainder<int64_t>(-1000000000007, 10) == -7);
	CHECK_EQUAL(-3, quotient<int32_t>(-7, 2));
	CHECK_EQUAL(-1, remainder<int32_t>(-7, 2));
	int64_t q = 0;
	int64_t rest = 0;
	both<int64_t>(1000000000007, -10, q, rest);
	CHECK(q == -100000000000 && rest == 7);
	CHECK_EQUAL(before, host_divide::byZero().count);
}
