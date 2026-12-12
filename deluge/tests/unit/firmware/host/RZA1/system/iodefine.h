// The chip's registers, as the firmware has them, but with the ADC's in the host's own memory: start-up's input routine
// (deluge.cpp's inputRoutine()) reads the battery's voltage from it and starts the next reading. It never completes:
// there's no battery.
#pragma once
#include_next "RZA1/system/iodefine.h"
#undef ADC
#ifdef __cplusplus
extern "C" {
#endif
extern struct st_adc host_adc;
#ifdef __cplusplus
}
#endif
#define ADC host_adc // NOLINT(cppcoreguidelines-macro-usage)
