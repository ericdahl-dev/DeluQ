// When a delay ends (engine patch 0140): a sound is rendered for as long as its
// delay has repeats left. A feedback that moves, as with an LFO on it, gave it
// all of them again at every block, so the delay never ended.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "dsp/delay/delay.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace {
constexpr int32_t kBlock = 128;
constexpr int32_t kSecond = 44100 / kBlock; // blocks
constexpr int32_t kHalf = 1 << 29;			// each repeat at half the level of the one before

struct Tail {
	int32_t blocks = 0;	  // from when the sound stopped until the delay ended, or 60 s
	int32_t loudest = 0;  // of the repeats
	int32_t atTheEnd = 0; // the loudest of the last quarter of a second
	bool ended = false;
};

/// 0.1 s of a sine through a delay of 0.37 s, and then nothing but the repeats.
/// The feedback swings by `depth` to either side twice a second.
Tail tailOf(bool analog, bool pingPong, int32_t depth) {
	Delay delay;
	delay.analog = analog;
	delay.pingPong = pingPong;
	delay.syncLevel = SYNC_LEVEL_NONE;
	Tail tail;
	std::array<int32_t, kSecond / 4> levels{};
	for (int32_t block = 0; block < 60 * kSecond; block++) {
		bool const sounding = block < kSecond / 10;
		std::array<StereoSample, kBlock> buffer{};
		if (sounding) {
			for (int32_t i = 0; i < kBlock; i++) {
				buffer[i] =
					StereoSample::fromMono(static_cast<int32_t>(std::sin((block * kBlock + i) * 0.06) * (1 << 26)));
			}
		}
		Delay::State state{};
		state.userDelayRate = 1 << 24;
		state.delayFeedbackAmount = kHalf + static_cast<int32_t>(std::sin(block * 4 * M_PI / kSecond) * depth);
		delay.setupWorkingState(state, 1 << 20, sounding);
		delay.process(buffer, state);
		if (sounding) {
			continue;
		}
		int32_t level = 0;
		for (StereoSample sample : buffer) {
			level = std::max({level, std::abs(sample.l), std::abs(sample.r)});
		}
		levels[tail.blocks++ % levels.size()] = level;
		tail.loudest = std::max(tail.loudest, level);
		if (!delay.isActive()) {
			tail.ended = true;
			break;
		}
	}
	tail.atTheEnd = *std::ranges::max_element(levels);
	return tail;
}
} // namespace

TEST_GROUP(DelayTail) {
	bool stereo = AudioEngine::renderInStereo;
	void setup() override {
		bootOnce();
		AudioEngine::renderInStereo = true;
	}
	void teardown() override { AudioEngine::renderInStereo = stereo; }
};

TEST(DelayTail, ADelayWhoseFeedbackMovesEndsToo) {
	for (bool analog : {false, true}) {
		for (bool pingPong : {false, true}) {
			for (int32_t depth : {0, kHalf / 8, kHalf / 2}) {
				Tail const tail = tailOf(analog, pingPong, depth);
				CHECK(tail.loudest > 1 << 22);
				CHECK(tail.ended);
				CHECK(tail.blocks < 20 * kSecond);
				if (depth != 0) {
					CHECK(tail.atTheEnd < 1 << 10); // and not while anything could be heard
				}
			}
		}
	}
}
