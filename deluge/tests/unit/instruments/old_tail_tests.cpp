// What an effect still holds of a sound long gone, where a sound or a track stops being rendered in its silence and
// goes on from what its effects held. Each test plays the same note twice, two seconds apart, and has the effect on for
// both or for the second alone: the second note has to sound the same.
#include "dsp/filter/filter_set.h"
#include "instruments.h"
#include "model/voice/voice.h"
#include "model/voice/voice_sample.h"
#include "modulation/patch/patcher.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <limits>
#include <numbers>
#include <vector>

extern uint32_t jcong; // the firmware's random numbers

namespace {
constexpr int32_t kOff = std::numeric_limits<int32_t>::min();
constexpr size_t kBlock = 64;
constexpr int32_t kRest = 2 * kSampleRate / int32_t(kBlock);
using Samples = std::vector<int32_t>;
using Turn = std::function<void(ParamManagerForTimeline&)>;

void unpatched(ParamManagerForTimeline& at, int32_t p, int32_t value) {
	at.getUnpatchedParamSet()->params[p].setCurrentValueBasicForSetup(value);
}

int32_t peak(Samples const& samples) {
	int32_t most = 0;
	for (int32_t sample : samples) {
		most = std::max(most, std::abs(sample));
	}
	return most;
}

// The second note's first blocks
Samples secondNote(hosted::Kind engine, bool on_for_the_first, Turn const& on, Turn const& off) {
	Instruments instruments;
	SoundInstrument& synth = *instruments.synth;
	ParamManagerForTimeline& params = instruments.synth_clip->paramManager;
	if (engine != hosted::Kind::NONE) {
		synth.setSynthMode(SynthMode::FM, instruments.song);
		synth.hosted_.set(engine);
		CHECK_TRUE(static_cast<bool>(synth.hosted_));
	}
	synth.setupPatchingForAllParamManagers(instruments.song);
	synth.patcher.performInitialPatching(synth, params);
	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	ModelStackWithThreeMainThings* stack = instruments.stack(memory)
	                                           ->addTimelineCounter(instruments.synth_clip)
	                                           ->addOtherTwoThingsButNoNoteRow(&synth, &params);
	auto render = [&](int32_t blocks) {
		Samples out;
		for (int32_t block = 0; block < blocks; block++) {
			std::array<StereoSample, kBlock> output{};
			std::array<int32_t, 2 * kBlock> reverb{};
			synth.render(stack, output, reverb.data(), 0);
			AudioEngine::audioSampleTimer += kBlock;
			for (StereoSample const& sample : output) {
				out.push_back(sample.l);
			}
		}
		return out;
	};
	auto play = [&](int32_t blocks) {
		jcong = 380116160;
		std::array<int16_t, kNumExpressionDimensions> mpe{};
		synth.noteOnPostArpeggiator(stack->addSoundFlags(), 45, 45, 127, mpe.data(), 0, 0, 0);
		Samples out = render(blocks);
		synth.killAllVoices();
		return out;
	};
	(on_for_the_first ? on : off)(params);
	const Samples first = play(200);
	CHECK(peak(first) > 1000);
	render(kRest);
	CHECK_TRUE(synth.isSkippingRendering());
	on(params);
	return play(8);
}

void checkNothingIsLeft(hosted::Kind engine, Turn const& on, Turn const& off) {
	const Samples held = secondNote(engine, true, on, off);
	const Samples fresh = secondNote(engine, false, on, off);
	int32_t differ = 0;
	for (size_t i = 0; i < held.size(); i++) {
		differ = std::max(differ, std::abs(held[i] - fresh[i]));
	}
	CHECK_TEXT(differ <= peak(fresh) / 1000,
	           StringFromFormat("differs by %d of %d", int(differ), int(peak(fresh))).asCharString());
}

Turn turns(int32_t p, int32_t value) {
	return [=](ParamManagerForTimeline& at) { unpatched(at, p, value); };
}
void lowBass(ParamManagerForTimeline& at) {
	unpatched(at, params::UNPATCHED_BASS_FREQ, kOff);
	unpatched(at, params::UNPATCHED_BASS, 0x60000000);
}
} // namespace

TEST_GROUP(OldTails){void teardown() override{AudioEngine::VoicePool::get().clear();
}
}
;

// The rest is what the tests compare: with no effect at all the two are the same
TEST(OldTails, ASynthWithNoEffectsStartsTheSame) {
	checkNothingIsLeft(hosted::Kind::NONE, [](auto&) {}, [](auto&) {});
	checkNothingIsLeft(hosted::Kind::MINI, [](auto&) {}, [](auto&) {});
}

TEST(OldTails, ASynthsBassEQ) {
	checkNothingIsLeft(hosted::Kind::NONE, lowBass, turns(params::UNPATCHED_BASS, 0));
}
TEST(OldTails, AHostedSynthsBassEQ) {
	checkNothingIsLeft(hosted::Kind::MINI, lowBass, turns(params::UNPATCHED_BASS, 0));
}
TEST(OldTails, ASynthsDecimation) {
	checkNothingIsLeft(hosted::Kind::NONE, turns(params::UNPATCHED_SAMPLE_RATE_REDUCTION, 0x60000000),
	                   turns(params::UNPATCHED_SAMPLE_RATE_REDUCTION, kOff));
}
TEST(OldTails, AHostedSynthsDecimation) {
	checkNothingIsLeft(hosted::Kind::MINI, turns(params::UNPATCHED_SAMPLE_RATE_REDUCTION, 0x60000000),
	                   turns(params::UNPATCHED_SAMPLE_RATE_REDUCTION, kOff));
}
TEST(OldTails, ASynthsCompressor) {
	checkNothingIsLeft(hosted::Kind::NONE, turns(params::UNPATCHED_COMPRESSOR_THRESHOLD, 0x60000000),
	                   turns(params::UNPATCHED_COMPRESSOR_THRESHOLD, 0));
}
TEST(OldTails, AHostedSynthsCompressor) {
	checkNothingIsLeft(hosted::Kind::MINI, turns(params::UNPATCHED_COMPRESSOR_THRESHOLD, 0x60000000),
	                   turns(params::UNPATCHED_COMPRESSOR_THRESHOLD, 0));
}

namespace {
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
void checkTracksBass(OutputType type) {
	Instruments instruments;
	Track track;
	CHECK(track.track_params.setupUnpatched() == Error::NONE);
	GlobalEffectable::initParams(&track.track_params);
	lowBass(track.track_params);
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

TEST(OldTails, AKitsBassEQ) {
	checkTracksBass(OutputType::KIT);
}
TEST(OldTails, AnAudioTracksBassEQ) {
	checkTracksBass(OutputType::AUDIO);
}

// The highpass's FM makes an offset, which a slow filter takes out. FM turned down for a second of silence, then up
// again: nothing of the old offset is heard
TEST(OldTails, AHighPassesFMTurnedUpAgain) {
	using namespace deluge::dsp::filter;
	FilterSet filters;
	const int32_t cutoff = 40000000;
	std::array<q31_t, kBlock> samples{};
	auto render = [&](int32_t morph, bool loud) {
		filters.setConfig(0, 0, FilterMode::OFF, 0, cutoff, 0, FilterMode::HPLADDER, morph, 1 << 28,
		                  FilterRoute::HIGH_TO_LOW, false, nullptr);
		for (size_t i = 0; i < samples.size(); i++) {
			samples[i] = loud ? static_cast<q31_t>(std::sin(2 * std::numbers::pi * double(i) / 32) * (1 << 27)) : 0;
		}
		filters.renderLong(samples.data(), samples.data() + samples.size(), samples.size());
		return std::abs(*std::ranges::max_element(samples, {}, [](q31_t v) { return std::abs(v); }));
	};
	int32_t loudest = 0;
	for (int32_t block = 0; block < kSampleRate / int32_t(kBlock); block++) {
		loudest = std::max(loudest, render(1 << 28, true));
	}
	for (int32_t block = 0; block < kSampleRate / int32_t(kBlock); block++) {
		render(0, false);
	}
	const int32_t left_over = render(1 << 28, false);
	CHECK(left_over < loudest / 10000);
}
