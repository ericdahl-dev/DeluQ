// The codec's player counting the periods it plays before the engine has rendered them (host_audio_alsa.cpp, the
// engine-late counters' host count, engine_late.h). No sound card and no engine: a card of the test's own
// (host_audio::Output), which plays the part of the engine too, or doesn't. A period is late when any of its frames
// wasn't written since the player last took it; then the player plays what it played from that slot a lap before, as
// it always has, and counts the period. No song renders: this runs on a PC (-m32) as on the board.
#include "CppUTest/TestHarness.h"
#include "definitions.h"
#include "engine_late.h"
#include "host_audio.h"
#include "processing/engines/audio_engine.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <unistd.h>
#include <vector>
extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace {
constexpr unsigned kChannels = 4; // the card's
constexpr unsigned kPeriodFrames = 32;
constexpr unsigned kRingFrames = SSI_TX_BUFFER_NUM_SAMPLES;

uint64_t latePeriods() {
	engine_late::Counts counts{};
	engine_late::read(counts);
	return counts.latePeriods;
}

/// What the card's engine renders into the slots just played: whole frames, nothing, or the left channel only (a late
/// engine's frame torn as the player copies it).
enum class Engine { frames, none, leftOnly };

/// A card that takes each period at once and keeps what it was sent, for a set number of periods. Its engine writes the
/// next numbered frames into the slots just played, as the engine renders behind the DMA, or none, or half of each.
class Card : public host_audio::Output {
public:
	Card(unsigned periods, Engine engine) : periods_(periods), engine_(engine) {
		// The ring numbered from where the player is now, frames 1 to kRingFrames: none is 0.
		int32_t* const ring = getTxBufferStart();
		slot_ = (uint32_t)((int32_t*)getTxBufferCurrentPlace() - ring) / 2;
		for (uint32_t n = 0; n < kRingFrames; n++) {
			setSlot((slot_ + n) % kRingFrames, ++next_);
		}
	}
	long write(int32_t const* frames, unsigned long count) override {
		if (taken_.load(std::memory_order_relaxed) < periods_) {
			for (unsigned long i = 0; i < count; i++) {
				left_.push_back(frames[i * kChannels]);
				right_.push_back(frames[i * kChannels + 1]);
			}
			for (unsigned long i = 0; i < count && engine_ != Engine::none; i++) {
				int32_t* const frame = getTxBufferStart() + (slot_ + i) % kRingFrames * 2;
				frame[0] = (int32_t)++next_;
				if (engine_ == Engine::frames) {
					frame[1] = -(int32_t)next_;
				}
			}
			slot_ = (slot_ + count) % kRingFrames;
			if (taken_.load(std::memory_order_relaxed) + 1 == periods_) {
				lateAtEnd_ = latePeriods(); // the player counts a period as it copies it, before it hands it here
			}
			taken_.fetch_add(1, std::memory_order_release);
		}
		usleep(100); // not a spin on a real-time thread
		return (long)count;
	}
	/// Waits for the card's periods, then stops the player: the left channel of each frame it was sent, in order.
	std::vector<int32_t> const& play() {
		while (taken_.load(std::memory_order_acquire) < periods_) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		host_audio::stop();
		return left_;
	}
	/// The right channel of each frame it was sent, once play() has returned.
	std::vector<int32_t> const& right() const { return right_; }
	/// The late periods counted up to the card's last period, read once play() has returned.
	uint64_t lateAtEnd() const { return lateAtEnd_; }

private:
	static void setSlot(uint32_t slot, uint32_t n) {
		int32_t* const frame = getTxBufferStart() + slot * 2;
		frame[0] = (int32_t)n;
		frame[1] = -(int32_t)n;
	}
	unsigned const periods_;
	Engine const engine_;
	std::atomic<unsigned> taken_{0};
	std::vector<int32_t> left_;
	std::vector<int32_t> right_;
	uint64_t lateAtEnd_ = 0;
	uint32_t slot_ = 0;
	uint32_t next_ = 0;
};
} // namespace

// The player plays on a little after the card's last period, so the codec's place in the ring ends where it ends. The
// engine's is moved with it, as far ahead as it was: else a later test finds the engine with the ring all but empty,
// and the engine refuses voice starts.
TEST_GROUP(PlayerLatePeriods) {
	uint32_t queuedBytes = 0;
	void setup() override { queuedBytes = AudioEngine::i2sTXBufferPos - codecPlace(); }
	void teardown() override {
		uint32_t const start = (uint32_t)(uintptr_t)getTxBufferStart();
		uint32_t const ringBytes = kRingFrames * 2 * sizeof(int32_t);
		AudioEngine::i2sTXBufferPos = start + (codecPlace() - start + queuedBytes) % ringBytes;
	}
	static uint32_t codecPlace() { return (uint32_t)(uintptr_t)getTxBufferCurrentPlace(); }
};

// An engine that keeps up: every period's frames are new, in order, and none is late.
TEST(PlayerLatePeriods, AnEngineThatKeepsUpHasNoLatePeriods) {
	uint64_t const before = latePeriods();
	Card card(40, Engine::frames);
	CHECK(host_audio::startOn(card));
	std::vector<int32_t> const& left = card.play();
	CHECK_EQUAL(40u * kPeriodFrames, left.size());
	for (size_t i = 0; i < left.size(); i++) {
		CHECK_EQUAL((int32_t)(i + 1), left[i]);
	}
	CHECK_EQUAL(before, card.lateAtEnd());
}

// An engine that renders nothing: the first lap plays what was there (4 periods), then every period is late, 36 of 40,
// and each lap plays the first lap's frames again, as the player played a ring that wasn't rendered before it counted.
TEST(PlayerLatePeriods, PeriodsTheEngineDidNotRenderAreLateAndPlayTheLapBefore) {
	uint64_t const before = latePeriods();
	Card card(40, Engine::none);
	CHECK(host_audio::startOn(card));
	std::vector<int32_t> const& left = card.play();
	CHECK_EQUAL(40u * kPeriodFrames, left.size());
	for (size_t i = 0; i < left.size(); i++) {
		CHECK_EQUAL((int32_t)(i % kRingFrames + 1), left[i]);
	}
	CHECK_EQUAL(36u, card.lateAtEnd() - before);
}

// A late engine's frame torn as the player copies it: the left channel rendered, the right not. The period is late, the
// right channel plays the lap before's sample (never the player's mark, a click near full scale), the left the new one.
// Every lap but the first: 36 of 40 periods.
TEST(PlayerLatePeriods, AFrameRenderedOnOneChannelOnlyNeverPlaysTheMark) {
	uint64_t const before = latePeriods();
	Card card(40, Engine::leftOnly);
	CHECK(host_audio::startOn(card));
	std::vector<int32_t> const& left = card.play();
	std::vector<int32_t> const& right = card.right();
	CHECK_EQUAL(40u * kPeriodFrames, right.size());
	for (size_t i = 0; i < right.size(); i++) {
		CHECK_EQUAL((int32_t)(i + 1), left[i]);
		CHECK_EQUAL(-(int32_t)(i % kRingFrames + 1), right[i]);
	}
	CHECK_EQUAL(36u, card.lateAtEnd() - before);
}
