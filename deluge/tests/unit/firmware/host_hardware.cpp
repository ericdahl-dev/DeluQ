// What the firmware's start-up and main loop (the headless profile) reach of the Deluge's hardware beyond what the
// instrument tests do, answered as the hardware answers with nothing connected: no clock pulse arrives at the trigger
// input; no CV DAC is on the OLED's and CV's link; no USB device or host is attached. The interrupt controller and the
// timers are the host's time's (host_time.cpp); the serial ports and the OLED's frames are the serial ports module's
// (serial_ports.cpp).
#include "definitions.h"
#include "host_flash.h"
#include "io/debug/print.h"
#include "unbuilt.h"
#include <cstddef>
#include <cstdint>
#include <span>

extern "C" {
#include "RZA1/spibsc/r_spibsc_flash_api.h"
}

// NOLINTBEGIN(readability-identifier-naming,cppcoreguidelines-avoid-non-const-global-variables,cppcoreguidelines-avoid-c-arrays)
namespace Debug {
MIDICable* midiDebugCable = nullptr;
}

extern "C" {
// The trigger clock input's interrupt (main.c).
uint32_t triggerClockRisingEdgeTimes[TRIGGER_CLOCK_INPUT_NUM_TIMES_STORED] = {};
uint32_t triggerClockRisingEdgesReceived = 0;
uint32_t triggerClockRisingEdgesProcessed = 0;

// The CV outputs' link (RZA1/oled/oled_low_level.c): no DAC is on it, so voltages go nowhere.
void enqueueCVMessage(int /*channel*/, uint32_t /*message*/) {
}

// The flash the settings are in (RZA1/spibsc): the host's (host_flash.h). The firmware uses nothing else of it; if it
// ever does, that says so here, not by losing what it saves.
int32_t R_SFLASH_ByteRead(uint32_t addr, uint8_t* buf, int32_t size, uint32_t /*ch_no*/, uint32_t /*dual*/,
                          uint8_t /*data_width*/, uint8_t /*addr_mode*/) {
	if (!host_flash::flash().read(addr, {buf, size_t(size)})) {
		unbuiltFirmware();
	}
	return 0;
}
int32_t R_SFLASH_EraseSector(uint32_t addr, uint32_t /*ch_no*/, uint32_t /*dual*/, uint8_t /*data_width*/,
                             uint8_t /*addr_mode*/) {
	if (!host_flash::flash().erase(addr)) {
		unbuiltFirmware();
	}
	return 0;
}
int32_t R_SFLASH_ByteProgram(uint32_t addr, uint8_t* buf, int32_t size, uint32_t /*ch_no*/, uint32_t /*dual*/,
                             uint8_t /*data_width*/, uint8_t /*addr_mode*/) {
	if (!host_flash::flash().program(addr, {buf, size_t(size)})) {
		unbuiltFirmware();
	}
	return 0;
}

// The USB stack (RZA1/usb, drivers/usb): no USB audio, and receives are set up by nothing (the USB stack's task, which
// completes them, is host_usb_midi.cpp's).
void usbAudioServiceTask(void) {
}
void usb_receive_start_rohan_midi(uint16_t /*pipe*/) {
}
}
// NOLINTEND(readability-identifier-naming,cppcoreguidelines-avoid-non-const-global-variables,cppcoreguidelines-avoid-c-arrays)
