// The surface runner (surface_runner.h) on its thread and the Push 2's display writer on its own, while this thread
// plays the firmware: it lights LEDs and reads presses over the PIC link through the firmware's own C functions
// (serial ports module) and queues OLED frames, all at once. Under ThreadSanitizer (scripts/thread-tests.sh) a data
// race between any two of the three threads stops the run. The Push 2's MIDI port and display are fakes the test keeps,
// locked: the runner's thread uses the port, the display writer's the display.
#include "CppUTest/TestHarness.h"
extern "C" {
#include "RZA1/cpu_specific.h" // the host's: no uncached mirror, for bufferPICUart()
#include "RZA1/uart/sio_char.h"
#include "drivers/oled/oled.h"
}
#include "definitions.h"
#include "pic_protocol.h"
#include "surface_runner.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using Bytes = std::vector<uint8_t>;
using Clock = std::chrono::steady_clock;

/// Push 2 doc, MIDI Mode and Device Inquiry: the User mode command, whose reply is the same message, and the identity
/// request, with the doc's example reply (version 1.0, build 47).
Bytes const kUserMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7};
Bytes const kIdentityRequest{0xF0, 0x7E, 0x01, 0x06, 0x01, 0xF7};
Bytes const kIdentityReply{0xF0, 0x7E, 0x01, 0x06, 0x02, 0x00, 0x21, 0x1D, 0x67, 0x32, 0x02, 0x00,
                           0x01, 0x00, 0x2F, 0x00, 0x73, 0x4D, 0x1F, 0x08, 0x00, 0x01, 0xF7};

/// The Push 2's MIDI port: what the test gives arrives as one burst per read; everything written is kept, and sent
/// at once (its buffer always empty). It answers the runner's start as the Push 2 does: User mode once it is asked
/// for, the identity once that is.
class FakePort : public surface::MidiPort {
public:
	size_t read(std::span<uint8_t> into) override {
		std::lock_guard lock(mutex_);
		if (arrived_.empty()) {
			return 0;
		}
		Bytes& burst = arrived_.front();
		size_t const n = std::min(into.size(), burst.size());
		std::copy_n(burst.begin(), n, into.begin());
		burst.erase(burst.begin(), burst.begin() + n);
		if (burst.empty()) {
			arrived_.pop_front();
		}
		return n;
	}
	size_t write(std::span<uint8_t const> bytes) override {
		std::lock_guard lock(mutex_);
		written_.insert(written_.end(), bytes.begin(), bytes.end());
		if (!userModeAnswered_ && contains(kUserMode)) {
			userModeAnswered_ = true;
			arrived_.push_back(kUserMode);
		}
		if (!identityAnswered_ && contains(kIdentityRequest)) {
			identityAnswered_ = true;
			arrived_.push_back(kIdentityReply);
		}
		return bytes.size();
	}
	bool outputEmpty() override { return true; }
	void arrive(Bytes burst) {
		std::lock_guard lock(mutex_);
		arrived_.push_back(std::move(burst));
	}
	/// How many times needle appears in what was written.
	size_t timesWritten(Bytes const& needle) {
		std::lock_guard lock(mutex_);
		size_t times = 0;
		for (auto at = written_.begin();
		     (at = std::search(at, written_.end(), needle.begin(), needle.end())) != written_.end(); at++) {
			times++;
		}
		return times;
	}

private:
	/// Whether needle is anywhere in what was written; the mutex held.
	bool contains(Bytes const& needle) const {
		return std::search(written_.begin(), written_.end(), needle.begin(), needle.end()) != written_.end();
	}
	std::mutex mutex_;
	std::deque<Bytes> arrived_;
	Bytes written_;
	bool userModeAnswered_ = false;
	bool identityAnswered_ = false;
};

/// The Push 2's display: counts the transfers written to it.
class CountingDisplay : public surface::DisplaySink {
public:
	bool write(std::span<uint8_t const> /*transfer*/) override {
		std::lock_guard lock(mutex_);
		writes_++;
		return true;
	}
	size_t writes() {
		std::lock_guard lock(mutex_);
		return writes_;
	}

private:
	std::mutex mutex_;
	size_t writes_ = 0;
};

/// What the runner owns, passing everything to what the test keeps.
struct BorrowedPort : surface::MidiPort {
	explicit BorrowedPort(FakePort& p) : port(p) {}
	size_t read(std::span<uint8_t> into) override { return port.read(into); }
	size_t write(std::span<uint8_t const> bytes) override { return port.write(bytes); }
	bool outputEmpty() override { return port.outputEmpty(); }
	FakePort& port;
};
struct BorrowedDisplay : surface::DisplaySink {
	explicit BorrowedDisplay(CountingDisplay& d) : display(d) {}
	bool write(std::span<uint8_t const> transfer) override { return display.write(transfer); }
	CountingDisplay& display;
};

/// The firmware lights or puts out an LED (pic.h's PIC::setLEDOn() and setLEDOff(), then PIC::flush()).
void firmwareSetsLed(uint8_t led, bool on) {
	bufferPICUart(static_cast<char>((on ? pic_protocol::kSetLedOn : pic_protocol::kSetLedOff) + led));
	uartFlushIfNotSending(UART_ITEM_PIC);
}
} // namespace

TEST_GROUP(SurfaceRunnerThreads){};

// For half a second the firmware (this thread) queues OLED frames and lights and puts out shift's LED (index 8), while
// the Push 2 presses and releases shift (CC 49, B0 31 7F and B0 31 00): the frames reach the display, on the display
// writer's thread; every LED change reaches the port, as the Push 2's shift lit and unlit; and the presses reach the
// firmware's reads of the PIC link.
TEST(SurfaceRunnerThreads, TheFirmwareThePush2AndItsDisplayAllAtOnce) {
	FakePort port;
	CountingDisplay display;
	surface::Runner runner;
	runner.start({.push2Display = true,
	              .hdmiMirror = false,
	              .openPush2Display = [&display] { return std::unique_ptr<surface::DisplaySink>(new BorrowedDisplay(display)); },
	              .push2Midi = true,
	              .openPush2Midi = [&port] { return std::unique_ptr<surface::MidiPort>(new BorrowedPort(port)); }});
	std::array<uint8_t, 768> frame{};
	uint32_t frames = 0;
	uint32_t lit = 0;
	uint32_t picBytesRead = 0;
	auto const end = Clock::now() + std::chrono::milliseconds(500);
	for (uint32_t round = 0; Clock::now() < end; round++) {
		std::fill(frame.begin(), frame.end(), static_cast<uint8_t>(round));
		enqueueOLEDFrame(frame.data());
		frames++;
		bool const on = round % 2 == 0;
		firmwareSetsLed(8, on);
		lit += on ? 1 : 0;
		port.arrive({0xB0, 0x31, static_cast<uint8_t>(on ? 0x7F : 0x00)});
		char byte = 0;
		while (uartGetChar(UART_ITEM_PIC, &byte) != 0) {
			picBytesRead++;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	firmwareSetsLed(8, false);
	std::this_thread::sleep_for(std::chrono::milliseconds(50)); // a pump or more, for the last LED and presses
	char byte = 0;
	while (uartGetChar(UART_ITEM_PIC, &byte) != 0) {
		picBytesRead++;
	}
	auto const stats = runner.stop();
	CHECK(frames > 10);
	CHECK(display.writes() > 0);
	CHECK(stats.firmwareFrames > 0);
	CHECK(port.timesWritten({0xB0, 0x31, 0x7F}) >= 1);
	CHECK(port.timesWritten({0xB0, 0x31, 0x00}) >= 1);
	CHECK(stats.midiIn > 0);
	CHECK(picBytesRead > 0);
}
