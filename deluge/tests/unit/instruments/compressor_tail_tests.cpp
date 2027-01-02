// What a compressor still holds of a note long gone: how far it was turned down (engine patch 0170)
#include "dsp/compressor/rms_feedback.h"
#include "old_tail.h"
#include <cmath>
#include <numbers>

using namespace old_tail;

TEST_GROUP(CompressorTail){void teardown() override{AudioEngine::VoicePool::get().clear();
}
}
;

namespace {
// Two seconds after a loud note or a quiet one, the next is the same
void checkLoudOrQuietBefore(Sounding const& sounding) {
	for (int32_t threshold : {0x10000000, 0x30000000, 0x60000000}) {
		Turn const on = turns(params::UNPATCHED_COMPRESSOR_THRESHOLD, threshold);
		checkTheSame(secondNote(sounding, on, on), secondNote(sounding, on, on, 1));
	}
}
} // namespace

// A kit's drum is rendered for one release after its last voice, and then no more: a third of it was left for the next hit
TEST(CompressorTail, AKitsDrumStartsWithoutIt) {
	checkLoudOrQuietBefore({.render = Render::AS_A_DRUM});
}
// A synth's track clears it in the silence, before the patch too
TEST(CompressorTail, ASynthStartsWithoutIt) {
	checkLoudOrQuietBefore({});
}

// A rest, short or long, leaves it as rendering silence for that long would: it is let go of no sooner than it would be
TEST(CompressorTail, ARestIsAsGoodAsSilence) {
	for (int32_t rest : {1, 4, 20, 200}) {
		std::array<Samples, 2> after;
		for (bool rendered : {false, true}) {
			RMSFeedbackCompressor compressor;
			compressor.setRelease(1 << 30);
			compressor.setThreshold(0x30000000);
			auto render = [&](double level) {
				std::array<StereoSample, kBlock> block{};
				for (size_t i = 0; i < kBlock; i++) {
					const auto value = static_cast<q31_t>(level * std::sin(2 * std::numbers::pi * double(i) / 32));
					block[i] = {value, value};
				}
				compressor.renderVolNeutral(block, 1 << 27);
				return block;
			};
			for (int32_t i = 0; i < 400; i++) {
				render(1 << 27);
			}
			for (int32_t i = 0; i < 20; i++) {
				render(0);
			}
			if (rendered) {
				for (int32_t i = 0; i < rest; i++) {
					render(0);
				}
			}
			else {
				compressor.rest(rest * kBlock);
			}
			for (int32_t i = 0; i < 20; i++) {
				for (StereoSample const& sample : render(1 << 20)) {
					after[rendered].push_back(sample.l);
				}
			}
		}
		checkTheSame(after[0], after[1]);
	}
}
