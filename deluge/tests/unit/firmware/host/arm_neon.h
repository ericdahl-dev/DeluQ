// NEON intrinsics for the firmware built on a host: the real ones on a NEON host, SIMDe elsewhere.
#pragma once
#if defined(__ARM_NEON)
#include_next <arm_neon.h>
#else
#define SIMDE_ENABLE_NATIVE_ALIASES
#include "arm/neon.h"
#endif
