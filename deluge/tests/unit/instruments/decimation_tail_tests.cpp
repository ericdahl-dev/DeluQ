// A synth's decimation holds a sample of what it last played while the synth is silent (engine patch 0169)
#include "old_tail.h"

using namespace old_tail;

TEST_GROUP(DecimationTail){void teardown() override{AudioEngine::VoicePool::get().clear();
}
}
;

namespace {
// It holds a sample for 215 frames, so the one it has as the first note is cut off outlasts the silent block that is
// rendered after that
Turn const kDecimated = turns(params::UNPATCHED_SAMPLE_RATE_REDUCTION, 0x78000000);

// Two seconds after a loud note or a quiet one, the next is the same
void checkLoudOrQuietBefore(Sounding const& sounding) {
	checkTheSame(secondNote(sounding, kDecimated, kDecimated), secondNote(sounding, kDecimated, kDecimated, 1));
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
	checkLoudOrQuietBefore({});
}
TEST(DecimationTail, AKitsDrumStartsWithoutIt) {
	checkLoudOrQuietBefore({.render = Render::AS_A_DRUM});
}
TEST(DecimationTail, ASynthStartsWithoutTheOldKindOfIt) {
	checkLoudOrQuietBefore({.distortion = DistortionMode::LEGACY});
}
// A hosted engine may not go by velocity, so this one looks at where the note begins: from nothing, not from the last note
TEST(DecimationTail, AHostedSynthStartsWithoutIt) {
	const Samples note = secondNote({.engine = hosted::Kind::MINI}, kDecimated, kDecimated);
	CHECK_TEXT(std::abs(note[0]) <= peak(note) / 1000,
	           StringFromFormat("begins at %d of %d", int(note[0]), int(peak(note))).asCharString());
}
