// The real host clock's arithmetic (host_clock_scale.h).
#include "host_clock_scale.h"

namespace host_time::scale {
Scale between(uint64_t fromHz, uint64_t toHz) {
	// The whole part of toHz / fromHz takes the multiplier's top bits; the fraction, worked out a bit at a time by long
	// division (start-up only), fills the shift bits under it. With the whole part under 2^bits, a shift of 64 - bits
	// leaves the multiplier under 2^64; a whole part of 0 (a counter faster than the host clock), a shift of 63.
	const uint64_t whole = toHz / fromHz;
	uint64_t remainder = toHz % fromHz;
	unsigned bits = 0;
	while (bits < 64 && (whole >> bits) != 0) {
		bits++;
	}
	unsigned shift = bits == 0 ? 63 : 64 - bits;
	uint64_t multiplier = whole << shift;
	for (unsigned bit = shift; bit-- > 0;) {
		remainder <<= 1; // under 2^33: fromHz is under 2^32
		if (remainder >= fromHz) {
			remainder -= fromHz;
			multiplier |= uint64_t{1} << bit;
		}
	}
	// Rounded up. Should that carry out of 64 bits (all ones below a whole part of all ones), one bit less precise.
	if (remainder != 0) {
		if (multiplier == UINT64_MAX) {
			return {.multiplier = (multiplier >> 1) + 1, .shift = shift - 1};
		}
		multiplier++;
	}
	return {.multiplier = multiplier, .shift = shift};
}

Source choose(bool counterReadable, uint64_t reportedHz, uint64_t measuredHz) {
	if (!counterReadable || reportedHz == 0) {
		return Source::monotonic;
	}
	const uint64_t off = measuredHz > reportedHz ? measuredHz - reportedHz : reportedHz - measuredHz;
	return off * 100 <= reportedHz ? Source::counter : Source::monotonic;
}
} // namespace host_time::scale
