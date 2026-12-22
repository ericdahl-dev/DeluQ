// The real host clock's arithmetic (host_clock_real.cpp), apart from the clock it reads, so that tests run it on any
// host: a counter's counts turned into the host clock's ticks (DELUGE_CLOCKS_PER a second) with a multiply and a shift,
// not a division, and the choice of which counter to read.
//
// On the UNO Q the engine is a 32-bit program on a 64-bit kernel with no 32-bit vDSO, so clock_gettime() is a real
// system call, and dividing a 64-bit count is a call into libgcc (__udivmoddi4). The scheduler reads the clock many
// times a loop, and the two cost about a quarter of the firmware thread (docs/benchmarks/board-tuning.md). The ARM
// generic timer's virtual counter (CNTVCT, at CNTFRQ counts a second) is readable from user space in one instruction;
// this converts its counts without dividing.
#pragma once
#include <cstdint>

namespace host_time::scale {
// counts * multiplier / 2^shift, rounded down: the conversion from one rate to another, fixed at start-up.
struct Scale {
	uint64_t multiplier = 0;
	unsigned shift = 0; // 1 to 63
};

// The scale from a counter at fromHz counts a second to toHz ticks a second: toHz / fromHz in 64 significant bits,
// rounded up, so that a count that is a whole number of ticks converts to exactly that number (rounding down would
// leave it a tick short). For start-up only: it divides. fromHz and toHz are at least 1 and below 2^32.
Scale between(uint64_t fromHz, uint64_t toHz);

// counts converted by the scale: the 128-bit product, shifted, with no division and no 128-bit type (armhf has
// none). Never smaller for more counts, until the result passes 2^64 ticks (17,000 years at 33.33 MHz). Rounded up as
// the multiplier is, a result is at most one tick over the exact one for counts below 2^shift. Inline: every clock
// read makes it.
inline uint64_t apply(uint64_t counts, Scale scale) {
	// The 128-bit product from four 32 x 32-bit ones (one instruction each on ARM: UMULL), then its bits from shift up.
	const uint64_t countsLow = (uint32_t)counts;
	const uint64_t countsHigh = counts >> 32;
	const uint64_t multiplierLow = (uint32_t)scale.multiplier;
	const uint64_t multiplierHigh = scale.multiplier >> 32;
	const uint64_t lowLow = countsLow * multiplierLow;
	const uint64_t lowHigh = countsLow * multiplierHigh;
	const uint64_t highLow = countsHigh * multiplierLow;
	const uint64_t highHigh = countsHigh * multiplierHigh;
	const uint64_t middle = (lowLow >> 32) + (uint32_t)lowHigh + (uint32_t)highLow; // under 3 * 2^32: no carry out
	const uint64_t productLow = (middle << 32) | (uint32_t)lowLow;
	const uint64_t productHigh = highHigh + (lowHigh >> 32) + (highLow >> 32) + (middle >> 32);
	return (productHigh << (64 - scale.shift)) | (productLow >> scale.shift);
}

// Which clock the host clock reads.
enum class Source {
	counter,   // the ARM generic timer's virtual counter (CNTVCT), in user space
	monotonic, // the host's monotonic clock (clock_gettime(CLOCK_MONOTONIC)), in nanoseconds
};
// The counter if it could be read (no SIGILL), says how fast it counts (CNTFRQ, which firmware may leave 0 or wrong),
// and counted within 1% of that against the monotonic clock while start-up timed it (measuredHz); the monotonic clock
// otherwise.
Source choose(bool counterReadable, uint64_t reportedHz, uint64_t measuredHz);
} // namespace host_time::scale
