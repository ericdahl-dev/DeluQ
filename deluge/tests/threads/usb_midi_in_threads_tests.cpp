// USB MIDI in (Dex v6gzc943): the input ring between the MIDI writer's thread (usb_midi::Out::start(), reading ports) and the
// firmware thread (here the test's thread, taking each slot's input as usb_cstd_usb_task() does), under
// ThreadSanitizer. A port sends a counted stream while it is unplugged and plugged back; whatever the engine side takes
// is in order, from one connection at a time, and nothing races.
#include "CppUTest/TestHarness.h"
#include "usb_midi_out.h"
#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>

namespace {
/// A Midihub port whose keyboard sends 0, 1, 2 ... 127, 0 ... for as long as it is plugged in. Locked: the writer's
/// thread reads it, the test's unplugs it.
struct Keyboard {
	std::mutex mutex;
	bool plugged = true;
	uint8_t next = 0;
	int connection = 0;
};

class CountingPort : public surface::MidiPort {
public:
	explicit CountingPort(Keyboard& k) : k_(k) {}
	size_t read(std::span<uint8_t> into) override {
		std::lock_guard lock(k_.mutex);
		if (!k_.plugged) {
			return 0;
		}
		size_t const n = std::min<size_t>(into.size(), 7);
		for (size_t i = 0; i < n; i++) {
			into[i] = k_.next;
			k_.next = uint8_t((k_.next + 1) & 0x7F);
		}
		return n;
	}
	size_t write(std::span<uint8_t const> bytes) override { return bytes.size(); }
	bool outputEmpty() override { return true; }
	bool gone() override {
		std::lock_guard lock(k_.mutex);
		return !k_.plugged;
	}

private:
	Keyboard& k_;
};

/// A port whose input is a pipe's reading end, which the writer asks with poll(), as it asks a card's.
class PipePort : public surface::MidiPort {
public:
	explicit PipePort(int file) : file_(file) {}
	size_t read(std::span<uint8_t> into) override {
		ssize_t const n = ::read(file_, into.data(), into.size());
		return n > 0 ? size_t(n) : 0;
	}
	int inputFile() const override { return file_; }
	size_t write(std::span<uint8_t const> bytes) override { return bytes.size(); }
	bool outputEmpty() override { return true; }

private:
	int file_;
};
} // namespace

TEST_GROUP(UsbMidiInThreads){};

TEST(UsbMidiInThreads, InputTakenOnTheFirmwareThreadIsInOrderAcrossReplugs) {
	Keyboard keyboard;
	usb_midi::PortInfo const port{.address = "hw:1,0,0", .name = "Midihub MH-24V00BD A", .usbId = "16d0:0c9c"};
	usb_midi::Out out({.list =
	                       [&] {
		                       std::lock_guard lock(keyboard.mutex);
		                       return keyboard.plugged ? std::vector{port} : std::vector<usb_midi::PortInfo>{};
	                       },
	                   .open = [&](usb_midi::PortInfo const&) -> std::unique_ptr<surface::MidiPort> {
		                   std::lock_guard lock(keyboard.mutex);
		                   keyboard.connection++;
		                   keyboard.next = 0; // a new connection counts from 0
		                   return std::make_unique<CountingPort>(keyboard);
	                   },
	                   .log = [](std::string const&) {},
	                   .lookEverySeconds = 0.01});
	out.start();
	auto const started = std::chrono::steady_clock::now();
	int expected = -1; // the next byte due; -1 until the first connection is found
	int founds = 0;
	int replugs = 0;
	int connectionsRead = 0;     ///< Connections at least one byte was taken from
	bool readThisConnection = false;
	while (std::chrono::steady_clock::now() - started < std::chrono::milliseconds(400)) {
		usb_midi::Event event{};
		while (out.nextEvent(event)) {
			if (event.kind == usb_midi::Event::Kind::found) {
				expected = 0; // a new connection counts from 0; what's left of the last one is dropped
				founds++;
				readThisConnection = false;
			}
		}
		// At most a ring's worth a round, as the firmware thread takes no more than its stream has room for: the
		// writer (real-time, on deadlines) can fill the ring faster than this thread checks each byte under TSan.
		uint8_t chunk[64];
		size_t left = usb_midi::kRingBytes;
		for (size_t n; left > 0 && (n = out.takeInput(0, chunk)) > 0; left -= std::min(left, n)) {
			for (size_t i = 0; i < n; i++) {
				CHECK(expected >= 0);
				LONGS_EQUAL(expected, chunk[i]);
				expected = (expected + 1) & 0x7F;
			}
			if (!readThisConnection) {
				readThisConnection = true;
				connectionsRead++;
			}
		}
		// Unplugged and plugged back every 40 ms, five times.
		auto const elapsed = std::chrono::steady_clock::now() - started;
		if (replugs < 10 && elapsed > std::chrono::milliseconds(40 * (replugs + 1))) {
			std::lock_guard lock(keyboard.mutex);
			keyboard.plugged = !keyboard.plugged;
			replugs++;
		}
		std::this_thread::sleep_for(std::chrono::microseconds(500));
	}
	out.stop();
	CHECK(founds > 2);
	CHECK(connectionsRead >= 2); // in order across a replug, not merely nothing taken

}

// Two ports asked with one poll(): what is sent to each, on another thread than the writer's, arrives whole and in order
// on its own slot.
TEST(UsbMidiInThreads, PortsAskedTogetherEachGiveAllTheyWereSent) {
	constexpr int kBytes = 1000;
	std::array<std::array<int, 2>, 2> pipes{};
	for (auto& ends : pipes) {
		CHECK_EQUAL(0, pipe2(ends.data(), O_NONBLOCK));
	}
	usb_midi::Out out({.list =
	                       [] {
		                       return std::vector<usb_midi::PortInfo>{
		                           {.address = "hw:1,0,0", .name = "Box 1", .usbId = "1234:0001"},
		                           {.address = "hw:1,0,1", .name = "Box 2", .usbId = "1234:0001", .subdevice = 1}};
	                       },
	                   .open = [&](usb_midi::PortInfo const& port) -> std::unique_ptr<surface::MidiPort> {
		                   return std::make_unique<PipePort>(pipes[size_t(port.subdevice)][0]);
	                   },
	                   .log = [](std::string const&) {},
	                   .lookEverySeconds = 0.01});
	out.start();
	std::array<int, 2> sent{};
	std::array<int, 2> taken{};
	auto const until = std::chrono::steady_clock::now() + std::chrono::seconds(20); // far more than it needs
	while ((taken[0] < kBytes || taken[1] < kBytes) && std::chrono::steady_clock::now() < until) {
		usb_midi::Event event{};
		while (out.nextEvent(event)) {
		}
		for (size_t port = 0; port < 2; port++) {
			uint8_t const next = uint8_t((sent[port] + int(port)) & 0x7F); // port 2 counts from 1
			if (sent[port] < kBytes && ::write(pipes[port][1], &next, 1) == 1) {
				sent[port]++;
			}
			std::array<uint8_t, 64> chunk{};
			size_t const n = out.takeInput(int(port), chunk);
			for (size_t i = 0; i < n; i++) {
				LONGS_EQUAL((taken[port] + int(port)) & 0x7F, chunk[i]);
				taken[port]++;
			}
		}
		std::this_thread::sleep_for(std::chrono::microseconds(50));
	}
	out.stop();
	for (auto const& ends : pipes) {
		close(ends[0]);
		close(ends[1]);
	}
	LONGS_EQUAL(kBytes, taken[0]);
	LONGS_EQUAL(kBytes, taken[1]);
}
