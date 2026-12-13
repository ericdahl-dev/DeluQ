// A display on a thread of its own (display_thread.h): what reaches the display behind it, on which thread, and that
// the showing thread never waits for it.
#include "CppUTest/TestHarness.h"
#include "display_thread.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;

// A display that writes down what it was given and on which thread, and can be held: while held, show() waits (as a
// display busy with a frame's USB transfers would) until let go.
class HeldDisplay : public surface::DisplayOut {
public:
	void show(std::span<uint8_t const> frame, double now) override {
		std::unique_lock lock(mutex_);
		log_.push_back("show " + std::to_string(frame.size()) + " [" + std::to_string(frame.empty() ? 0 : frame[0])
		               + "] at " + std::to_string(int(now)));
		threads_.push_back(std::this_thread::get_id());
		changed_.notify_all();
		changed_.wait(lock, [this] { return !held_; });
	}
	void tick(double now) override {
		std::lock_guard lock(mutex_);
		log_.push_back("tick at " + std::to_string(int(now)));
		threads_.push_back(std::this_thread::get_id());
		changed_.notify_all();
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
	/// Waits (up to 2 s) until the log has this many entries; the log as it then is.
	std::vector<std::string> waitForLog(size_t entries) {
		std::unique_lock lock(mutex_);
		changed_.wait_for(lock, std::chrono::seconds(2), [&] { return log_.size() >= entries; });
		return log_;
	}
	std::vector<std::thread::id> threads() {
		std::lock_guard lock(mutex_);
		return threads_;
	}

private:
	std::mutex mutex_;
	std::condition_variable changed_;
	bool held_ = false;
	std::vector<std::string> log_;
	std::vector<std::thread::id> threads_;
};

std::vector<uint8_t> frameOf(uint8_t first) {
	std::vector<uint8_t> frame(5, 0);
	frame[0] = first;
	return frame;
}
} // namespace

TEST_GROUP(DisplayThread){};

// A frame shown reaches the display behind it, as given, on a thread that isn't the one that showed it.
TEST(DisplayThread, AFrameShownReachesTheDisplayOnItsOwnThread) {
	HeldDisplay display;
	{
		surface::DisplayThread thread(display);
		thread.show(frameOf(7), 3);
		CHECK((std::vector<std::string>{"show 5 [7] at 3"}) == display.waitForLog(1));
	}
	auto const threads = display.threads();
	CHECK_EQUAL(1, threads.size());
	CHECK(threads[0] != std::this_thread::get_id());
}

// While the display is busy with a frame (its USB transfers, on the device), show() returns at once, and the frames
// shown meanwhile wait in one slot: the display gets only the latest of them next, and the ones it never got are
// counted.
TEST(DisplayThread, WhileTheDisplayIsBusyShowReturnsAndOnlyTheLatestFrameWaits) {
	HeldDisplay display;
	display.hold();
	surface::DisplayThread thread(display);
	thread.show(frameOf(1), 1);
	display.waitForLog(1); // the display thread is in show(), held

	auto const before = Clock::now();
	thread.show(frameOf(2), 2);
	thread.show(frameOf(3), 3);
	auto const took = Clock::now() - before;
	display.letGo();

	CHECK(took < std::chrono::milliseconds(100));
	CHECK((std::vector<std::string>{"show 5 [1] at 1", "show 5 [3] at 3"}) == display.waitForLog(2));
	CHECK_EQUAL(1, thread.framesReplaced());
}

// A tick reaches the display on its thread, after the frame shown before it. Ticks given while the display is busy keep
// only the latest time: the display's repeat (DisplayWriter::tick()) needs the time now, not every time it missed.
TEST(DisplayThread, TicksReachTheDisplayWithTheLatestTime) {
	HeldDisplay display;
	display.hold();
	surface::DisplayThread thread(display);
	thread.show(frameOf(1), 1);
	display.waitForLog(1);

	thread.tick(2);
	thread.tick(3);
	display.letGo();

	CHECK((std::vector<std::string>{"show 5 [1] at 1", "tick at 3"}) == display.waitForLog(2));
	auto const threads = display.threads();
	CHECK_EQUAL(2, threads.size());
	CHECK(threads[1] == threads[0]);
}
