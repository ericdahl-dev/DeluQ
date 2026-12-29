// NEON intrinsics for the firmware built on a host: the real ones on a NEON host, SIMDe elsewhere.
#pragma once
#if defined(__ARM_NEON)
#include_next <arm_neon.h>
#else
#define SIMDE_ENABLE_NATIVE_ALIASES
#include "arm/neon.h"
<<<<<<< harness
#endif
=======
#include <string.h>

// The instruction takes an address of any alignment, and the oscillators read pairs of 16-bit samples from their tables
// with it. SIMDe reads through the pointer, which UBSan stops at when it isn't aligned to 32 bits, so copy it first.
static inline uint32x4_t hostVld1qLaneU32(void const* address, uint32x4_t vector, int lane) {
	uint32_t value;
	memcpy(&value, address, sizeof(value));
	return simde_vld1q_lane_u32(&value, vector, lane);
}
#undef vld1q_lane_u32
#define vld1q_lane_u32(address, vector, lane) hostVld1qLaneU32((address), (vector), (lane))
>>>>>>> upstream 41978b6663cb9b823d2163a1473d879494f1f342
