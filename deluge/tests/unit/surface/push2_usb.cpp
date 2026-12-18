#include "push2_usb.h"
#include <cstdio>
#include <dlfcn.h>
#include <type_traits>
#include <utility>

// The few libusb-1.0 declarations used here, as libusb.h has them (its stable ABI since 1.0.0), written out so that
// building needs neither libusb nor its header: a host without them (the PC suites' -m32 build) still builds and runs
// everything, and the display says "libusb not available" there.
struct libusb_context;
struct libusb_device_handle;
namespace {
constexpr int LIBUSB_ERROR_NO_DEVICE = -4;
using libusb_init_t = int (*)(libusb_context**);
using libusb_exit_t = void (*)(libusb_context*);
using libusb_open_device_with_vid_pid_t = libusb_device_handle* (*)(libusb_context*, uint16_t, uint16_t);
using libusb_claim_interface_t = int (*)(libusb_device_handle*, int);
using libusb_release_interface_t = int (*)(libusb_device_handle*, int);
using libusb_close_t = void (*)(libusb_device_handle*);
using libusb_bulk_transfer_t = int (*)(libusb_device_handle*, unsigned char, unsigned char*, int, int*, unsigned int);
using libusb_error_name_t = char const* (*)(int);
} // namespace

namespace surface {
namespace {
constexpr uint16_t kVendor = 0x2982;  // Ableton
constexpr uint16_t kProduct = 0x1967; // Push 2
constexpr int kDisplayInterface = 0;
constexpr unsigned char kDisplayEndpoint = 0x01; // bulk out
constexpr unsigned kTimeoutMs = 1000;
} // namespace

// libusb, loaded when the display is opened (dlopen), not linked: an executable without the display (the suites, a
// container without libusb) loads and runs without it.
struct Push2UsbDisplay::Libusb {
	void* library = nullptr;
	libusb_init_t init = nullptr;
	libusb_exit_t exit = nullptr;
	libusb_open_device_with_vid_pid_t openDevice = nullptr;
	libusb_claim_interface_t claimInterface = nullptr;
	libusb_release_interface_t releaseInterface = nullptr;
	libusb_close_t close = nullptr;
	libusb_bulk_transfer_t bulkTransfer = nullptr;
	libusb_error_name_t errorName = nullptr;

	/// Loaded with every function found, or null.
	static std::unique_ptr<Libusb> load() {
		auto usb = std::make_unique<Libusb>();
		usb->library = dlopen("libusb-1.0.so.0", RTLD_NOW | RTLD_LOCAL);
		if (usb->library == nullptr) {
			return nullptr;
		}
		bool found = true;
		auto get = [&](auto& function, char const* name) {
			function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(usb->library, name));
			found = found && function != nullptr;
		};
		get(usb->init, "libusb_init");
		get(usb->exit, "libusb_exit");
		get(usb->openDevice, "libusb_open_device_with_vid_pid");
		get(usb->claimInterface, "libusb_claim_interface");
		get(usb->releaseInterface, "libusb_release_interface");
		get(usb->close, "libusb_close");
		get(usb->bulkTransfer, "libusb_bulk_transfer");
		get(usb->errorName, "libusb_error_name");
		if (!found) {
			dlclose(usb->library);
			return nullptr;
		}
		return usb;
	}
	~Libusb() {
		if (library != nullptr) {
			dlclose(library);
		}
	}
};

std::unique_ptr<Push2UsbDisplay> Push2UsbDisplay::open(bool quiet) {
	// quiet: the lines below are a first look's; a look again says nothing (the runner says when it is found).
	auto const say = [quiet](char const* why, char const* detail = "") {
		if (!quiet) {
			std::fprintf(stderr, "Push 2 display: %s%s; running without it\n", why, detail);
		}
	};
	auto usb = Libusb::load();
	if (!usb) {
		say("libusb not available (libusb-1.0.so.0)");
		return nullptr;
	}
	libusb_context* context = nullptr;
	if (int const r = usb->init(&context); r != 0) {
		say("libusb won't start: ", usb->errorName(r));
		return nullptr;
	}
	libusb_device_handle* device = usb->openDevice(context, kVendor, kProduct);
	if (device == nullptr) {
		say("no Push 2 (USB 2982:1967) found or it can't be opened");
		usb->exit(context);
		return nullptr;
	}
	if (int const r = usb->claimInterface(device, kDisplayInterface); r != 0) {
		say("can't claim its interface 0 (in use?): ", usb->errorName(r));
		usb->close(device);
		usb->exit(context);
		return nullptr;
	}
	return std::unique_ptr<Push2UsbDisplay>(new Push2UsbDisplay(std::move(usb), context, device));
}

Push2UsbDisplay::Push2UsbDisplay(std::unique_ptr<Libusb> usb, libusb_context* context, libusb_device_handle* device)
    : usb_(std::move(usb)), context_(context), device_(device) {
}

Push2UsbDisplay::~Push2UsbDisplay() {
	usb_->releaseInterface(device_, kDisplayInterface);
	usb_->close(device_);
	usb_->exit(context_);
}

bool Push2UsbDisplay::write(std::span<uint8_t const> transfer) {
	if (!isDisplayTransfer(transfer)) {
		if (refused_++ == 0) {
			std::fprintf(stderr, "Push 2 display: refused a %zu-byte transfer that is neither the frame header nor a "
			                     "16 KB chunk\n", transfer.size());
		}
		return false;
	}
	if (gone_) {
		return false; // the device went away: nothing more is sent this run
	}
	int sent = 0;
	// libusb takes a non-const buffer for both directions; an OUT transfer only reads it.
	int const r = usb_->bulkTransfer(device_, kDisplayEndpoint, const_cast<unsigned char*>(transfer.data()),
	                                 static_cast<int>(transfer.size()), &sent, kTimeoutMs);
	if (r == 0 && sent == static_cast<int>(transfer.size())) {
		return true;
	}
	if (failedWrites_++ == 0) {
		std::fprintf(stderr, "Push 2 display: a transfer failed (%s, %d of %zu bytes); that frame is dropped\n",
		             usb_->errorName(r), sent, transfer.size());
	}
	if (r == LIBUSB_ERROR_NO_DEVICE) {
		gone_ = true;
		std::fprintf(stderr, "Push 2 display: the Push 2 is gone; nothing more is sent to it this run\n");
	}
	return false;
}

} // namespace surface
