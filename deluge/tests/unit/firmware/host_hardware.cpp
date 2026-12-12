// What the firmware's start-up and main loop (DELUGE_HOST_MAIN_LOOP) reach of the Deluge's hardware beyond what the
// instrument tests do, answered as the hardware answers with nothing connected: the PIC's serial port, which brings
// the pads, buttons and the OLED's acknowledgements, has nothing to read; no clock pulse arrives at the trigger input;
// no USB device or host is attached; no interrupt is ever being handled.
#include "definitions.h"
#include "io/debug/print.h"
#include <cstdint>
#include <cstdio>

// NOLINTBEGIN(readability-identifier-naming,cppcoreguidelines-avoid-non-const-global-variables,cppcoreguidelines-avoid-c-arrays)
namespace Debug {
MIDICable* midiDebugCable = nullptr;
}

extern "C" {
// Interrupt nesting (RZA1/intc): the host's code is never an interrupt handler.
volatile uint32_t intc_func_active = 0;

// The trigger clock input's interrupt (main.c).
uint32_t triggerClockRisingEdgeTimes[TRIGGER_CLOCK_INPUT_NUM_TIMES_STORED] = {};
uint32_t triggerClockRisingEdgesReceived = 0;
uint32_t triggerClockRisingEdgesProcessed = 0;

// The interrupt controller (RZA1/intc): an interrupt may be enabled, but the timers behind them don't run on the host
// (host/RZA1/mtu/mtu.h), so none fires; e.g. the MIDI and gate output timer, which playback arms, never sends what's
// scheduled, which nothing is connected to receive.
int32_t R_INTC_Enable(uint16_t /*int_id*/) {
	return 0;
}

// The serial ports (drivers/uart/uart.c): nothing arrives, so nothing is put back.
uint8_t uartGetChar(int32_t /*item*/, char* /*readData*/) {
	return 0;
}
uint32_t* uartGetCharWithTiming(int32_t /*timingCaptureItem*/, char* /*readData*/) {
	return nullptr;
}
void uartPutCharBack(int32_t /*item*/) {
}
// What's written to a serial port goes nowhere, so there's never anything left to flush.
void uartFlushIfNotSending(int32_t /*item*/) {
}
// The OLED's and the CV outputs' link (drivers/oled/oled.c, RZA1/oled/oled_low_level.c): no OLED or DAC is on it, so
// frames and voltages go nowhere, and no acknowledgement arrives.
void enqueueOLEDFrame(const uint8_t* /*image*/) {
}
void enqueueCVMessage(int /*channel*/, uint32_t /*message*/) {
}
void oledRoutine() {
}
void oledAcknowledgementReceived(uint8_t /*message*/) {
}

// The USB stack (RZA1/usb, drivers/usb): nothing is attached.
void usbAudioServiceTask(void) {
}
void usb_cstd_usb_task(void) {
}
void usb_receive_start_rohan_midi(uint16_t /*pipe*/) {
}

// The firmware's printf (lib/printf.c) writes each character through putchar_; the host's is its standard output.
void putchar_(char c) {
	std::putchar(c);
}
}
// NOLINTEND(readability-identifier-naming,cppcoreguidelines-avoid-non-const-global-variables,cppcoreguidelines-avoid-c-arrays)
