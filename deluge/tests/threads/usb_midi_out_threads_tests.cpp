// USB MIDI out (usb_midi_out.h) on its two threads, under ThreadSanitizer: the engine's side sends from one thread (the
// firmware thread's place) while the MIDI writer runs on its own. Every call to a port comes from the writer's thread,
// never from the sender's, and nothing is lost or reordered on the way.
#include "CppUTest/TestHarness.h"
#include "usb_midi_out.h"
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {
/// What the port got and on which threads; read by the test once the writer has stopped.
struct Record {
	std::mutex mutex;
	std::vector<uint8_t> bytes;
	std::vector<std::thread::id> callers; ///< The thread of each call to the port
};

class RecordingPort : public surface::MidiPort {
public:
	explicit RecordingPort(std::shared_ptr<Record> record) : record_(std::move(record)) {}
	size_t read(std::span<uint8_t> /*into*/) override {
		note();
		return 0;
	}
	size_t write(std::span<uint8_t const> bytes) override {
		note();
		std::lock_guard lock(record_->mutex);
		record_->bytes.insert(record_->bytes.end(), bytes.begin(), bytes.end());
		return bytes.size();
	}
	bool outputEmpty() override {
		note();
		return true;
	}
	bool gone() override {
		note();
		return false;
	}

private:
	void note() {
		std::lock_guard lock(record_->mutex);
		record_->callers.push_back(std::this_thread::get_id());
	}
	std::shared_ptr<Record> record_;
};
} // namespace

TEST_GROUP(UsbMidiOutThreads){};

// The firmware thread sends 2000 notes while the writer runs: the port is never called from the firmware thread (a
// rawmidi call there could wait), and every note arrives, in order.
TEST(UsbMidiOutThreads, ThePortIsOnlyEverCalledFromTheWritersThread) {
	auto record = std::make_shared<Record>();
	usb_midi::Out out({.list = [] {
		                   return std::vector<usb_midi::PortInfo>{
		                       {.address = "hw:1,0,0", .name = "Midihub MH-24V00BD A", .usbId = "16d0:0c9c"}};
	                   },
	                   .open = [record](usb_midi::PortInfo const&) -> std::unique_ptr<surface::MidiPort> {
		                   return std::make_unique<RecordingPort>(record);
	                   },
	                   .log = [](std::string const&) {},
	                   .lookEverySeconds = 1.0});
	out.start();
	std::thread::id const firmware = std::this_thread::get_id();
	usb_midi::Event event{};
	auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (!out.nextEvent(event) && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(event.kind == usb_midi::Event::Kind::found);
	int sent = 0;
	for (int i = 0; i < 2000; i++) {
		uint8_t const note[] = {0x90, uint8_t(i % 128), uint8_t(1 + i % 127)};
		while (!out.send(event.slot, note)) {
			std::this_thread::yield(); // the ring full: the writer empties it
		}
		sent++;
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	out.stop();
	std::lock_guard lock(record->mutex);
	for (std::thread::id const caller : record->callers) {
		CHECK(caller != firmware);
	}
	size_t const allNotesOff = 16 * 3;
	CHECK_EQUAL(allNotesOff + 3 * size_t(sent), record->bytes.size());
	for (int i = 0; i < sent; i++) {
		size_t const at = allNotesOff + 3 * size_t(i);
		CHECK_EQUAL(0x90, record->bytes[at]);
		CHECK_EQUAL(i % 128, record->bytes[at + 1]);
		CHECK_EQUAL(1 + i % 127, record->bytes[at + 2]);
	}
}

// The port plugged and unplugged over and over while the firmware thread sends and takes the events: the writer clears
// a ring as it opens the port again (dropping what was for the old connection) while the sender pushes into it, and
// the found and gone events cross between them. Under ThreadSanitizer: no data race. And a sender that keeps the ring
// busy doesn't keep the writer from looking for ports: it finds each plug and unplug.
TEST(UsbMidiOutThreads, PlugsAndUnplugsWhileTheSenderRuns) {
	auto record = std::make_shared<Record>();
	std::atomic<bool> plugged{true};
	usb_midi::Out out({.list =
	                       [&plugged] {
		                       std::vector<usb_midi::PortInfo> there;
		                       if (plugged.load()) {
			                       there.push_back(
			                           {.address = "hw:1,0,0", .name = "Midihub MH-24V00BD A", .usbId = "16d0:0c9c"});
		                       }
		                       return there;
	                       },
	                   .open = [record](usb_midi::PortInfo const&) -> std::unique_ptr<surface::MidiPort> {
		                   return std::make_unique<RecordingPort>(record);
	                   },
	                   .log = [](std::string const&) {},
	                   .lookEverySeconds = 0.002});
	out.start();
	std::atomic<bool> done{false};
	int found = 0;
	int gone = 0;
	std::thread sender([&] {
		usb_midi::Event event{};
		int slot = -1;
		uint8_t i = 0;
		while (!done.load()) {
			while (out.nextEvent(event)) {
				found += event.kind == usb_midi::Event::Kind::found;
				gone += event.kind == usb_midi::Event::Kind::gone;
				slot = event.kind == usb_midi::Event::Kind::found ? event.slot : -1;
			}
			if (slot >= 0) {
				uint8_t const on[] = {0x90, uint8_t(i++ & 0x7F), 100};
				uint8_t const off[] = {0x80, on[1], 0};
				out.send(slot, on);
				out.send(slot, off);
				out.sendOwed();
			}
			std::this_thread::yield();
		}
	});
	for (int i = 0; i < 20; i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
		plugged.store(!plugged.load());
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	done.store(true);
	sender.join();
	out.stop();
	CHECK(found >= 2);
	CHECK(gone >= 1);
}
