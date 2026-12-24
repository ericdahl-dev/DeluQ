// The multi-function timers, as the firmware has them, but with their registers in the host's own memory, which the
// host's time keeps (host_time.cpp): each counts on the host clock once set up as main.c sets it up, which only the
// headless profile's start-up does; until then it reads 0, e.g. for the random seed a new song takes (seedRandom()).
// The firmware reads a running clock's counter as *TCNT[timer], in busy-waits too, where no host code would run: here
// each such read first brings the counters up to the host clock (ADR 0010), so nothing has to keep them current in
// between. A read of the register by its own name (MTU2.TCNT_0) doesn't: upstream has those only in timings that are
// compiled out.
#pragma once
#include "RZA1/system/iodefine.h"
#undef MTU2
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern struct st_mtu2 host_mtu2;
// The timers' counters, as TCNT's own table has them, the running clocks' brought up to the host clock. On the
// firmware's thread only, as the firmware reads them.
volatile uint16_t* const* host_timer_counters(void); // NOLINT(readability-identifier-naming)
#ifdef __cplusplus
}
#endif
#define MTU2 host_mtu2 // NOLINT(cppcoreguidelines-macro-usage)
#include_next "RZA1/mtu/mtu.h"
#define TCNT (host_timer_counters()) // NOLINT(cppcoreguidelines-macro-usage)
