// A test peer on the Deluge's serial ports: what a test plugged into a serial port item (serial_ports::Plug) says, in
// the firmware's own encoding.
#pragma once
#include "serial_ports.h"
#include <array>
#include <cstdint>

extern "C" {
#include "drivers/uart/uart.h"
}

namespace serial_test_peer {

/// Flushes what the firmware has written to the item and drains it, so the test starts with its TX buffer empty.
inline void drainAll(serial_ports::Plug& plug, int32_t uartItem) {
	uartFlushIfNotSending(uartItem);
	std::array<uint8_t, 256> drained{};
	while (plug.exchange({}, drained).drained == drained.size()) {
	}
}

/// Presses a pad or button: the PIC sends its byte (hid/button.h for a button, Pad::toChar() for a pad). Returns how
/// many bytes were queued.
inline size_t press(serial_ports::Plug& pic, uint8_t byte) {
	return pic.exchange(std::array<uint8_t, 1>{byte}, {}).queued;
}

/// Releases it: NEXT_PAD_OFF (252, pic.h), then its byte.
inline size_t release(serial_ports::Plug& pic, uint8_t byte) {
	return pic.exchange(std::array<uint8_t, 2>{252, byte}, {}).queued;
}

} // namespace serial_test_peer
