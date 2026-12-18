// The Push 2 display's bulk endpoint through libusb: the DisplaySink (push2_display.h) on the device. Thin and checked
// on the hardware, not by unit tests. libusb is loaded when the display is opened, not linked, so without it
// (a container that lacks it) the executable still runs and the display logs "libusb not available".
//
// What it does to the device, and nothing more (spike 01's rules): finds 2982:1967, opens it, claims interface 0 (the
// display's), sends bulk transfers on endpoint 0x01, and at the end releases the interface and closes the device. No
// control transfers, no configuration change, no kernel driver detached: interface 0 has none (the Push 2's MIDI is
// its other interfaces, which the ALSA driver keeps). What it sends is only what the Push screen gives it: whole frames,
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
	/// Push 2 or it can't be opened (in use by another program, no access). quiet: no line (the surface runner looking
	/// again for a Push 2 that isn't there, every second).
	static std::unique_ptr<Push2UsbDisplay> open(bool quiet = false);
	~Push2UsbDisplay() override;
	Push2UsbDisplay(Push2UsbDisplay const&) = delete;
	Push2UsbDisplay& operator=(Push2UsbDisplay const&) = delete;

	/// One bulk transfer to the display's endpoint, within 1 s (the Push 2 doc's TRANSFER_TIMEOUT); true only if all of
	/// it went. The first failure is logged on stderr; the rest only counted. A transfer that isn't the frame header or
	/// a 16 KB chunk (isDisplayTransfer()) is refused, logged once; after the device is gone (LIBUSB_ERROR_NO_DEVICE)
	/// nothing more is sent.
	bool write(std::span<uint8_t const> transfer) override;

	/// Transfers that failed.
	uint64_t failedWrites() const { return failedWrites_; }

private:
	struct Libusb;
	Push2UsbDisplay(std::unique_ptr<Libusb> usb, libusb_context* context, libusb_device_handle* device);

	std::unique_ptr<Libusb> usb_;
	libusb_context* context_;
	libusb_device_handle* device_;
	uint64_t failedWrites_ = 0;
	uint64_t refused_ = 0;
	bool gone_ = false;
};

} // namespace surface
