// The hardware the firmware's start-up and main loop reach, for the profiles that don't build them (instrument,
// engine; the headless profile's is host_hardware.cpp): the CV outputs' link and the USB task. Each function has the
// firmware's signature and fails the test which calls it (unbuilt.h). The serial ports and the OLED's frames are the
// serial ports module's, in every profile (serial_ports.cpp); the interrupt controller is the host's time's
// (host_time.cpp).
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
// The USB task's callbacks, which the MIDI engine runs only once USB is set up (MidiEngine::check_incoming_usb(),
// serviceUSBWhileBusy()). USB is never set up on the host.
void usb_cstd_usb_task(void) {
	unbuiltFirmware();
}
void usbAudioServiceTask(void) {
	unbuiltFirmware();
}
}
// NOLINTEND(readability-identifier-naming)
