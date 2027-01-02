// The Push screen (push_screen.h): pictures in, what reaches the display out, on which thread and when, and that
// whoever shows an image never waits for it. Run by SurfaceTests and, under ThreadSanitizer, by ThreadTests
// (../../threads).
#include "CppUTest/TestHarness.h"
#include "display_pin.h"
#include "push_screen.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

// A display that keeps each frame sent to it (its hash, as display_pin.h's sink), with the thread and the time of its
// header, and can be held: while held, a header's write waits, as a display busy with a frame's USB transfers would.
// It can also refuse headers.
class HeldDisplay : public surface::DisplaySink {
public:
	bool write(std::span<uint8_t const> transfer) override {
		std::unique_lock lock(mutex_);
		if (transfer.size() == surface::kDisplayFrameHeader.size()) {
			threads_.push_back(std::this_thread::get_id());
			headersAt_.push_back(Clock::now());
			changed_.notify_all();
			changed_.wait(lock, [this] { return !held_; });
			if (refusals_ > 0) {
				refusals_--;
				return false;
			}
		}
		transfers_++;
		frames_.write(transfer);
		changed_.notify_all();
		return true;
	}
	void hold() {
		std::lock_guard lock(mutex_);
		held_ = true;
	}
	void letGo() {
		std::lock_guard lock(mutex_);
		held_ = false;
		changed_.notify_all();
	}
	void refuse(int headers) {
		std::lock_guard lock(mutex_);
		refusals_ = headers;
	}
	/// Waits (up to 5 s) until this many headers have come: whether they have.
	bool waitForHeaders(size_t headers) {
		std::unique_lock lock(mutex_);
		return changed_.wait_for(lock, std::chrono::seconds(5), [&] { return headersAt_.size() >= headers; });
	}
	/// Waits (up to 5 s) until this many whole frames have come; the frames as they then are.
	std::vector<uint64_t> waitForFrames(size_t frames) {
		std::unique_lock lock(mutex_);
		changed_.wait_for(lock, std::chrono::seconds(5), [&] { return frames_.frames().size() >= frames; });
		return frames_.frames();
	}
	/// Transfers taken, headers and chunks.
	size_t transfers() {
		std::lock_guard lock(mutex_);
		return transfers_;
	}
	std::vector<std::thread::id> threads() {
		std::lock_guard lock(mutex_);
		return threads_;
	}
	std::vector<Clock::time_point> headersAt() {
		std::lock_guard lock(mutex_);
		return headersAt_;
	}

private:
	std::mutex mutex_;
	std::condition_variable changed_;
	display_pin::HashingSink frames_;
	std::vector<std::thread::id> threads_;
	std::vector<Clock::time_point> headersAt_;
	bool held_ = false;
	int refusals_ = 0;
	size_t transfers_ = 0;
};

auto const kPins = display_pin::pins();
auto const& kBlank = kPins[0];
auto const& kFull = kPins[1];
auto const& kNoise = kPins[2];
display_pin::OledPicture const kBlankShown(kBlank.image);
display_pin::OledPicture const kFullShown(kFull.image);
display_pin::OledPicture const kNoiseShown(kNoise.image);
/// No repeat comes during a test that isn't about repeats.
constexpr double kNoRepeat = 3600;
/// Nor does the stop's wait for a frame run out, however busy this computer is.
constexpr double kNoHurry = 3600;
} // namespace

TEST_GROUP(PushScreen){};

// An image shown reaches the display as its whole frame, on a thread that isn't the one that showed it.
TEST(PushScreen, AnImageShownReachesTheDisplayOnTheScreensOwnThread) {
	HeldDisplay display;
	surface::PushScreen screen(display, kNoRepeat);
	screen.show(kNoiseShown);
	CHECK((std::vector<uint64_t>{kNoise.wire}) == display.waitForFrames(1));
	auto const threads = display.threads();
	CHECK_EQUAL(1, threads.size());
	CHECK(threads[0] != std::this_thread::get_id());
}

// While the display is busy with a frame, show() returns at once, and the images shown meanwhile wait in one slot: the
// display gets only the latest of them next, and the ones it never got are counted.
TEST(PushScreen, WhileTheDisplayIsBusyShowReturnsAndOnlyTheLatestImageWaits) {
	HeldDisplay display;
	display.hold();
	surface::PushScreen screen(display, kNoRepeat);
	screen.show(kBlankShown);
	CHECK(display.waitForHeaders(1)); // the screen's thread is sending, held

	auto const before = Clock::now();
	screen.show(kFullShown);
	screen.show(kNoiseShown);
	auto const took = Clock::now() - before;
	display.letGo();

	CHECK(took < milliseconds(100));
	CHECK((std::vector<uint64_t>{kBlank.wire, kNoise.wire}) == display.waitForFrames(2));
	auto const counts = screen.stop();
	CHECK_EQUAL(2, counts.sent);
	CHECK_EQUAL(0, counts.failed);
	CHECK_EQUAL(1, counts.replaced);
}

// With no new image the last one is sent again each repeat interval, by the screen's own clock: nobody calls it
// meanwhile. (Never sooner than the interval; how much later is the scheduler's.)
TEST(PushScreen, TheLastImageIsSentAgainWithNobodyCalling) {
	HeldDisplay display;
	surface::PushScreen screen(display, 0.2);
	screen.show(kNoiseShown);
	auto frames = display.waitForFrames(3);
	screen.stop();
	CHECK(frames.size() >= 3);
	frames.resize(3);
	CHECK((std::vector<uint64_t>{kNoise.wire, kNoise.wire, kNoise.wire}) == frames);
	auto const at = display.headersAt();
	// From one sending's start to the next's; the header comes a little after its start, so allow some.
	CHECK(at[2] - at[0] >= milliseconds(300));
}

// A frame that failed is tried again after a quarter second (DisplayWriter::kRetrySeconds), not the whole interval.
TEST(PushScreen, AFailedFrameIsTriedAgainWithNobodyCalling) {
	HeldDisplay display;
	display.refuse(1);
	surface::PushScreen screen(display, kNoRepeat);
	screen.show(kFullShown);
	CHECK((std::vector<uint64_t>{kFull.wire}) == display.waitForFrames(1));
	auto const counts = screen.stop();
	CHECK_EQUAL(1, counts.sent);
	CHECK_EQUAL(1, counts.failed);
}

// Asked to stop, the screen finishes the frame being sent, which goes whole if the display takes it in time, and drops the
// image waiting behind it; stop() waits for that frame, and after it the display is never written to.
TEST(PushScreen, StopWaitsForTheFrameBeingSentAndDropsTheOneWaiting) {
	HeldDisplay display;
	display.hold();
	surface::PushScreen screen(display, kNoRepeat, kNoHurry);
	screen.show(kBlankShown);
	CHECK(display.waitForHeaders(1));
	screen.show(kFullShown);
	screen.requestStop(); // returns though the display is held
	display.letGo();
	auto const counts = screen.stop();
	CHECK_EQUAL(1, counts.sent);
	CHECK_FALSE(counts.cutShort);
	CHECK((std::vector<uint64_t>{kBlank.wire}) == display.waitForFrames(1));
	screen.show(kNoiseShown);
	CHECK_EQUAL(1, screen.stop().sent);
	CHECK_EQUAL(1, display.headersAt().size());
}

// A display that is still taking a frame when the stop's wait for it has run out (none here, so no clock matters) gets no
// more of it: only the transfer under way is waited for, not the other 20, each of which can take up to a second. The
// frame counts as failed.
TEST(PushScreen, AStopLeavesAFrameThatTheDisplayIsTooSlowFor) {
	HeldDisplay display;
	display.hold();
	surface::PushScreen screen(display, kNoRepeat, 0);
	screen.show(kBlankShown);
	CHECK(display.waitForHeaders(1)); // its header is under way
	screen.requestStop();
	display.letGo();
	auto const counts = screen.stop();
	CHECK_EQUAL(1, display.transfers());
	CHECK(counts.cutShort);
	CHECK_EQUAL(0, counts.sent);
	CHECK_EQUAL(1, counts.failed);
}

// With nothing shown yet the display gets nothing, and stopping says so.
TEST(PushScreen, NothingIsSentBeforeTheFirstImage) {
	HeldDisplay display;
	surface::PushScreen screen(display, 0.01);
	std::this_thread::sleep_for(milliseconds(50));
	CHECK_EQUAL(0, screen.stop().sent);
	CHECK_EQUAL(0, display.headersAt().size());
}
