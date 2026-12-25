// The test's USB, for the surface runner's tests: a Push 2 that is plugged in or not, its display and its MIDI port as the
// runner opens them, what the runner wrote to it, and what it sent the firmware. While unplugged nothing opens, a display
// transfer fails (as libusb's does with no device) and the MIDI port says it is gone (as ALSA's does).
#pragma once
extern "C" {
#include "RZA1/uart/sio_char.h"
}
#include "definitions.h"
#include "midi_port.h"
#include "pretend_push.h"
#include "push2_display.h"
#include "surface_runner.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace fake_usb {
using Bytes = std::vector<uint8_t>;

/// Push 2 doc, MIDI Mode and Device Inquiry: the User mode command, whose reply is the same message, the Live mode
/// command, and the identity request with the doc's example reply (version 1.0, build 47).
inline Bytes const kUserMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7};
inline Bytes const kLiveMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x00, 0xF7};
inline Bytes const kIdentityRequest{0xF0, 0x7E, 0x01, 0x06, 0x01, 0xF7};
inline Bytes const kIdentityReply{0xF0, 0x7E, 0x01, 0x06, 0x02, 0x00, 0x21, 0x1D, 0x67, 0x32, 0x02, 0x00,
                           0x01, 0x00, 0x2F, 0x00, 0x73, 0x4D, 0x1F, 0x08, 0x00, 0x01, 0xF7};
inline bool contains(Bytes const& all, Bytes const& part) {
	return std::search(all.begin(), all.end(), part.begin(), part.end()) != all.end();
}

/// The test's USB: a Push 2 that is plugged in or not. Each time it is plugged in is a new connection: what was written
/// to the last one is forgotten, as a Push 2 switched on again has forgotten it. Locked: the test's thread, the
/// runner's and the Push screen's all use it.
class FakeUsb {
public:
	void plug() {
		std::lock_guard lock(mutex_);
		plugged_ = true;
		connection_++;
		written_.clear();
		arrived_.clear();
		framesBegun_ = 0;
		userModeAnswered_ = identityAnswered_ = false;
	}
	void unplug() {
		std::lock_guard lock(mutex_);
		plugged_ = false;
	}
	/// Bytes from the Push 2 (a press), read by the runner at its next pump.
	void arrive(Bytes burst) {
		std::lock_guard lock(mutex_);
		arrived_.push_back(std::move(burst));
	}
	/// As Runner::Options::openPush2Display and openPush2Midi: nothing while unplugged.
	std::unique_ptr<surface::DisplaySink> openDisplay() {
		std::lock_guard lock(mutex_);
		displayLooks_++;
		return plugged_ ? std::unique_ptr<surface::DisplaySink>(new Display(*this, connection_)) : nullptr;
	}
	std::unique_ptr<surface::MidiPort> openMidi() {
		std::lock_guard lock(mutex_);
		midiLooks_++;
		return plugged_ ? std::unique_ptr<surface::MidiPort>(new Port(*this, connection_)) : nullptr;
	}
	/// Display frames begun (their headers) on this connection.
	int framesBegun() {
		std::lock_guard lock(mutex_);
		return framesBegun_;
	}
	/// Each write to the MIDI port, over all connections: whole messages, as this port takes all it is offered.
	std::vector<Bytes> messages() {
		std::lock_guard lock(mutex_);
		return messages_;
	}
	/// Every byte written to the MIDI port on this connection.
	Bytes written() {
		std::lock_guard lock(mutex_);
		return written_;
	}
	int displayLooks() {
		std::lock_guard lock(mutex_);
		return displayLooks_;
	}
	int midiLooks() {
		std::lock_guard lock(mutex_);
		return midiLooks_;
	}
	/// A pretend Push 2 with a palette, for the tests of it: it answers everything itself, and keeps what it holds over
	/// connections and runs. Without one, only the start's commands are answered.
	void connect(pretend::Push& push) { push_ = &push; }
	/// Something asked of it, or done to it, while the runner's thread may be writing to it.
	template <typename F>
	auto withPush(F&& f) {
		std::lock_guard lock(mutex_);
		return f(*push_);
	}

private:
	/// Whether this connection is the one plugged in now. Call it locked.
	bool live(int connection) const { return plugged_ && connection == connection_; }

	struct Display : surface::DisplaySink {
		Display(FakeUsb& u, int c) : usb(u), connection(c) {}
		bool write(std::span<uint8_t const> transfer) override {
			std::lock_guard lock(usb.mutex_);
			if (!usb.live(connection)) {
				return false; // libusb: LIBUSB_ERROR_NO_DEVICE
			}
			usb.framesBegun_ += transfer.size() == surface::kDisplayFrameHeader.size() ? 1 : 0;
			return true;
		}
		FakeUsb& usb;
		int connection;
	};
	/// It answers the runner's start as the Push 2 does: User mode once it is asked for, the identity once that is.
	struct Port : surface::MidiPort {
		Port(FakeUsb& u, int c) : usb(u), connection(c) {}
		size_t read(std::span<uint8_t> into) override {
			std::lock_guard lock(usb.mutex_);
			if (!usb.live(connection) || usb.arrived_.empty()) {
				return 0;
			}
			Bytes& burst = usb.arrived_.front();
			size_t const n = std::min(into.size(), burst.size());
			std::copy_n(burst.begin(), n, into.begin());
			burst.erase(burst.begin(), burst.begin() + long(n));
			if (burst.empty()) {
				usb.arrived_.pop_front();
			}
			return n;
		}
		size_t write(std::span<uint8_t const> bytes) override {
			std::lock_guard lock(usb.mutex_);
			if (!usb.live(connection)) {
				return 0; // rawmidi: -ENODEV, nothing taken
			}
			usb.written_.insert(usb.written_.end(), bytes.begin(), bytes.end());
			usb.messages_.emplace_back(bytes.begin(), bytes.end());
			if (usb.push_ != nullptr) { // the runner offers whole messages, and this port takes all it is offered
				if (bytes[0] != 0xF0) {
					usb.push_->message(bytes[0], bytes[1], bytes[2]);
				}
				else if (Bytes reply = usb.push_->sysex(bytes); !reply.empty()) {
					usb.arrived_.push_back(std::move(reply));
				}
				return bytes.size();
			}
			if (!usb.userModeAnswered_ && contains(usb.written_, kUserMode)) {
				usb.userModeAnswered_ = true;
				usb.arrived_.push_back(kUserMode);
			}
			if (!usb.identityAnswered_ && contains(usb.written_, kIdentityRequest)) {
				usb.identityAnswered_ = true;
				usb.arrived_.push_back(kIdentityReply);
			}
			return bytes.size();
		}
		bool outputEmpty() override { return true; }
		bool gone() override {
			std::lock_guard lock(usb.mutex_);
			return !usb.live(connection);
		}
		FakeUsb& usb;
		int connection;
	};

	std::mutex mutex_;
	bool plugged_ = false;
	int connection_ = 0;
	int framesBegun_ = 0;
	Bytes written_;
	std::vector<Bytes> messages_;
	std::deque<Bytes> arrived_;
	bool userModeAnswered_ = false;
	bool identityAnswered_ = false;
	int displayLooks_ = 0;
	int midiLooks_ = 0;
	pretend::Push* push_ = nullptr;
};

/// The runner on the fake USB, looking again every 20 ms (a second, on the board).
inline surface::Runner::Options onUsb(FakeUsb& usb, double lookAgainSeconds = 0.02) {
	return {.repeatSeconds = 0.05,
	        .openPush2Display = [&usb] { return usb.openDisplay(); },
	        .push2Midi = true,
	        .openPush2Midi = [&usb] { return usb.openMidi(); },
	        .lookAgainSeconds = lookAgainSeconds};
}

/// What the surface sent the firmware over the PIC link (the firmware's own reads), kept as it comes.
class PicBytes {
public:
	PicBytes() { take(); } // what earlier runs left
	/// Whether part has come, in order, reading what has arrived.
	bool has(Bytes const& part) {
		take();
		return contains(bytes_, part);
	}
	/// How many times part has come, reading what has arrived.
	int count(Bytes const& part) {
		take();
		int n = 0;
		for (auto at = bytes_.begin(); (at = std::search(at, bytes_.end(), part.begin(), part.end())) != bytes_.end(); ++at) {
			n++;
		}
		return n;
	}

private:
	void take() {
		char byte = 0;
		while (uartGetChar(UART_ITEM_PIC, &byte) != 0) {
			bytes_.push_back(static_cast<uint8_t>(byte));
		}
	}
	Bytes bytes_;
};

/// Waits up to 3 s for something to be so: whether it was.
template <typename F>
bool soon(F&& so) {
	for (int i = 0; i < 3000; i++) {
		if (so()) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return false;
}

} // namespace fake_usb
