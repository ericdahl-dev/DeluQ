// The Push 2 display's bulk endpoint through libusb: the DisplaySink (push2_display.h) on the device. Thin and checked
// on the hardware, not by unit tests.
//
// What it does to the device, and nothing more (spike 01's rules): finds 2982:1967, opens it, claims interface 0 (the
// display's), sends bulk transfers on endpoint 0x01, and at the end releases the interface and closes the device. No
// control transfers, no configuration change, no kernel driver detached: interface 0 has none (the Push 2's MIDI is
// its other interfaces, which the ALSA driver keeps). What it sends is only what DisplayWriter gives it: whole frames,
// each the documented header then 16 KB chunks.
#pragma once
#include "push2_display.h"
#include <cstdint>
#include <memory>
#include <span>

struct libusb_context;
struct libusb_device_handle;

namespace surface {

class Push2UsbDisplay : public DisplaySink {
public:
	/// The Push 2's display, opened and its interface claimed; null, with one line on stderr saying why, if there's no
	/// Push 2 or it can't be opened (in use by another program, no access).
	static std::unique_ptr<Push2UsbDisplay> open();
	~Push2UsbDisplay() override;
	Push2UsbDisplay(Push2UsbDisplay const&) = delete;
	Push2UsbDisplay& operator=(Push2UsbDisplay const&) = delete;

	/// One bulk transfer to the display's endpoint, within 1 s (the Push 2 doc's TRANSFER_TIMEOUT); true only if all of
	/// it went. The first failure is logged on stderr; the rest only counted.
	bool write(std::span<uint8_t const> transfer) override;

	/// Transfers that failed.
	uint64_t failedWrites() const { return failedWrites_; }

private:
	Push2UsbDisplay(libusb_context* context, libusb_device_handle* device);

	libusb_context* context_;
	libusb_device_handle* device_;
	uint64_t failedWrites_ = 0;
};

} // namespace surface
