// The master recorder's ring between the player and the writer (master_record.h), on real threads under
// ThreadSanitizer: a player that never waits on a writer stalled on its disk (the periods that don't fit are dropped
// and counted), and recordings started and stopped while the player hands on periods.
#include "CppUTest/TestHarness.h"
#include "master_record.h"
#include <algorithm>
#include <cstdio>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using namespace master_record;
using Clock = std::chrono::steady_clock;

/// Files that hold nothing, whose writes past the header wait while stalled (a disk that has stopped answering).
class StallingFiles : public Files {
public:
	void stall(bool on) {
		std::lock_guard lock(mutex_);
		stalled_ = on;
		changed_.notify_all();
	}
	/// Writes that have started waiting.
	int waiting() const { return waiting_.load(); }
	uint64_t bytes() const { return bytes_.load(); }

	int create(std::string const&) override { return 3; }
	long write(int, void const*, size_t count, uint64_t at) override {
		if (at > 0) { // the header (at 0) always goes
			std::unique_lock lock(mutex_);
			waiting_++;
			changed_.wait(lock, [this] { return !stalled_; });
			bytes_ += count;
		}
		return (long)count;
	}
	void close(int) override {}
	int rename(std::string const&, std::string const&) override { return 0; }
	bool exists(std::string const&) override { return false; }
	bool makeFolder(std::string const&) override { return true; }

private:
	std::mutex mutex_;
	std::condition_variable changed_;
	bool stalled_ = false;
	std::atomic<int> waiting_{0};
	std::atomic<uint64_t> bytes_{0};
};

std::vector<int32_t> aPeriod() {
	return std::vector<int32_t>(32 * kCardChannels, 0x100);
}
} // namespace

TEST_GROUP(MasterRecordThreads){};

// The writer stalls on its disk: the player goes on handing periods on, each at once, the ring fills, and the periods
// that don't fit are dropped whole and counted. When the disk answers again, the file is as long as every period
// handed on: those dropped are silence in their place.
TEST(MasterRecordThreads, ThePlayerNeverWaitsOnAStalledWriter) {
	StallingFiles disk;
	disk.stall(true);
	Recorder recorder({.folder = "/r", .files = &disk, .ringFrames = 256, .log = [](std::string const&) {},
	                   .pollSeconds = 0.0005});
	CHECK(recorder.start());
	auto const period = aPeriod();
	constexpr int kPeriods = 200;
	std::atomic<bool> played{false};
	Clock::duration longest{};
	std::thread player([&] {
		for (int p = 0; p < kPeriods; p++) {
			auto const before = Clock::now();
			recorder.period(period.data(), 32);
			longest = std::max(longest, Clock::now() - before);
			if (p == 0) { // the writer takes the first period and stalls writing it
				for (int i = 0; i < 2000 && disk.waiting() == 0; i++) {
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
			}
		}
		played = true;
	});
	player.join(); // with the writer still stalled
	CHECK(played);
	LONGS_EQUAL(1, disk.waiting());
	// A push is a copy of 32 frames: even under TSan far under a period (726 us).
	CHECK_TEXT(longest < std::chrono::milliseconds(5), "a period took the player more than 5 ms");
	uint32_t const dropped = recorder.status().dropped;
	CHECK(dropped >= (kPeriods - 1) * 32 - 256);
	LONGS_EQUAL(0, dropped % 32);
	disk.stall(false);
	Recorder::Result const result = recorder.stop();
	LONGS_EQUAL(kPeriods * 32, result.frames);
	CHECK(result.gaps >= 1);
	LONGS_EQUAL(result.frames * 6, disk.bytes());
}

// Recordings started and stopped, over and over, while the player hands on periods: no race, and each file has only
// whole periods (what was handed on between its start and stop, less what was dropped).
TEST(MasterRecordThreads, StartAndStopWhileThePlayerPlays) {
	StallingFiles disk;
	Recorder recorder({.folder = "/r", .files = &disk, .ringFrames = 1024, .log = [](std::string const&) {},
	                   .pollSeconds = 0.0005});
	std::atomic<bool> playing{true};
	std::thread player([&] {
		auto const period = aPeriod();
		while (playing.load()) {
			recorder.period(period.data(), 32);
			std::this_thread::sleep_for(std::chrono::microseconds(700));
		}
	});
	for (int i = 0; i < 20; i++) {
		CHECK(recorder.start());
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
		Recorder::Result const result = recorder.stop();
		LONGS_EQUAL(0, result.frames % 32);
		CHECK(Stop::none == result.stopped);
	}
	playing = false;
	player.join();
}

// HOST_AUDIO_TAP's raw copy through its ring: every frame the player hands on, in order, as S32_LE in 4 channels.
TEST(MasterRecordThreads, TheRawTapWritesEveryFrameAsItWas) {
	char path[] = "/tmp/master-record-tap-XXXXXX";
	int const fd = mkstemp(path);
	CHECK(fd >= 0);
	close(fd);
	RawTap tap(1 << 14);
	CHECK(tap.start(path));
	std::thread player([&] {
		std::vector<int32_t> period(32 * kCardChannels);
		for (int p = 0; p < 100; p++) {
			for (int i = 0; i < 32 * (int)kCardChannels; i++) {
				period[i] = p * 1000 + i;
			}
			tap.period(period.data(), 32);
		}
	});
	player.join();
	tap.stop();
	std::FILE* file = std::fopen(path, "rb");
	std::vector<int32_t> got(100 * 32 * kCardChannels + 1);
	size_t const n = std::fread(got.data(), sizeof(int32_t), got.size(), file);
	std::fclose(file);
	unlink(path);
	LONGS_EQUAL(100 * 32 * kCardChannels, n);
	LONGS_EQUAL(0, tap.dropped());
	for (int p = 0; p < 100; p++) {
		for (int i = 0; i < 32 * (int)kCardChannels; i++) {
			LONGS_EQUAL(p * 1000 + i, got[p * 32 * kCardChannels + i]);
		}
	}
}
