// The USB host stack's send and mode, for the profiles with no USB host (instrument, engine): no USB device is
// connected, so nothing is sent (the headless profile's are host_usb_midi.cpp).
#include "unbuilt.h"

extern "C" {
#include "RZA1/usb/r_usb_basic/r_usb_basic_if.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming,cppcoreguidelines-avoid-non-const-global-variables)
extern "C" {
void change_destination_of_send_pipe(usb_utr_t* /*ptr*/, uint16_t /*pipe*/, uint16_t* /*tbl*/, int32_t /*sq*/) {
	unbuiltFirmware();
}
void usb_send_start_rohan(usb_utr_t* /*ptr*/, uint16_t /*pipe*/, uint8_t const* /*data*/, int32_t /*size*/) {
	unbuiltFirmware();
}
uint16_t g_usb_usbmode = 0;
}
// NOLINTEND(readability-identifier-naming,cppcoreguidelines-avoid-non-const-global-variables)
