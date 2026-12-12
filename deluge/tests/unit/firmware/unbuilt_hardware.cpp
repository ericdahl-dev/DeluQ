// The hardware the firmware's start-up and main loop reach, for the profiles that don't build them (instrument,
// engine; the headless profile's is host_hardware.cpp): the OLED's and CV's link, reading and flushing the serial
// ports, and the interrupt controller. Each function has the firmware's signature and fails the test which calls it
// (unbuilt.h).
#include "unbuilt.h"

extern "C" {
#include "RZA1/intc/devdrv_intc.h"
#include "RZA1/oled/oled_low_level.h"
#include "RZA1/uart/sio_char.h"
#include "drivers/oled/oled.h"
#include "drivers/uart/uart.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// The OLED's and CV's link (drivers/oled/oled.c, RZA1/oled/oled_low_level.c).
void enqueueOLEDFrame(const uint8_t* /*image*/) {
	unbuiltFirmware();
}
void enqueueCVMessage(int /*channel*/, uint32_t /*message*/) {
	unbuiltFirmware();
}
void oledRoutine() {
	unbuiltFirmware();
}
// The serial ports (drivers/uart/uart.c, RZA1/uart/sio_char.c).
uint8_t uartGetChar(int32_t /*item*/, char* /*readData*/) {
	unbuiltFirmware();
}
void uartFlushIfNotSending(int32_t /*item*/) {
	unbuiltFirmware();
}
// The interrupt controller (RZA1/intc).
int32_t R_INTC_Enable(uint16_t /*int_id*/) {
	unbuiltFirmware();
}
}
// NOLINTEND(readability-identifier-naming)
