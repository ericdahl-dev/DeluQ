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
#include <chrono>
#include <memory>
#include <thread>

namespace {
struct BorrowedSink : surface::DisplaySink {
	explicit BorrowedSink(surface::DisplaySink& s) : sink(s) {}
	bool write(std::span<uint8_t const> transfer) override { return sink.write(transfer); }
	surface::DisplaySink& sink;
};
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
