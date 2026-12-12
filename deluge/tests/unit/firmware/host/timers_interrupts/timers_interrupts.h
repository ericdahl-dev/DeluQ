// An interrupt on the host never preempts: interrupt dispatch (host_time.h) calls a handler only where the host calls
// it, so masking interrupts and critical sections do nothing. The names are the firmware's, and C can include this as
// it can the firmware's.
#pragma once

// NOLINTBEGIN(cppcoreguidelines-macro-usage,cppcoreguidelines-macro-to-enum,modernize-macro-to-enum)
#define RENDER_INTERRUPT_MASK 3
// NOLINTEND(cppcoreguidelines-macro-usage,cppcoreguidelines-macro-to-enum,modernize-macro-to-enum)

// NOLINTBEGIN(readability-identifier-naming)
static inline void DISABLE_ALL_INTERRUPTS() {
}
static inline void ENABLE_INTERRUPTS() {
}
// NOLINTEND(readability-identifier-naming)

// The external interrupts the encoders' file sets up (hid/encoders.cpp, built in the headless profile): it
// never does, as the host has none, so these are declared, as the firmware declares them, and not defined.
#ifdef __cplusplus
extern "C" {
#endif
#include <stdint.h>
void clearIRQInterrupt(int irqNumber);
void setIRQInterruptBothEdges(int irqNumber);
void setupAndEnableInterrupt(void (*handler)(uint32_t), uint16_t interruptID, uint8_t priority);
// The timers, as main.c sets them up: the host's time does it on the host clock (host_time.h).
void setupTimerWithInterruptHandler(int timerNo, int scale, void (*handler)(uint32_t intSense), uint8_t priority);
void setupRunningClock(int timer, int preScale);
#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
#include <cstdint>

struct InterruptsDisabled {};
struct CriticalSectionGuard : InterruptsDisabled {};
struct ISRCriticalSectionGuard : InterruptsDisabled {};
struct InterruptMaskGuard {
	explicit InterruptMaskGuard(uint8_t /*level*/) {}
};
#endif
