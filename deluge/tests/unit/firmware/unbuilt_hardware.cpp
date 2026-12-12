// The hardware the firmware's start-up and main loop reach, for the profiles that don't build them (instrument,
// engine; the headless profile's is host_hardware.cpp): the CV outputs' link. Each function has the firmware's
// signature and fails the test which calls it (unbuilt.h). The serial ports and the OLED's frames are the serial ports
// module's, in every profile (serial_ports.cpp); the interrupt controller is the host's time's (host_time.cpp).
#include "unbuilt.h"

extern "C" {
#include "RZA1/oled/oled_low_level.h"
#include "RZA1/uart/sio_char.h"
#include "drivers/oled/oled.h"
#include "drivers/uart/uart.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// The CV outputs' link (RZA1/oled/oled_low_level.c).
void enqueueCVMessage(int /*channel*/, uint32_t /*message*/) {
	unbuiltFirmware();
}
}
// NOLINTEND(readability-identifier-naming)
