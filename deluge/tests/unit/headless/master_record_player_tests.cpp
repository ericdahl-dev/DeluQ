// The master recorder on the codec's player (codec_ring.cpp, master_record.h): the file holds the top 24 bits of
// every frame the card took, in order, and so does HOST_AUDIO_TAP's raw copy, all 32 bits; and the player keeps the
// card's pace while the recorder's writer is stalled on its disk. No sound card and no engine: a card of the test's own
// (host_audio::Card), which plays the part of the engine too, writing numbered frames into the TX ring behind the
// player, so every frame says which it was; or the null card, at a card's pace. No song renders, so no Supersaw: this
// runs on a PC (-m32) as on the board.
#include "CppUTest/TestHarness.h"
#include "definitions.h"
#include "host_audio.h"
#include "master_record.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>
extern "C" {
#include "drivers/ssi/ssi.h"
}

#undef printf

namespace {
constexpr unsigned kChannels = 4;
constexpr unsigned kPeriodFrames = 32;
constexpr unsigned kRingFrames = SSI_TX_BUFFER_NUM_SAMPLES;

/// Frame number n as this test writes it into the TX ring: left n in its top 24 bits with a low byte the file drops,
/// right the bitwise not of left.
int32_t leftOf(uint32_t n) {
	return (int32_t)((n << 8) | 0xA5);
}

/// A sound card that takes every period at once, keeps what it was sent, and plays the engine: after taking a
/// period, it writes the next numbered frames into the ring slots just played (as the engine renders behind the DMA).
class NumberingCard : public host_audio::Card {
public:
	explicit NumberingCard(size_t keepPeriods) : got_(keepPeriods * kPeriodFrames * kChannels) {
		// The ring numbered from where the player is now, frames 0 to kRingFrames - 1.
		int32_t* const ring = getTxBufferStart();
		slot_ = (uint32_t)((int32_t*)getTxBufferCurrentPlace() - ring) / 2;
		for (uint32_t n = 0; n < kRingFrames; n++) {
			setSlot((slot_ + n) % kRingFrames, n);
		}
		next_ = kRingFrames;
	}
	long take(host_audio::Period& period) override {
		int32_t const* const frames = period.frames();
		constexpr unsigned long count = host_audio::Period::kFrames;
		size_t const at = (size_t)taken_.load(std::memory_order_relaxed) * kChannels;
		if (at + count * kChannels <= got_.size()) {
			std::memcpy(&got_[at], frames, count * kChannels * sizeof(int32_t));
		}
		for (unsigned long i = 0; i < count; i++) {
			setSlot((slot_ + i) % kRingFrames, next_++);
		}
		slot_ = (slot_ + count) % kRingFrames;
		taken_.fetch_add((uint32_t)count, std::memory_order_release);
		usleep(100); // not a spin on a real-time thread
		return (long)count;
	}
	/// Frames taken so far.
	uint32_t taken() const { return taken_.load(std::memory_order_acquire); }
	/// What it was sent, once the player has stopped.
	std::vector<int32_t> const& got() const { return got_; }

private:
	static void setSlot(uint32_t slot, uint32_t n) {
		int32_t* const frame = getTxBufferStart() + slot * 2;
		frame[0] = leftOf(n);
		frame[1] = ~leftOf(n);
	}
	std::vector<int32_t> got_;
	std::atomic<uint32_t> taken_{0};
	uint32_t slot_ = 0;
	uint32_t next_ = 0;
};

std::vector<uint8_t> readFile(std::string const& path) {
	std::vector<uint8_t> bytes;
	if (std::FILE* file = std::fopen(path.c_str(), "rb")) {
		uint8_t block[65536];
		size_t n;
		while ((n = std::fread(block, 1, sizeof(block), file)) > 0) {
			bytes.insert(bytes.end(), block, block + n);
		}
		std::fclose(file);
	}
	return bytes;
}

std::string tempFolder() {
	char folder[] = "/tmp/master-record-XXXXXX";
	return mkdtemp(folder) != nullptr ? folder : "";
}

/// A disk whose writes past the header wait while it is stalled.
class StalledDisk : public master_record::Files {
public:
	void release() {
		std::lock_guard lock(mutex_);
		stalled_ = false;
		changed_.notify_all();
	}
	int create(std::string const&) override { return 3; }
	long write(int, void const*, size_t count, uint64_t at) override {
		if (at > 0) {
			std::unique_lock lock(mutex_);
			changed_.wait(lock, [this] { return !stalled_; });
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
	bool stalled_ = true;
};
} // namespace

TEST_GROUP(MasterRecordPlayer){};

// Recording from before the card starts to after it stops: the file is every frame the card took, in order, as its
// top 24 bits (the frame's number on the left, its not on the right), and the raw tap is every frame as it was sent.
TEST(MasterRecordPlayer, TheFileHoldsTheTopBitsOfEveryFrameTheCardTook) {
	constexpr size_t kPeriods = 400;
	std::string const folder = tempFolder();
	CHECK(!folder.empty());
	std::string const tapPath = folder + "/tap.raw";
	setenv("HOST_AUDIO_TAP", tapPath.c_str(), 1);
	master_record::Recorder recorder({.folder = folder, .log = [](std::string const&) {}});
	host_audio::setSink(&recorder);
	CHECK(recorder.start());
	NumberingCard card(kPeriods + 64);
	CHECK(host_audio::startOn(card));
	for (int i = 0; i < 20000 && card.taken() < kPeriods * kPeriodFrames; i++) {
		usleep(500);
	}
	host_audio::stop();
	unsetenv("HOST_AUDIO_TAP");
	master_record::Recorder::Result const result = recorder.stop();
	host_audio::setSink(nullptr);
	uint32_t const taken = card.taken();
	CHECK(taken >= kPeriods * kPeriodFrames);
	CHECK(taken <= (kPeriods + 64) * kPeriodFrames);
	LONGS_EQUAL(0, result.dropped);
	LONGS_EQUAL(taken, result.frames);

	// The card got frames 0, 1, 2 ... in order, left and right, the loopback pair silent.
	auto const& got = card.got();
	for (uint32_t n = 0; n < taken; n++) {
		LONGS_EQUAL(leftOf(n), got[n * 4]);
		LONGS_EQUAL(~leftOf(n), got[n * 4 + 1]);
		LONGS_EQUAL(0, got[n * 4 + 2]);
		LONGS_EQUAL(0, got[n * 4 + 3]);
	}
	// The file: frame n's left is n, its right not n (-n - 1), in 24 bits.
	std::vector<uint8_t> const wav = readFile(result.path);
	LONGS_EQUAL(44 + (size_t)taken * 6, wav.size());
	for (uint32_t n = 0; n < taken; n++) {
		size_t const at = 44 + (size_t)n * 6;
		int32_t const left = (int32_t)((wav[at] | wav[at + 1] << 8 | wav[at + 2] << 16) << 8) >> 8;
		int32_t const right = (int32_t)((wav[at + 3] | wav[at + 4] << 8 | wav[at + 5] << 16) << 8) >> 8;
		LONGS_EQUAL((int32_t)n, left);
		LONGS_EQUAL(-(int32_t)n - 1, right);
	}
	// The raw tap: what the card got, byte for byte (S32_LE, 4 channels).
	std::vector<uint8_t> const raw = readFile(tapPath);
	LONGS_EQUAL((size_t)taken * 16, raw.size());
	CHECK(std::memcmp(raw.data(), got.data(), raw.size()) == 0);
	unlink(result.path.c_str());
	unlink(tapPath.c_str());
	rmdir(folder.c_str());
}

// The recorder's writer stalls on its disk for a second and a half while the null card plays: the player keeps the
// card's pace (its periods as many as the time allows), the card never runs dry, and the recorder drops what its ring
// can't hold, counted, and writes silence in its place.
TEST(MasterRecordPlayer, ThePlayerKeepsItsPaceWhileTheWriterIsStalled) {
	StalledDisk disk;
	master_record::Recorder recorder(
	    {.folder = "/stalled", .files = &disk, .ringFrames = 1024, .log = [](std::string const&) {}});
	host_audio::setSink(&recorder);
	CHECK(recorder.start());
	CHECK(host_audio::start("null"));
	auto const began = std::chrono::steady_clock::now();
	std::this_thread::sleep_for(std::chrono::milliseconds(1500));
	host_audio::Stats const stats = host_audio::getStats();
	double const seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
	uint32_t const dropped = recorder.status().dropped;
	host_audio::stop();
	disk.release();
	master_record::Recorder::Result const result = recorder.stop();
	host_audio::setSink(nullptr);
	double const due = seconds * 44100 / kPeriodFrames;
	std::printf("\nnull card: %zu periods in %.2f s (%.0f due), %zu underruns, %u frames dropped\n", stats.periods,
	            seconds, due, stats.underruns, dropped);
	CHECK(stats.periods >= 0.9 * due);
	LONGS_EQUAL(0, stats.underruns);
	CHECK(dropped > 0);
	LONGS_EQUAL(0, dropped % kPeriodFrames);
	// Every period played is in the file, those dropped as silence: it is as long as the time recorded.
	LONGS_EQUAL(host_audio::getStats().periods * kPeriodFrames, result.frames);
}

// One player: a start while it plays is refused, and leaves it playing; after stop() it starts again.
TEST(MasterRecordPlayer, AStartWhilePlayingIsRefused) {
	CHECK(host_audio::start("null"));
	std::string why;
	CHECK_FALSE(host_audio::start("null", &why));
	STRCMP_EQUAL("playing already", why.c_str());
	usleep(20000);
	CHECK(host_audio::getStats().periods > 0);
	host_audio::stop();
	CHECK(host_audio::start("null"));
	host_audio::stop();
}
