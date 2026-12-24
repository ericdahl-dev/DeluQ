// The hardware the firmware's start-up and main loop reach, for the profiles that don't build them (instrument,
// engine; the headless profile's is host_hardware.cpp): the CV outputs' link, the flash the settings
// are in and the USB task. Each function has the
// firmware's signature and fails the test which calls it (unbuilt.h). The serial ports and the OLED's frames are the
// serial ports module's, in every profile (serial_ports.cpp); the interrupt controller is the host's time's
// (host_time.cpp).
#include "unbuilt.h"

extern "C" {
#include "RZA1/oled/oled_low_level.h"
#include "RZA1/spibsc/r_spibsc_flash_api.h"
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
// The flash the settings are saved in (RZA1/spibsc). Nothing here saves or reads them: the settings are a blank flash's
// (host_services.cpp).
int32_t R_SFLASH_EraseSector(uint32_t /*addr*/, uint32_t /*ch_no*/, uint32_t /*dual*/, uint8_t /*data_width*/,
                             uint8_t /*addr_mode*/) {
	unbuiltFirmware();
}
int32_t R_SFLASH_ByteProgram(uint32_t /*addr*/, uint8_t* /*buf*/, int32_t /*size*/, uint32_t /*ch_no*/,
                             uint32_t /*dual*/, uint8_t /*data_width*/, uint8_t /*addr_mode*/) {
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
