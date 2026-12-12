// The Deluge's serial ports on the host: the PIC link (pads, buttons, LEDs, the OLED's select and acknowledgements)
// and the MIDI port, one module for every host profile. The firmware reaches it through its own C functions
// (drivers/uart/uart.h), defined in serial_ports.cpp; the module plays the PIC chip's own answers, e.g. its version
// at start-up, whatever is connected.
#pragma once

namespace serial_ports {}
