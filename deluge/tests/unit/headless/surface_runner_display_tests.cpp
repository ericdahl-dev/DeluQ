// What the Push 2's display and the HDMI mirror get for an OLED frame the firmware queues, through the whole surface
// runner: the bytes pinned from the documented format (display_pin.h). Needs only the serial ports module and the
// surface adapter, not the firmware: HeadlessTests runs it, and so does ThreadTests (../../threads), under
// ThreadSanitizer.
#include "CppUTest/TestHarness.h"
extern "C" {
#include "drivers/oled/oled.h"
}
#include "display_pin.h"
#include "hdmi_shm.h"
#include "surface_runner.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace {
struct BorrowedSink : surface::DisplaySink {
	explicit BorrowedSink(surface::DisplaySink& s) : sink(s) {}
	bool write(std::span<uint8_t const> transfer) override { return sink.write(transfer); }
	surface::DisplaySink& sink;
};

/// A display that counts the frames begun (their headers).
struct CountingSink : surface::DisplaySink {
	bool write(std::span<uint8_t const> transfer) override {
		begun += transfer.size() == surface::kDisplayFrameHeader.size() ? 1 : 0;
		return true;
	}
	std::atomic<int> begun{0};
};

/// The Push 2's MIDI port with a driver that never finishes sending, so the runner's stop waits out its whole deadline;
/// it notes how many frames the display had begun when the Live mode command came (Push 2 doc, MIDI Mode: mode 0).
struct StuckPort : surface::MidiPort {
	explicit StuckPort(CountingSink const& d) : display(d) {}
	size_t read(std::span<uint8_t> /*into*/) override { return 0; }
	size_t write(std::span<uint8_t const> bytes) override {
		constexpr uint8_t kLive[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x00, 0xF7};
		if (std::ranges::equal(bytes, kLive)) {
			begunAtLiveMode = display.begun.load();
		}
		return bytes.size();
	}
	bool outputEmpty() override { return false; }
	CountingSink const& display;
	static inline std::atomic<int> begunAtLiveMode{-1}; ///< Static: the runner destroys the port before the test looks
};

/// The Push 2's MIDI port, played from the test: bytes queued are read by the runner; whatever it sends is taken.
struct PlayedPort : surface::MidiPort {
	size_t read(std::span<uint8_t> into) override {
		std::lock_guard lock(mutex);
		size_t n = 0;
		while (n < into.size() && !queued.empty()) {
			into[n++] = queued.front();
			queued.pop_front();
		}
		return n;
	}
	size_t write(std::span<uint8_t const> bytes) override { return bytes.size(); }
	bool outputEmpty() override { return true; }
	void play(std::initializer_list<uint8_t> bytes) {
		std::lock_guard lock(mutex);
		queued.insert(queued.end(), bytes);
	}
	std::mutex mutex;
	std::deque<uint8_t> queued;
};
struct BorrowedPlayedPort : surface::MidiPort {
	explicit BorrowedPlayedPort(PlayedPort& p) : port(p) {}
	size_t read(std::span<uint8_t> into) override { return port.read(into); }
	size_t write(std::span<uint8_t const> bytes) override { return port.write(bytes); }
	bool outputEmpty() override { return port.outputEmpty(); }
	PlayedPort& port;
};

/// Waits (up to 2 s) until the sink has this many whole frames; the frames then.
std::vector<uint64_t> waitForFrames(display_pin::HashingSink const& sink, size_t count) {
	for (int i = 0; i < 2000 && sink.frames().size() < count; i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return sink.frames();
}
} // namespace

TEST_GROUP(SurfaceRunnerDisplay){};

// Each image queued goes to the Push 2's display as the header and its frame, byte for byte; and the HDMI mirror holds
// the last one's pixels.
TEST(SurfaceRunnerDisplay, EachOledImageQueuedReachesThePush2AndTheMirrorAsPinned) {
	for (auto const& pin : display_pin::pins()) {
		display_pin::HashingSink sink;
		surface::Runner runner;
		runner.start({.hdmiMirror = true, .openPush2Display = [&sink] {
			              return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(sink));
		              }});
		enqueueOLEDFrame(pin.image.data());
		for (int i = 0; i < 2000 && sink.frames().empty(); i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		auto const stats = runner.stop();

		CHECK_EQUAL(1, stats.firmwareFrames);
		auto const frames = sink.frames();
		CHECK_TEXT(!frames.empty(), pin.name);
		for (auto const frame : frames) {
			CHECK_TEXT(frame == pin.wire, pin.name);
		}
		CHECK_EQUAL(0, sink.misplaced());

		CHECK(stats.mirrorOpen);
		auto const mirror = surface::hdmi::MappedMirror::open();
		CHECK(mirror != nullptr);
		surface::hdmi::MirrorSnapshot shown;
		CHECK(surface::hdmi::readMirror(mirror->shared(), shown));
		std::vector<uint8_t> pixels;
		for (uint16_t const pixel : shown.pixels) {
			pixels.push_back(static_cast<uint8_t>(pixel));
			pixels.push_back(static_cast<uint8_t>(pixel >> 8));
		}
		CHECK_TEXT(display_pin::hash(pixels) == pin.pixels, pin.name);
	}
}

// Once the runner is stopping, the display gets no more repeats: at most the frame already begun when the Live mode
// command goes, however long the MIDI port takes to finish (here the stop's whole 0.7 s deadline, at 100 repeats a
// second). The Push 2 is Ableton's again by then.
TEST(SurfaceRunnerDisplay, TheDisplayGetsNoRepeatsOnceTheRunnerIsStopping) {
	CountingSink display;
	StuckPort::begunAtLiveMode = -1;
	surface::Runner runner;
	runner.start({.repeatSeconds = 0.01,
	              .openPush2Display = [&display] { return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(display)); },
	              .push2Midi = true,
	              .openPush2Midi = [&display] { return std::unique_ptr<surface::MidiPort>(new StuckPort(display)); }});
	enqueueOLEDFrame(display_pin::pins()[0].image.data());
	for (int i = 0; i < 2000 && display.begun < 3; i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(display.begun >= 3);
	runner.stop();
	CHECK(StuckPort::begunAtLiveMode >= 0);
	CHECK(display.begun - StuckPort::begunAtLiveMode <= 1);
}

// Mix (CC 112, push2-ux-spec section 3): the display shows the Mix page in place of the OLED, and so does the HDMI
// mirror; a page that didn't change isn't sent again. Session (CC 51), a view button,
// brings the OLED back at once. With no engine state the page says STARTING, which doesn't change.
TEST(SurfaceRunnerDisplay, MixShowsTheMixPageInPlaceOfTheOledAndAViewButtonBringsItBack) {
	auto const pins = display_pin::pins(); // by value: a reference into the call's result would dangle
	auto const& pin = pins[2];
	display_pin::HashingSink sink;
	PlayedPort port;
	surface::Runner runner;
	runner.start({.repeatSeconds = 3600, // no repeats: every frame here is one the runner chose to send
	              .hdmiMirror = true,
	              .openPush2Display = [&sink] { return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(sink)); },
	              .push2Midi = true,
	              .openPush2Midi = [&port] { return std::unique_ptr<surface::MidiPort>(new BorrowedPlayedPort(port)); }});
	enqueueOLEDFrame(pin.image.data());
	CHECK_EQUAL(1, waitForFrames(sink, 1).size());

	port.play({0xB0, 112, 127, 0xB0, 112, 0});
	auto frames = waitForFrames(sink, 2);
	CHECK_EQUAL(2, frames.size());
	CHECK(frames[1] != pin.wire);
	surface::hdmi::MirrorSnapshot shown;
	auto const mirror = surface::hdmi::MappedMirror::open();
	CHECK(mirror != nullptr);
	CHECK(surface::hdmi::readMirror(mirror->shared(), shown));
	std::vector<uint8_t> pixels;
	for (uint16_t const pixel : shown.pixels) {
		pixels.push_back(static_cast<uint8_t>(pixel));
		pixels.push_back(static_cast<uint8_t>(pixel >> 8));
	}
	CHECK(display_pin::hash(pixels) != pin.pixels); // the page, not the OLED
	std::this_thread::sleep_for(std::chrono::milliseconds(400)); // four of the page's draws
	CHECK_EQUAL(2, sink.frames().size());

	port.play({0xB0, 51, 127, 0xB0, 51, 0});
	frames = waitForFrames(sink, 3);
	CHECK_EQUAL(3, frames.size());
	CHECK(frames[2] == pin.wire);
	auto const stats = runner.stop();
	CHECK_EQUAL(1, stats.mixPictures);
}
