// The multi-function timers, as the firmware has them, but with their registers in the host's own memory, which the
// host's time keeps (host_time.cpp): each counts on the host clock once set up as main.c sets it up, which only the
// headless profile's start-up does; until then it reads 0, e.g. for the random seed a new song takes (seedRandom()).
#pragma once
#include "RZA1/system/iodefine.h"
#undef MTU2
#ifdef __cplusplus
extern "C" {
#endif
extern struct st_mtu2 host_mtu2;
#ifdef __cplusplus
}
#endif
#define MTU2 host_mtu2 // NOLINT(cppcoreguidelines-macro-usage)
#include_next "RZA1/mtu/mtu.h"
