// How loud a ducked sound is around a sidechain hit, sample by sample: its level goes from where the last render left it
// to where the envelope now is, and neither past it nor there at once (engine patch 0180). It used to start each render
// at the new level and add the change since the last one once more, so a hit at full depth turned the sound upside down
// for a render, as loud as it had been.
#include "instruments.h"
#include "model/global_effectable/global_effectable_for_clip.h"
#include "model/voice/voice.h"
#include "modulation/sidechain/sidechain.h"
#include "processing/engines/audio_engine.h"
#include "util/functions.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {
constexpr int32_t kLoudest = std::numeric_limits<int32_t>::max();
constexpr int32_t kQuietest = std::numeric_limits<int32_t>::min();
constexpr size_t kBefore = 1024; ///< Frames before the hit, and after it
constexpr double kUnknown = 1000; ///< The gain where the sound crosses zero, which says nothing

/// Ducks at once, and hardly comes back in the time the tests listen
void setUpSidechain(SideChain& sidechain) {
	sidechain.attack = getParamFromUserValue(params::STATIC_SIDECHAIN_ATTACK, 0);
	sidechain.release = getParamFromUserValue(params::STATIC_SIDECHAIN_RELEASE, 50);
	sidechain.syncLevel = SYNC_LEVEL_NONE;
}

/// A track as a kit or an audio track is one, with a steady level going into it
class SteadyTrack final : public GlobalEffectableForClip {
public:
	ParamManagerForTimeline track_params;
	Output* toOutput() override { return nullptr; }

	explicit SteadyTrack(int32_t depth) {
		CHECK(track_params.setupUnpatched() == Error::NONE);
		GlobalEffectable::initParams(&track_params);
		// A track's knob is at a depth of 0 all the way down, and at 100 % all the way up
		track_params.getUnpatchedParamSet()->params[params::UNPATCHED_SIDECHAIN_VOLUME].setCurrentValueBasicForSetup(
		    depth == 100 ? kLoudest : 0);
		setUpSidechain(sidechain);
	}
	void render(std::span<StereoSample> out, int32_t hit, OutputType type) {
		std::array<char, MODEL_STACK_MAX_SIZE> memory{};
		std::array<int32_t, 2 * SSI_TX_BUFFER_NUM_SAMPLES> reverb{};
		renderOutput(setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(nullptr), &track_params, out,
		             reverb.data(), 0, hit, false, true, type, nullptr);
	}

protected:
	bool renderGlobalEffectableForClip(ModelStackWithTimelineCounter* /*modelStack*/, std::span<StereoSample> buffer,
	                                   int32_t* /*bufferToTransferTo*/, int32_t* /*reverbBuffer*/,
	                                   RenderAdjustments& /*adjustments*/, int32_t /*sideChainHitPending*/,
	                                   bool /*shouldLimitDelayFeedback*/, bool /*isClipActive*/,
	                                   int32_t /*amplitudeAtStart*/, int32_t /*amplitudeAtEnd*/) override {
		std::ranges::fill(buffer, StereoSample::fromMono(1 << 22));
		return true;
	}
};

/// What a hit did to each sample: the sound with it over the same sound without
std::vector<double> gains(std::vector<int32_t> const& ducked, std::vector<int32_t> const& plain) {
	double peak = 0;
	for (int32_t const sample : plain) {
		peak = std::max(peak, std::abs(static_cast<double>(sample)));
	}
	CHECK(peak > 1e4);
	std::vector<double> gains(plain.size(), kUnknown);
	for (size_t i = 0; i < plain.size(); i++) {
		if (std::abs(static_cast<double>(plain[i])) > peak / 10) {
			gains[i] = static_cast<double>(ducked[i]) / plain[i];
		}
	}
	return gains;
}

/// The level from a hit at kBefore on never passes where the hit takes it, and takes the whole render to get there
void checkRamp(std::vector<double> const& gain, int32_t depth, size_t frames, std::string const& what) {
	double const ducked = depth == 100 ? 0 : 0.25; // (1 - depth)^2
	double lowest = 1;
	double steepest = 0;
	size_t below = 0;
	double last = kUnknown;
	for (size_t i = kBefore - 1; i < gain.size(); i++) {
		if (gain[i] != kUnknown) {
			lowest = std::min(lowest, gain[i]);
			below += gain[i] < ducked - 0.02 ? 1 : 0;
			if (last != kUnknown) {
				steepest = std::max(steepest, std::abs(gain[i] - last));
			}
		}
		last = gain[i];
	}
	std::string const said = what + ", " + std::to_string(depth) + " %, " + std::to_string(frames) + " frames: lowest "
	                         + std::to_string(lowest) + ", " + std::to_string(below) + " frames too low, steepest step "
	                         + std::to_string(steepest);
	if (std::getenv("DUCKING_SAYS") != nullptr) {
		printf("%s\n", said.c_str());
	}
	else {
		DOUBLES_EQUAL_TEXT(ducked, lowest, 0.02, said.c_str());
		CHECK_TEXT(steepest < 1.1 * (1 - ducked) / static_cast<double>(frames) + 0.002, said.c_str());
	}
}
} // namespace

TEST_GROUP(SidechainRamp) {
	void teardown() override {
		AudioEngine::VoicePool::get().clear(); // Its storage is made with its first voice, and kept
	}

	/// A steady sine on a synth, in renders of `frames`, with a hit at the frame `hit_at` (-1: none)
	static std::vector<int32_t> synthNote(int32_t depth, size_t frames, int32_t hit_at) {
		Instruments instruments;
		SoundInstrument& synth = *instruments.synth;
		ParamManagerForTimeline& manager = instruments.synth_clip->paramManager;
		auto patched = [&](int32_t p, int32_t value) {
			manager.getPatchedParamSet()->params[p].setCurrentValueBasicForSetup(value);
		};
		AudioEngine::renderInStereo = true;
		AudioEngine::cpuDireness = 0;
		synth.sources[0].oscType = OscType::SINE;
		synth.oscRetriggerPhase[0] = 0;
		patched(params::LOCAL_OSC_A_VOLUME, kLoudest);
		patched(params::LOCAL_OSC_B_VOLUME, kQuietest);
		patched(params::LOCAL_ENV_0_SUSTAIN, kLoudest);
		patched(params::LOCAL_LPF_FREQ, kLoudest);
		patched(params::LOCAL_LPF_RESONANCE, kQuietest);
		PatchCableSet& cables = *manager.getPatchCableSet();
		cables.numPatchCables = 1;
		cables.patchCables[0].setup(PatchSource::SIDECHAIN, params::GLOBAL_VOLUME_POST_REVERB_SEND,
		                            depth == 100 ? 0x40000000 : 0x20000000);
		setUpSidechain(synth.sidechain);
		synth.setupPatchingForAllParamManagers(instruments.song);
		synth.patcher.performInitialPatching(synth, manager);

		std::array<char, MODEL_STACK_MAX_SIZE> memory{};
		std::array<int16_t, kNumExpressionDimensions> mpe{};
		ModelStackWithThreeMainThings* stack = instruments.stack(memory)
		                                           ->addTimelineCounter(instruments.synth_clip)
		                                           ->addOtherTwoThingsButNoNoteRow(&synth, &manager);
		synth.noteOnPostArpeggiator(stack->addSoundFlags(), 57, 57, 100, mpe.data(), 0, 0, 0);
		std::vector<int32_t> heard;
		for (size_t at = 0; at < 2 * kBefore; at += frames) {
			std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> out{};
			std::array<int32_t, SSI_TX_BUFFER_NUM_SAMPLES> reverb{};
			synth.render(stack, std::span(out).first(frames), reverb.data(),
			             static_cast<int32_t>(at) == hit_at ? kLoudest : 0);
			AudioEngine::audioSampleTimer += frames;
			std::ranges::transform(std::span(out).first(frames), std::back_inserter(heard), &StereoSample::l);
		}
		synth.killAllVoices();
		return heard;
	}

	static std::vector<int32_t> track(OutputType type, int32_t depth, size_t frames, int32_t hit_at) {
		Instruments instruments;
		AudioEngine::renderInStereo = true;
		SteadyTrack steady(depth);
		std::vector<int32_t> heard;
		for (size_t at = 0; at < 2 * kBefore; at += frames) {
			std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> out{};
			steady.render(std::span(out).first(frames), static_cast<int32_t>(at) == hit_at ? kLoudest : 0, type);
			AudioEngine::audioSampleTimer += frames;
			std::ranges::transform(std::span(out).first(frames), std::back_inserter(heard), &StereoSample::l);
		}
		return heard;
	}
};

TEST(SidechainRamp, AHitTakesASynthToItsLevelAndNoFurther) {
	for (int32_t const depth : {50, 100}) {
		for (size_t const frames : {16, 64, 128}) {
			checkRamp(gains(synthNote(depth, frames, kBefore), synthNote(depth, frames, -1)), depth, frames, "synth");
		}
	}
}

TEST(SidechainRamp, AHitTakesAKitOrAnAudioTrackToItsLevelAndNoFurther) {
	for (auto const& [type, name] : {std::pair{OutputType::KIT, "kit"}, std::pair{OutputType::AUDIO, "audio"}}) {
		for (int32_t const depth : {50, 100}) {
			for (size_t const frames : {16, 64, 128}) {
				checkRamp(gains(track(type, depth, frames, kBefore), track(type, depth, frames, -1)), depth, frames, name);
			}
		}
	}
}

// Its first render has no last level to go from: a note that starts with the hit starts at the ducked level
TEST(SidechainRamp, ANoteThatStartsDuckedStartsAtThatLevel) {
	for (double const gain : gains(synthNote(50, 64, 0), synthNote(50, 64, -1))) {
		if (gain != kUnknown) {
			DOUBLES_EQUAL(0.25, gain, 0.02);
		}
	}
}
