#include "push2_usb.h"
#include <cstdio>
#include <libusb-1.0/libusb.h>

namespace surface {
namespace {
constexpr uint16_t kVendor = 0x2982;  // Ableton
constexpr uint16_t kProduct = 0x1967; // Push 2
constexpr int kDisplayInterface = 0;
constexpr unsigned char kDisplayEndpoint = 0x01; // bulk out
constexpr unsigned kTimeoutMs = 1000;
} // namespace

std::unique_ptr<Push2UsbDisplay> Push2UsbDisplay::open() {
	libusb_context* context = nullptr;
	if (int const r = libusb_init(&context); r != 0) {
		std::fprintf(stderr, "Push 2 display: libusb won't start (%s); running without it\n", libusb_error_name(r));
		return nullptr;
	}
	libusb_device_handle* device = libusb_open_device_with_vid_pid(context, kVendor, kProduct);
	if (device == nullptr) {
		std::fprintf(stderr, "Push 2 display: no Push 2 (USB 2982:1967) found or it can't be opened; running without it\n");
		libusb_exit(context);
		return nullptr;
	}
	if (int const r = libusb_claim_interface(device, kDisplayInterface); r != 0) {
		std::fprintf(stderr, "Push 2 display: can't claim its interface 0 (%s, in use?); running without it\n",
		             libusb_error_name(r));
		libusb_close(device);
		libusb_exit(context);
		return nullptr;
	}
	return std::unique_ptr<Push2UsbDisplay>(new Push2UsbDisplay(context, device));
}

Push2UsbDisplay::Push2UsbDisplay(libusb_context* context, libusb_device_handle* device)
    : context_(context), device_(device) {
}

Push2UsbDisplay::~Push2UsbDisplay() {
	libusb_release_interface(device_, kDisplayInterface);
	libusb_close(device_);
	libusb_exit(context_);
}

bool Push2UsbDisplay::write(std::span<uint8_t const> transfer) {
	int sent = 0;
	// libusb takes a non-const buffer for both directions; an OUT transfer only reads it.
	int const r = libusb_bulk_transfer(device_, kDisplayEndpoint, const_cast<unsigned char*>(transfer.data()),
	                                   static_cast<int>(transfer.size()), &sent, kTimeoutMs);
	if (r == 0 && sent == static_cast<int>(transfer.size())) {
		return true;
	}
	if (failedWrites_++ == 0) {
		std::fprintf(stderr, "Push 2 display: a transfer failed (%s, %d of %zu bytes); that frame is dropped\n",
		             libusb_error_name(r), sent, transfer.size());
	}
	return false;
}

} // namespace surface
