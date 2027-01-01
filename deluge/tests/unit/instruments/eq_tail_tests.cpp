// A track's EQ holds the lows, and what it took from the highs, of what it last played while the track is silent (engine
// patch 0171)
#include "old_tail.h"
#include "modulation/params/param_manager.h"

using namespace old_tail;

TEST_GROUP(EQTail){void teardown() override{AudioEngine::VoicePool::get().clear();
}
}
;

namespace {
void lowBass(ParamManagerForTimeline& at) {
	unpatched(at, params::UNPATCHED_BASS_FREQ, kOff);
	unpatched(at, params::UNPATCHED_BASS, 0x60000000);
}
void lowTreble(ParamManagerForTimeline& at) {
	unpatched(at, params::UNPATCHED_TREBLE_FREQ, kOff);
	unpatched(at, params::UNPATCHED_TREBLE, -0x60000000);
}
// A kit or an audio track, whose drum is a loud burst or silence
class Track final : public GlobalEffectableForClip {
public:
	bool sounding = false;
	int32_t level = 0;
	ParamManagerForTimeline track_params;
	Output* toOutput() override { return nullptr; }

	int32_t render(OutputType type, int32_t blocks) {
		int32_t most = 0;
		for (int32_t block = 0; block < blocks; block++) {
			std::array<char, MODEL_STACK_MAX_SIZE> memory{};
			std::array<StereoSample, kBlock> out{};
			std::array<int32_t, 2 * kBlock> reverb{};
			renderOutput(setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(nullptr),
			             &track_params, out, reverb.data(), 0, 0, false, true, type, nullptr);
			AudioEngine::audioSampleTimer += kBlock;
			for (StereoSample const& sample : out) {
				most = std::max(most, std::abs(sample.l));
			}
		}
		return most;
	}

protected:
	bool renderGlobalEffectableForClip(ModelStackWithTimelineCounter* /*modelStack*/, std::span<StereoSample> buffer,
	                                   int32_t* /*bufferToTransferTo*/, int32_t* /*reverbBuffer*/,
	                                   RenderAdjustments& /*adjustments*/, int32_t /*sideChainHitPending*/,
	                                   bool /*shouldLimitDelayFeedback*/, bool /*isClipActive*/,
	                                   int32_t /*amplitudeAtStart*/, int32_t /*amplitudeAtEnd*/) override {
		if (sounding) {
			std::ranges::fill(buffer, StereoSample{level, level});
		}
		return sounding;
	}
};

// A loud drum, two seconds of nothing, a silent drum: nothing of the first is heard
void checkTrack(OutputType type, Turn const& on) {
	Instruments instruments;
	Track track;
	CHECK(track.track_params.setupUnpatched() == Error::NONE);
	GlobalEffectable::initParams(&track.track_params);
	on(track.track_params);
	track.sounding = true;
	track.level = 1 << 22;
	const int32_t loudest = track.render(type, 100);
	track.sounding = false;
	track.render(type, kRest);
	track.sounding = true;
	track.level = 0;
	const int32_t left_over = track.render(type, 4);
	CHECK_TEXT(left_over < loudest / 1000, StringFromFormat("%d of %d", int(left_over), int(loudest)).asCharString());
}
} // namespace

TEST(EQTail, ASynthStartsWithoutTheOldBass) {
	checkNothingIsLeft({}, lowBass, turns(params::UNPATCHED_BASS, 0));
}
TEST(EQTail, AHostedSynthStartsWithoutTheOldBass) {
	checkNothingIsLeft({.engine = hosted::Kind::MINI}, lowBass, turns(params::UNPATCHED_BASS, 0));
}
TEST(EQTail, AKitsDrumStartsWithoutTheOldBass) {
	checkNothingIsLeft({.render = Render::AS_A_DRUM}, lowBass, turns(params::UNPATCHED_BASS, 0));
}
TEST(EQTail, ASynthStartsWithoutTheOldTreble) {
	checkNothingIsLeft({}, lowTreble, turns(params::UNPATCHED_TREBLE, 0));
}
TEST(EQTail, AKitStartsWithoutTheOldBass) {
	checkTrack(OutputType::KIT, lowBass);
}
TEST(EQTail, AnAudioTrackStartsWithoutTheOldBass) {
	checkTrack(OutputType::AUDIO, lowBass);
}
TEST(EQTail, AKitStartsWithoutTheOldTreble) {
	checkTrack(OutputType::KIT, lowTreble);
}
