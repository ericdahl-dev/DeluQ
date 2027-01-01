// A synth's decimation holds a sample of what it last played while the synth is silent (engine patch 0169)
#include "old_tail.h"

using namespace old_tail;

TEST_GROUP(DecimationTail){void teardown() override{AudioEngine::VoicePool::get().clear();
}
}
;

namespace {
void checkDecimation(Sounding const& sounding) {
	checkNothingIsLeft(sounding, turns(params::UNPATCHED_SAMPLE_RATE_REDUCTION, 0x60000000),
	                   turns(params::UNPATCHED_SAMPLE_RATE_REDUCTION, kOff));
}
} // namespace

// The rest is what the tests compare: with no effect at all the two notes are the same
TEST(DecimationTail, ASynthWithNoEffectsStartsTheSame) {
	for (Render render : {Render::AS_A_TRACK, Render::AS_A_DRUM}) {
		for (hosted::Kind engine : {hosted::Kind::NONE, hosted::Kind::MINI}) {
			checkNothingIsLeft({.engine = engine, .render = render}, [](auto&) {}, [](auto&) {});
		}
	}
}

TEST(DecimationTail, ASynthStartsWithoutIt) {
	checkDecimation({});
}
TEST(DecimationTail, AHostedSynthStartsWithoutIt) {
	checkDecimation({.engine = hosted::Kind::MINI});
}
TEST(DecimationTail, AKitsDrumStartsWithoutIt) {
	checkDecimation({.render = Render::AS_A_DRUM});
}
TEST(DecimationTail, ASynthStartsWithoutTheOldKindOfIt) {
	checkDecimation({.distortion = DistortionMode::LEGACY});
}
